// PDF Ninja - page geometry
// SPDX-License-Identifier: MIT
#include "pagegeometry.h"

#include "pdfpage.h"

#include <QRect>
#include <algorithm>
#include <cmath>

namespace pdfninja
{

int normalizeQuarter(int quarters)
{
    const int q = quarters % 4;
    return q < 0 ? q + 4 : q;
}

PageGeometry PageGeometry::fromPage(const pdf::PDFPage* page)
{
    PageGeometry geometry;
    const QRectF mediaBox = page->getMediaBox().normalized();
    QRectF cropBox = page->getCropBox().normalized();
    if (!cropBox.isValid() || cropBox.isEmpty())
    {
        cropBox = mediaBox;
    }
    QRectF visible = cropBox.intersected(mediaBox);
    if (visible.isEmpty())
    {
        // A CropBox outside of the MediaBox is invalid; viewers fall back to the MediaBox.
        visible = mediaBox;
    }
    geometry.visibleBox = visible;

    const double userUnit = page->getUserUnit();
    geometry.userUnit = (std::isfinite(userUnit) && userUnit > 0.0) ? userUnit : 1.0;

    switch (page->getPageRotation())
    {
        case pdf::PageRotation::Rotate90:
            geometry.baseQuarter = 1;
            break;
        case pdf::PageRotation::Rotate180:
            geometry.baseQuarter = 2;
            break;
        case pdf::PageRotation::Rotate270:
            geometry.baseQuarter = 3;
            break;
        default:
            geometry.baseQuarter = 0;
            break;
    }
    return geometry;
}

QSizeF PageGeometry::displaySize(int quarter) const
{
    const QSizeF size = visibleBox.size();
    return (normalizeQuarter(quarter) % 2 == 0) ? size : size.transposed();
}

QSizeF PageGeometry::displaySizePoints(int quarter) const
{
    return displaySize(quarter) * userUnit;
}

QTransform PageGeometry::userToDevice(const QRectF& target, int quarter) const
{
    // Unrotated device coordinates of a user point (x, y):  X0 = x - L,  Y0 = T - y  (T = top, y grows upwards).
    // A clockwise quarter turn of the displayed page maps (X0, Y0) to (h - Y0, X0); applied q times this gives:
    //   q = 0:  X = x - L    Y = T - y
    //   q = 1:  X = y - B    Y = x - L
    //   q = 2:  X = R - x    Y = y - B
    //   q = 3:  X = T - y    Y = R - x
    // QTransform(m11, m12, m21, m22, dx, dy):  X = m11 * x + m21 * y + dx,  Y = m12 * x + m22 * y + dy.
    const double L = visibleBox.left();
    const double R = visibleBox.right();
    const double B = visibleBox.top();      // smaller y in a normalized QRectF = bottom edge in PDF space
    const double T = visibleBox.bottom();   // larger y = top edge in PDF space
    const QSizeF display = displaySize(quarter);
    const double sx = target.width() / display.width();
    const double sy = target.height() / display.height();
    const double tx = target.left();
    const double ty = target.top();

    switch (normalizeQuarter(quarter))
    {
        case 0:
            return QTransform(sx, 0.0, 0.0, -sy, tx - sx * L, ty + sy * T);
        case 1:
            return QTransform(0.0, sy, sx, 0.0, tx - sx * B, ty - sy * L);
        case 2:
            return QTransform(-sx, 0.0, 0.0, sy, tx + sx * R, ty - sy * B);
        default:
            return QTransform(0.0, -sy, -sx, 0.0, tx + sx * T, ty + sy * R);
    }
}

QRectF PageGeometry::clipToVisible(const QRectF& userRect) const
{
    const QRectF clipped = userRect.normalized().intersected(visibleBox);
    return clipped.isEmpty() ? QRectF() : clipped;
}

QRect outwardPixelRect(const QRectF& deviceRect, const QRect& bounds)
{
    const QRectF r = deviceRect.normalized();
    const int left = static_cast<int>(std::floor(r.left()));
    const int top = static_cast<int>(std::floor(r.top()));
    const int right = static_cast<int>(std::ceil(r.right()));     // exclusive
    const int bottom = static_cast<int>(std::ceil(r.bottom()));   // exclusive
    QRect result(QPoint(left, top), QPoint(right - 1, bottom - 1));
    return result.intersected(bounds);
}

} // namespace pdfninja
