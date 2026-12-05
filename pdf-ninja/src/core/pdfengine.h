// PDF Ninja - narrow adapter to the PDF4QT engine: loading and drawing pages
// SPDX-License-Identifier: MIT
#pragma once

#include "documentmodel.h"

#include <QImage>
#include <QRectF>
#include <QStringList>
#include <QTransform>

#include <functional>
#include <memory>
#include <vector>
#include <mutex>

class QPainter;

namespace pdfninja
{

/// Registers the resources of the statically linked engine (fonts, CMaps). Call once before loading.
void initializeEngineResources();

struct LoadResult
{
    enum class Status
    {
        Ok,
        Failed,
        Cancelled
    };

    Status status = Status::Failed;
    QString errorMessage;
    QStringList warnings;
    SourceDocument source;
};

/// Called when a document needs a password. Return false to cancel. Passwords are never stored or logged.
using PasswordCallback = std::function<bool(QString* password)>;

/// Loads a PDF file completely into memory. The file is closed afterwards and never written to.
LoadResult loadPdfFile(const QString& filePath, const PasswordCallback& passwordCallback);

/// Draws pages of one source document. All calls are serialized by an internal mutex, so one context can be used
/// by the interface thread and a worker. Use separate contexts for parallel work.
class PageDrawContext
{
public:
    explicit PageDrawContext(std::shared_ptr<const pdf::PDFDocument> document);
    ~PageDrawContext();

    PageDrawContext(const PageDrawContext&) = delete;
    PageDrawContext& operator=(const PageDrawContext&) = delete;

    /// Draws the page content and its visible annotations with \p userToDevice (see PageGeometry::userToDevice).
    /// The painter is clipped to \p deviceClip. Render errors are appended to \p errors (never silently dropped).
    void draw(QPainter* painter, int pageIndex, const QTransform& userToDevice, const QRectF& deviceClip,
              QStringList* errors);

    /// Convenience: renders the visible area of a page with the given absolute quarter into an opaque image.
    QImage render(int pageIndex, const PageGeometry& geometry, int quarter, const QSize& pixelSize,
                  QStringList* errors);

    /// Text that a page has before OCR, as the PDF4QT page analysis sees it.
    struct ExistingText
    {
        /// A text layer written by PDF Ninja (PDF4QT) that still belongs to the page: its content, font and data are
        /// the layer's own and the fingerprint of the rest of the page is the one stored with the layer.
        bool ownLayerCurrent = false;
        /// Layer metadata of PDF Ninja are present, but the page or the layer was changed afterwards.
        bool ownLayerStale = false;
        bool searchable = false;            ///< >= 40 uncovered visible or >= 40 invisible characters
        bool hasImages = false;
        int visibleCharacters = 0;          ///< visible characters (also those of an own layer do not count here)
        int invisibleCharacters = 0;        ///< invisible characters, including those of an own layer
        std::vector<QRectF> textRectangles; ///< existing text other than the own layer, default user space
    };
    ExistingText analyzeExistingText(int pageIndex);

    /// One character as the content stream shows it.
    struct ShownCharacter
    {
        QChar character;      ///< U+FFFD for a code without a Unicode mapping
        QPointF origin;       ///< text origin in default user space
        QRectF rect;          ///< glyph box (advance x font size for a glyphless font), default user space
        bool invisible = false; ///< rendering mode 3 (invisible) or 7 (clip)
    };
    /// All characters the content stream of the page shows (visible, invisible, outside the crop box), in content
    /// order.
    std::vector<ShownCharacter> shownCharacters(int pageIndex);

    /// The characters of shownCharacters() as a string, without separators.
    QString extractText(int pageIndex);

private:
    struct Private;
    std::unique_ptr<Private> d;
    std::mutex m_mutex;
};

} // namespace pdfninja
