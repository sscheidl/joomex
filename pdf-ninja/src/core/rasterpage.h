// PDF Ninja - rendering of an anonymized page into a new lossless image
// SPDX-License-Identifier: MIT
#pragma once

#include "pagegeometry.h"

#include <QByteArray>
#include <QRectF>
#include <QStringList>

#include <atomic>
#include <vector>

namespace pdf
{
class PDFDocument;
}

namespace pdfninja
{

class PageDrawContext;

struct RasterSettings
{
    int minimumDpi = 300;                     ///< never rendered below this resolution
    int maximumDpi = 600;                     ///< upper limit when a scan has a higher resolution
    qint64 maximumPixels = 1'500'000'000;     ///< larger pages are refused with a clear message
    qint64 bandPixels = 16 * 1024 * 1024;     ///< pixels rendered at once (memory per band = 4 bytes per pixel)
};

/// A page image: 8 bits per component, DeviceGray or DeviceRGB, compressed with Flate and the PNG Paeth predictor
/// (lossless). The image covers the visible area of the page in its unrotated orientation.
struct RasterImage
{
    int width = 0;
    int height = 0;
    int dpi = 0;
    bool gray = false;
    QByteArray flateData;
};

struct RasterResult
{
    bool ok = false;
    QString error;
    QStringList renderErrors;   ///< problems reported by the engine; the page may be incomplete
    RasterImage image;
};

/// Resolution for the page image: at least minimumDpi; higher when the page contains images (scans) with a
/// higher effective resolution, limited by maximumDpi.
int chooseRasterDpi(const pdf::PDFDocument& document, int pageIndex, const PageGeometry& geometry,
                    const RasterSettings& settings);

/// Renders the visible area of the page (unrotated) band by band, overwrites the pixels of every mask with opaque
/// white (rounded outwards to whole pixels), checks that the mask pixels are white and compresses the result.
/// No pixel value of the original page under a mask, no alpha channel and no lossy compression reach the output.
RasterResult renderMaskedPage(PageDrawContext& context, const pdf::PDFDocument& document, int pageIndex,
                              const PageGeometry& geometry, const std::vector<QRectF>& userMasks,
                              const RasterSettings& settings, const std::atomic_bool* cancel);

/// Pixel rectangles of the masks in the image produced by renderMaskedPage (used by tests and validation).
std::vector<QRect> maskPixelRects(const PageGeometry& geometry, const std::vector<QRectF>& userMasks, int width,
                                  int height);

} // namespace pdfninja
