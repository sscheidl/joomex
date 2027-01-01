// PDF Ninja - icons drawn by the program (sharp at every scale, in the text color of the current palette)
// SPDX-License-Identifier: MIT
#include "icons.h"

#include <QApplication>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>

#include <cmath>

namespace pdfninja
{

namespace
{
enum class Kind
{
    RotateClockwise,
    RotateCounterClockwise,
    Ocr,
    Objects,
};

QColor iconColor(QIcon::Mode mode)
{
    const QPalette palette = QApplication::palette();
    if (mode == QIcon::Disabled)
    {
        return palette.color(QPalette::Disabled, QPalette::WindowText);
    }
    return palette.color(QPalette::Active, mode == QIcon::Selected ? QPalette::HighlightedText : QPalette::WindowText);
}

class DrawnIconEngine : public QIconEngine
{
public:
    explicit DrawnIconEngine(Kind kind) : m_kind(kind) {}

    QIconEngine* clone() const override { return new DrawnIconEngine(m_kind); }
    QString key() const override { return QStringLiteral("pdfninja-drawn"); }

    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override
    {
        return scaledPixmap(size, mode, state, 1.0);
    }

    QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State state, qreal scale) override
    {
        QPixmap pixmap(size * scale);
        pixmap.fill(Qt::transparent);
        pixmap.setDevicePixelRatio(scale);
        QPainter painter(&pixmap);
        paint(&painter, QRect(QPoint(), size), mode, state);
        return pixmap;
    }

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State) override
    {
        const qreal s = std::min(rect.width(), rect.height());
        if (s <= 0)
        {
            return;
        }
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->translate(rect.center().x() + 0.5 - s / 2, rect.center().y() + 0.5 - s / 2);
        const QColor color = iconColor(mode);
        const qreal stroke = std::max(1.2, s / 13.0);
        QPen pen(color, stroke, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);
        if (m_kind == Kind::Ocr)
        {
            paintOcr(painter, s, stroke);
        }
        else if (m_kind == Kind::Objects)
        {
            painter->setPen(QPen(color, stroke, Qt::DashLine, Qt::FlatCap, Qt::MiterJoin));
            painter->drawRect(QRectF(s * 0.12, s * 0.14, s * 0.58, s * 0.5));
            QPainterPath pointer;
            pointer.moveTo(s * 0.5, s * 0.42);
            pointer.lineTo(s * 0.5, s * 0.92);
            pointer.lineTo(s * 0.63, s * 0.79);
            pointer.lineTo(s * 0.84, s * 0.79);
            pointer.closeSubpath();
            painter->setPen(Qt::NoPen);
            painter->setBrush(color);
            painter->drawPath(pointer);
        }
        else
        {
            if (m_kind == Kind::RotateCounterClockwise)
            {
                painter->translate(s, 0);
                painter->scale(-1, 1);
            }
            paintRotateClockwise(painter, s, stroke, color);
        }
        painter->restore();
    }

private:
    static void paintRotateClockwise(QPainter* painter, qreal s, qreal stroke, const QColor& color)
    {
        // The page: a sheet with a folded corner in the middle (left out when the icon is very small).
        if (s >= 18)
        {
            QPen thin = painter->pen();
            thin.setWidthF(stroke * 0.85);
            painter->setPen(thin);
            const QRectF page(s * 0.37, s * 0.33, s * 0.27, s * 0.35);
            const qreal fold = s * 0.09;
            QPainterPath sheet;
            sheet.moveTo(page.left(), page.top());
            sheet.lineTo(page.right() - fold, page.top());
            sheet.lineTo(page.right(), page.top() + fold);
            sheet.lineTo(page.right(), page.bottom());
            sheet.lineTo(page.left(), page.bottom());
            sheet.closeSubpath();
            painter->drawPath(sheet);
            painter->setPen(QPen(color, stroke, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        }
        // The arrow (like the symbol ↻): a circle open at the upper right; it runs clockwise from there around the
        // bottom and ends at the top in a filled head that points to the right.
        const QPointF c(s * 0.5, s * 0.52);
        const qreal r = s * 0.38;
        const qreal start = 40.0;           // degrees, counter-clockwise from 3 o'clock (Qt's convention)
        const qreal end = 100.0 - 360.0;    // clockwise to the top
        const qreal head = std::max(3.5, s * 0.27);
        // The arc stops a little before the head, so the line does not stick out of its tip.
        const qreal shorten = qRadiansToDegrees(head * 0.35 / r);
        painter->drawArc(QRectF(c.x() - r, c.y() - r, 2 * r, 2 * r), int(start * 16), int((end + shorten - start) * 16));
        const qreal a = qDegreesToRadians(end);
        const QPointF base(c.x() + r * std::cos(a), c.y() - r * std::sin(a));
        const QPointF dir(std::sin(a), std::cos(a));          // clockwise tangent in screen coordinates
        const QPointF normal(dir.y(), -dir.x());
        QPainterPath arrow;
        arrow.moveTo(base + dir * head * 0.6);
        arrow.lineTo(base - dir * head * 0.4 + normal * head * 0.5);
        arrow.lineTo(base - dir * head * 0.4 - normal * head * 0.5);
        arrow.closeSubpath();
        painter->setBrush(color);
        painter->setPen(Qt::NoPen);
        painter->drawPath(arrow);
    }

    static void paintOcr(QPainter* painter, qreal s, qreal)
    {
        // Scan corners
        const qreal m = s * 0.12, l = s * 0.22;
        const qreal x0 = m, y0 = m, x1 = s - m, y1 = s - m;
        painter->drawPolyline(QPolygonF({ QPointF(x0, y0 + l), QPointF(x0, y0), QPointF(x0 + l, y0) }));
        painter->drawPolyline(QPolygonF({ QPointF(x1 - l, y0), QPointF(x1, y0), QPointF(x1, y0 + l) }));
        painter->drawPolyline(QPolygonF({ QPointF(x0, y1 - l), QPointF(x0, y1), QPointF(x0 + l, y1) }));
        painter->drawPolyline(QPolygonF({ QPointF(x1 - l, y1), QPointF(x1, y1), QPointF(x1, y1 - l) }));
        // Lines of text
        painter->drawLine(QPointF(s * 0.32, s * 0.38), QPointF(s * 0.68, s * 0.38));
        painter->drawLine(QPointF(s * 0.32, s * 0.5), QPointF(s * 0.68, s * 0.5));
        painter->drawLine(QPointF(s * 0.32, s * 0.62), QPointF(s * 0.56, s * 0.62));
    }

    Kind m_kind;
};
} // namespace

QIcon rotateIcon(bool clockwise)
{
    return QIcon(new DrawnIconEngine(clockwise ? Kind::RotateClockwise : Kind::RotateCounterClockwise));
}

QIcon objectsIcon()
{
    return QIcon(new DrawnIconEngine(Kind::Objects));
}

QIcon ocrIcon()
{
    return QIcon(new DrawnIconEngine(Kind::Ocr));
}

} // namespace pdfninja
