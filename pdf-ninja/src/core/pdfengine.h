// PDF Ninja - narrow adapter to the PDF4QT engine: loading and drawing pages
// SPDX-License-Identifier: MIT
#pragma once

#include "documentmodel.h"

#include <QImage>
#include <QStringList>
#include <QTransform>

#include <functional>
#include <memory>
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

    /// True if the existing page content exposes text through the PDF engine.
    bool hasSearchableText(int pageIndex);

private:
    struct Private;
    std::unique_ptr<Private> d;
    std::mutex m_mutex;
};

} // namespace pdfninja
