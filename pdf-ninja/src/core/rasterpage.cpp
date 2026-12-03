// PDF Ninja - rendering of an anonymized page into a new lossless image
// SPDX-License-Identifier: MIT
#include "rasterpage.h"

#include "pdfengine.h"

#include "pdfdocument.h"
#include "pdfpage.h"

#include <QImage>
#include <QPainter>

#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace pdfninja
{

int chooseRasterDpi(const pdf::PDFDocument& document, int pageIndex, const PageGeometry& geometry,
                    const RasterSettings& settings)
{
    double estimate = 0.0;
    const pdf::PDFPage* page = document.getCatalog()->getPage(size_t(pageIndex));
    const pdf::PDFObjectStorage& storage = document.getStorage();
    if (const pdf::PDFDictionary* resources = storage.getDictionaryFromObject(page->getResources()))
    {
        if (const pdf::PDFDictionary* xobjects = storage.getDictionaryFromObject(resources->get("XObject")))
        {
            const QSizeF sizePt = geometry.displaySizePoints(0);
            const double longestInch = std::max(sizePt.width(), sizePt.height()) / 72.0;
            for (size_t i = 0; i < xobjects->getCount(); ++i)
            {
                const pdf::PDFObject& object = storage.getObject(xobjects->getValue(i));
                if (!object.isStream())
                {
                    continue;
                }
                const pdf::PDFDictionary* dictionary = object.getStream()->getDictionary();
                const pdf::PDFObject& subtype = storage.getObject(dictionary->get("Subtype"));
                if (!subtype.isName() || subtype.getString() != "Image")
                {
                    continue;
                }
                const pdf::PDFObject& w = storage.getObject(dictionary->get("Width"));
                const pdf::PDFObject& h = storage.getObject(dictionary->get("Height"));
                if (w.isInt() && h.isInt() && longestInch > 0.0)
                {
                    const double longestPixels = double(std::max(w.getInteger(), h.getInteger()));
                    estimate = std::max(estimate, longestPixels / longestInch);
                }
            }
        }
    }

    int dpi = settings.minimumDpi;
    if (estimate > dpi)
    {
        // Round to whole multiples of 25 dpi; small differences come from page sizes, not from the scanner.
        dpi = int(std::lround(estimate / 25.0) * 25);
    }
    return std::clamp(dpi, settings.minimumDpi, std::max(settings.minimumDpi, settings.maximumDpi));
}

std::vector<QRect> maskPixelRects(const PageGeometry& geometry, const std::vector<QRectF>& userMasks, int width,
                                  int height)
{
    std::vector<QRect> rects;
    const QRect bounds(0, 0, width, height);
    const QTransform toImage = geometry.userToDevice(QRectF(0, 0, width, height), 0);
    for (const QRectF& mask : userMasks)
    {
        const QRectF clipped = geometry.clipToVisible(mask);
        if (clipped.isEmpty())
        {
            continue;
        }
        const QRect pixels = outwardPixelRect(toImage.mapRect(clipped), bounds);
        if (!pixels.isEmpty())
        {
            rects.push_back(pixels);
        }
    }
    return rects;
}

/// Streaming Flate encoder for rows filtered with the PNG Paeth predictor (/Predictor 15 in PDF).
class PaethFlateEncoder
{
public:
    explicit PaethFlateEncoder(int width, int components) :
        m_components(components),
        m_rowBytes(size_t(width) * size_t(components)),
        m_previous(m_rowBytes, 0),
        m_filtered(m_rowBytes + 1, 0)
    {
        m_stream = {};
        m_ok = deflateInit(&m_stream, 6) == Z_OK;
        m_output.reserve(1 << 20);
    }

    ~PaethFlateEncoder()
    {
        deflateEnd(&m_stream);
    }

    bool ok() const { return m_ok; }

    void addRow(const unsigned char* row)
    {
        m_filtered[0] = 4; // Paeth
        const size_t bpp = size_t(m_components);
        for (size_t i = 0; i < m_rowBytes; ++i)
        {
            const int a = i >= bpp ? row[i - bpp] : 0;
            const int b = m_previous[i];
            const int c = i >= bpp ? m_previous[i - bpp] : 0;
            const int p = a + b - c;
            const int pa = std::abs(p - a);
            const int pb = std::abs(p - b);
            const int pc = std::abs(p - c);
            const int predictor = (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
            m_filtered[i + 1] = static_cast<unsigned char>(row[i] - predictor);
        }
        std::copy(row, row + m_rowBytes, m_previous.begin());
        feed(m_filtered.data(), m_filtered.size(), Z_NO_FLUSH);
    }

    QByteArray finish()
    {
        feed(nullptr, 0, Z_FINISH);
        return m_ok ? std::move(m_output) : QByteArray();
    }

private:
    void feed(const unsigned char* data, size_t size, int flush)
    {
        if (!m_ok)
        {
            return;
        }
        m_stream.next_in = const_cast<Bytef*>(data);
        m_stream.avail_in = uInt(size);
        unsigned char buffer[65536];
        int rc = Z_OK;
        do
        {
            m_stream.next_out = buffer;
            m_stream.avail_out = sizeof(buffer);
            rc = deflate(&m_stream, flush);
            if (rc == Z_STREAM_ERROR)
            {
                m_ok = false;
                return;
            }
            m_output.append(reinterpret_cast<const char*>(buffer), qsizetype(sizeof(buffer) - m_stream.avail_out));
        }
        while (m_stream.avail_out == 0 || (flush == Z_FINISH && rc != Z_STREAM_END));
    }

    z_stream m_stream;
    bool m_ok = false;
    int m_components;
    size_t m_rowBytes;
    std::vector<unsigned char> m_previous;
    std::vector<unsigned char> m_filtered;
    QByteArray m_output;
};

RasterResult renderMaskedPage(PageDrawContext& context, const pdf::PDFDocument& document, int pageIndex,
                              const PageGeometry& geometry, const std::vector<QRectF>& userMasks,
                              const RasterSettings& settings, const std::atomic_bool* cancel)
{
    RasterResult result;
    const int dpi = chooseRasterDpi(document, pageIndex, geometry, settings);
    const QSizeF sizePt = geometry.displaySizePoints(0);
    const double width = std::ceil(sizePt.width() / 72.0 * dpi);
    const double height = std::ceil(sizePt.height() / 72.0 * dpi);
    if (!(width >= 1.0 && height >= 1.0) || width > 65535.0 || height > 65535.0 ||
        width * height > double(settings.maximumPixels))
    {
        result.error = QObject::tr("Page %1 is too large to rasterize at %2 dpi (%3 × %4 pixels). "
                                   "The export was stopped; nothing was written.")
                           .arg(pageIndex + 1).arg(dpi).arg(qint64(width)).arg(qint64(height));
        return result;
    }

    const int w = int(width);
    const int h = int(height);
    const QRectF full(0, 0, w, h);
    const QTransform toImage = geometry.userToDevice(full, 0);
    const std::vector<QRect> masks = maskPixelRects(geometry, userMasks, w, h);
    // Lower bound min(16, h): a page less than 16 pixels high is one band (std::clamp needs low <= high).
    const int bandHeight = int(std::clamp<qint64>(settings.bandPixels / std::max(1, w), std::min(16, h), h));

    PaethFlateEncoder rgb(w, 3);
    PaethFlateEncoder gray(w, 1);
    bool isGray = true;
    std::vector<unsigned char> rgbRow(size_t(w) * 3);
    std::vector<unsigned char> grayRow(static_cast<size_t>(w));

    QImage band(w, bandHeight, QImage::Format_RGB32);
    if (band.isNull() || !rgb.ok() || !gray.ok())
    {
        result.error = QObject::tr("Not enough memory to rasterize page %1. Nothing was written.")
                           .arg(pageIndex + 1);
        return result;
    }

    for (int y0 = 0; y0 < h; y0 += bandHeight)
    {
        if (cancel && cancel->load())
        {
            result.error = QObject::tr("Cancelled.");
            return result;
        }

        const int rows = std::min(bandHeight, h - y0);
        band.fill(Qt::white);
        {
            QPainter painter(&band);
            const QTransform bandTransform = toImage * QTransform::fromTranslate(0, -y0);
            context.draw(&painter, pageIndex, bandTransform, QRectF(0, 0, w, rows), &result.renderErrors);

            // The masks: opaque white, whole pixels, no antialiasing.
            painter.setRenderHint(QPainter::Antialiasing, false);
            painter.setCompositionMode(QPainter::CompositionMode_Source);
            for (const QRect& mask : masks)
            {
                const QRect inBand = mask.translated(0, -y0).intersected(QRect(0, 0, w, rows));
                if (!inBand.isEmpty())
                {
                    painter.fillRect(inBand, QColor(255, 255, 255));
                }
            }
        }

        // Verification: every pixel under a mask must be pure white now.
        for (const QRect& mask : masks)
        {
            const QRect inBand = mask.translated(0, -y0).intersected(QRect(0, 0, w, rows));
            for (int y = inBand.top(); y <= inBand.bottom() && !inBand.isEmpty(); ++y)
            {
                const QRgb* line = reinterpret_cast<const QRgb*>(band.constScanLine(y));
                for (int x = inBand.left(); x <= inBand.right(); ++x)
                {
                    if ((line[x] & 0x00FFFFFFu) != 0x00FFFFFFu)
                    {
                        result.error = QObject::tr("Internal check failed: a redaction area on page %1 "
                                                   "is not completely white. Nothing was written.")
                                           .arg(pageIndex + 1);
                        return result;
                    }
                }
            }
        }

        for (int y = 0; y < rows; ++y)
        {
            const QRgb* line = reinterpret_cast<const QRgb*>(band.constScanLine(y));
            for (int x = 0; x < w; ++x)
            {
                const unsigned char r = static_cast<unsigned char>(qRed(line[x]));
                const unsigned char g = static_cast<unsigned char>(qGreen(line[x]));
                const unsigned char b = static_cast<unsigned char>(qBlue(line[x]));
                rgbRow[size_t(x) * 3 + 0] = r;
                rgbRow[size_t(x) * 3 + 1] = g;
                rgbRow[size_t(x) * 3 + 2] = b;
                grayRow[size_t(x)] = r;
                if (r != g || g != b)
                {
                    isGray = false;
                }
            }
            rgb.addRow(rgbRow.data());
            if (isGray)
            {
                gray.addRow(grayRow.data());
            }
        }
    }

    result.image.width = w;
    result.image.height = h;
    result.image.dpi = dpi;
    result.image.gray = isGray;
    result.image.flateData = isGray ? gray.finish() : rgb.finish();
    if (result.image.flateData.isEmpty())
    {
        result.error = QObject::tr("The image data of page %1 could not be compressed.").arg(pageIndex + 1);
        return result;
    }
    result.ok = true;
    return result;
}

} // namespace pdfninja
