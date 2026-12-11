// PDF Ninja - searchable text layer for exported PDF pages
// SPDX-License-Identifier: MIT
#pragma once

#include "ocrengine.h"

#include <QHash>
#include <QPointF>
#include <QList>
#include <QSet>
#include <QString>

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

namespace pdf
{
class PDFDocument;
}

namespace pdfninja
{

/// One word as it was handed to the layer writer: the recognized text and its quad in default user space (points in
/// the order bottom-left, bottom-right, top-right, top-left).
struct OcrWordRecord
{
    QString text;
    std::array<QPointF, 4> quad{};
};

/// A page with images that was not recognized because it already has enough text of its own.
struct OcrSkippedPage
{
    int page = 0;                ///< zero-based index in the exported document
    int visibleCharacters = 0;
    int invisibleCharacters = 0;
};

/// How a searchable export recognizes text.
struct OcrSettings
{
    OcrProfile profile = OcrProfile::Standard;
    /// Recognize pages again whose text layer PDF Ninja added earlier and that still match it, and replace that layer
    /// (for example to apply another profile). Only layers verified as PDF Ninja's own are replaced.
    bool replaceOwnLayers = false;
    /// Pages (indices in the exported document) to recognize; unset: all pages. Pages chosen here are recognized also
    /// when they hold 40 or more characters of their own text (words over that text are still dropped). Pages outside
    /// keep what they have, except that stale PDF Ninja layers are always refreshed and layers that share objects with
    /// a rewritten layer are rewritten with it (review GPT-07).
    std::optional<QSet<int>> pages;
};

/// What the OCR step did.
struct OcrRun
{
    QList<int> recognizedPages;                       ///< pages that received a new text layer
    QHash<int, std::vector<OcrWordRecord>> words;     ///< per page: the words written into the layer, in order
    QList<OcrSkippedPage> skippedPages;               ///< image pages skipped because of their own text
    QSet<int> unreplaceablePages;                     ///< pages with stale OCR that could not be safely removed
    int currentLayerPages = 0;                        ///< pages whose PDF Ninja layer still matched: left unchanged
    int replacedLayerPages = 0;                       ///< current PDF Ninja layers recognized again on request
    int staleLayerPages = 0;                          ///< pages whose PDF Ninja layer no longer matched
};

struct OcrPreparation
{
    QSet<int> refreshPages;   ///< stale layers whose verified content was removed
    QSet<int> replacedPages;  ///< current layers removed because OcrSettings::replaceOwnLayers asked for it
    QSet<int> blockedPages;   ///< stale layers whose content could not be separated safely
};

/// Remove the PDF Ninja layers that the export rewrites, before recognition: stale layers, with \p replaceOwnLayers also
/// current ones (of \p pages only, when set), and every layer that shares an object with one of these (review GPT-07). Anonymizing exports need this
/// before the metadata used to verify ownership is discarded; all searchable exports use it, so the layer writer never
/// replaces a layer whose objects other pages still use. Old layer objects that no page references any more are
/// removed. Layers that cannot be separated safely are only reported (blockedPages).
OcrPreparation prepareOcrLayers(pdf::PDFDocument& document, const std::atomic_bool* cancel,
                                bool replaceOwnLayers = false, const std::optional<QSet<int>>& pages = std::nullopt);

/// Recognize the final page images and keep the original page graphics. Skipped: pages with a current PDF Ninja
/// layer (unless \p settings asks to replace it), pages with 40 or more characters of their own text (unless listed in
/// \p forcePages and holding images), and pages without images that show a little text. Words over existing text are
/// dropped.
QString addOcrLayers(std::shared_ptr<pdf::PDFDocument>& document, const QList<int>& forcePages,
                     const OcrSettings& settings, const OcrPreparation& preparation, OcrRun& run,
                     const std::function<void(int)>& pageStarted, const std::atomic_bool* cancel);

/// Verify the content and resources of pages with a new OCR layer after writing and reopening.
bool verifyOcrLayer(const pdf::PDFDocument& expected, const pdf::PDFDocument& written, int index);

} // namespace pdfninja
