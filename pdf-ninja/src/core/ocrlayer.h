// PDF Ninja - searchable text layer for exported PDF pages
// SPDX-License-Identifier: MIT
#pragma once

#include <QHash>
#include <QPointF>
#include <QList>
#include <QSet>
#include <QString>

#include <array>
#include <atomic>
#include <functional>
#include <memory>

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

/// What the OCR step did.
struct OcrRun
{
    QList<int> recognizedPages;                       ///< pages that received a new text layer
    QHash<int, std::vector<OcrWordRecord>> words;     ///< per page: the words written into the layer, in order
    QList<OcrSkippedPage> skippedPages;               ///< image pages skipped because of their own text
    QSet<int> unreplaceablePages;                     ///< pages with stale OCR that could not be safely removed
    int currentLayerPages = 0;                        ///< pages whose PDF Ninja layer still matched: left unchanged
    int staleLayerPages = 0;                          ///< pages whose PDF Ninja layer no longer matched
};

struct OcrPreparation
{
    QSet<int> refreshPages;   ///< stale layers whose verified content was removed
    QSet<int> blockedPages;   ///< stale layers whose content could not be separated safely
};

/// Remove stale OCR layers before anonymization discards the metadata used to verify ownership.
OcrPreparation prepareOcrForAnonymization(pdf::PDFDocument& document, const std::atomic_bool* cancel);

/// Recognize the final page images and keep the original page graphics. Skipped: pages with a current PDF Ninja
/// layer, pages with 40 or more characters of their own text (unless listed in \p forcePages and holding images),
/// and pages without images that show a little text. Words over existing text are dropped.
QString addOcrLayers(std::shared_ptr<pdf::PDFDocument>& document, const QList<int>& forcePages,
                     const OcrPreparation& preparation, OcrRun& run,
                     const std::function<void(int)>& pageStarted, const std::atomic_bool* cancel);

/// Verify the content and resources of pages with a new OCR layer after writing and reopening.
bool verifyOcrLayer(const pdf::PDFDocument& expected, const pdf::PDFDocument& written, int index);

} // namespace pdfninja
