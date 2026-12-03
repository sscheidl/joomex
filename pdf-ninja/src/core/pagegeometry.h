// PDF Ninja - page geometry: one place for every mapping between PDF user space and pixels.
// SPDX-License-Identifier: MIT
#pragma once

#include <QRectF>
#include <QSizeF>
#include <QTransform>

namespace pdf
{
class PDFPage;
}

namespace pdfninja
{

/// Normalizes a number of clockwise quarter turns to 0..3.
int normalizeQuarter(int quarters);

/// Geometry of one source page.
///
/// Masks are stored in the default user space of the source page (PDF units of the page, origin and axes as in
/// the page content), so they do not depend on zoom, scrolling, screen DPI or a later rotation of the page.
/// The visible area is the CropBox clipped to the MediaBox (ISO 32000-2, 14.11.2). /Rotate and a rotation chosen
/// by the user are applied only when the page is drawn: quarter = (baseQuarter + userQuarter) mod 4, clockwise.
struct PageGeometry
{
    QRectF visibleBox;      ///< CropBox ∩ MediaBox in user space, normalized (left, bottom = x, y; y grows upwards)
    double userUnit = 1.0;  ///< /UserUnit: size of one user space unit in 1/72 inch
    int baseQuarter = 0;    ///< /Rotate of the page in clockwise quarter turns

    static PageGeometry fromPage(const pdf::PDFPage* page);

    /// Size of the visible area in user space units, as displayed with the given absolute quarter.
    QSizeF displaySize(int quarter) const;

    /// Physical size of the visible area in points (1/72 inch), as displayed with the given absolute quarter.
    QSizeF displaySizePoints(int quarter) const;

    /// Maps user space to a device rectangle (y grows downwards) that shows the visible area with the given
    /// absolute quarter. The whole visible area is mapped exactly onto \p target.
    QTransform userToDevice(const QRectF& target, int quarter) const;

    /// Clips a rectangle in user space to the visible area. Returns an empty rectangle when nothing is visible.
    QRectF clipToVisible(const QRectF& userRect) const;
};

/// Smallest integer pixel rectangle that contains \p deviceRect completely (floor of the start, ceil of the end),
/// clipped to \p bounds. Used for masks: a mask is never smaller than requested, so no thin strip remains.
QRect outwardPixelRect(const QRectF& deviceRect, const QRect& bounds);

} // namespace pdfninja
