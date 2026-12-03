// PDF Ninja - central page view with zoom and the rectangle tool for anonymization
// SPDX-License-Identifier: MIT
#include "pageview.h"

#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QPainter>
#include <QScrollBar>
#include <QStyle>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace pdfninja
{

static constexpr double MARGIN = 16.0;
static constexpr double MIN_ZOOM = 0.10;
static constexpr double MAX_ZOOM = 4.0;
static constexpr double HANDLE = 7.0;
static constexpr double MIN_MASK_PIXELS = 4.0;   ///< smaller drags are treated as accidental clicks

PageView::PageView(DocumentModel* document, RenderService* renderer, QWidget* parent) :
    QAbstractScrollArea(parent),
    m_document(document),
    m_renderer(renderer)
{
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(tr("Seitenansicht"));
    viewport()->setMouseTracking(true);
    horizontalScrollBar()->setSingleStep(24);
    verticalScrollBar()->setSingleStep(24);

    connect(renderer, &RenderService::imageReady, this, [this](const RenderKey& key, const QImage& image)
            {
                if (key == m_imageKey)
                {
                    m_image = image;
                    viewport()->update();
                }
            });
    connect(document, &DocumentModel::changed, this, [this]
            {
                const PageEntry* page = entry();
                if (!page)
                {
                    m_page = 0;
                }
                else if (m_selectedMask && std::none_of(page->masks.begin(), page->masks.end(), [this](const Mask& m) { return m.id == m_selectedMask; }))
                {
                    setSelectedMask(0);
                }
                applyZoomMode();
                updateScrollBars();
                viewport()->update();
            });
}

const PageEntry* PageView::entry() const
{
    return m_document->page(m_page);
}

const PageGeometry* PageView::geometry() const
{
    const PageEntry* page = entry();
    return page ? m_document->geometry(*page) : nullptr;
}

int PageView::quarter() const
{
    const PageEntry* page = entry();
    return page ? m_document->effectiveQuarter(*page) : 0;
}

double PageView::pixelsPerPoint() const
{
    return logicalDpiX() / 72.0;
}

QSizeF PageView::pageSizeOnScreen() const
{
    const PageGeometry* g = geometry();
    if (!g)
    {
        return QSizeF();
    }
    return g->displaySizePoints(quarter()) * (pixelsPerPoint() * m_zoom);
}

QRectF PageView::pageRect() const
{
    const QSizeF size = pageSizeOnScreen();
    const QSize area = viewport()->size();
    double x = MARGIN - horizontalScrollBar()->value();
    double y = MARGIN - verticalScrollBar()->value();
    if (size.width() + 2 * MARGIN < area.width())
    {
        x = (area.width() - size.width()) / 2.0;
    }
    if (size.height() + 2 * MARGIN < area.height())
    {
        y = (area.height() - size.height()) / 2.0;
    }
    return QRectF(QPointF(std::round(x), std::round(y)), size);
}

QTransform PageView::userToView() const
{
    const PageGeometry* g = geometry();
    return g ? g->userToDevice(pageRect(), quarter()) : QTransform();
}

void PageView::updateScrollBars()
{
    const QSizeF size = pageSizeOnScreen();
    const QSize area = viewport()->size();
    horizontalScrollBar()->setRange(0, std::max(0, int(std::ceil(size.width() + 2 * MARGIN)) - area.width()));
    verticalScrollBar()->setRange(0, std::max(0, int(std::ceil(size.height() + 2 * MARGIN)) - area.height()));
    horizontalScrollBar()->setPageStep(area.width());
    verticalScrollBar()->setPageStep(area.height());
}

void PageView::applyZoomMode()
{
    const PageGeometry* g = geometry();
    if (!g || m_zoomMode == ZoomMode::Custom)
    {
        return;
    }
    const QSizeF points = g->displaySizePoints(quarter()) * pixelsPerPoint();
    // The vertical scroll bar takes space when the page is higher than the view; reserve it for "fit width".
    const double scrollBar = style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    const double width = std::max(50.0, viewport()->width() - 2 * MARGIN - (m_zoomMode == ZoomMode::FitWidth ? scrollBar : 0.0));
    const double height = std::max(50.0, viewport()->height() - 2 * MARGIN);
    double zoom = width / points.width();
    if (m_zoomMode == ZoomMode::FitPage)
    {
        zoom = std::min(zoom, height / points.height());
    }
    zoom = std::clamp(zoom, MIN_ZOOM, MAX_ZOOM);
    if (std::abs(zoom - m_zoom) > 1e-6)
    {
        m_zoom = zoom;
        Q_EMIT zoomChanged(m_zoom);
    }
}

void PageView::setPage(PageUid uid)
{
    if (uid == m_page)
    {
        return;
    }
    cancelDrag();
    m_page = uid;
    setSelectedMask(0);
    applyZoomMode();
    updateScrollBars();
    verticalScrollBar()->setValue(0);
    viewport()->update();
}

void PageView::setToolActive(bool active)
{
    if (m_toolActive == active)
    {
        return;
    }
    m_toolActive = active;
    cancelDrag();
    viewport()->setCursor(active ? Qt::CrossCursor : Qt::ArrowCursor);
    viewport()->update();
}

void PageView::setZoom(double zoom)
{
    zoom = std::clamp(zoom, MIN_ZOOM, MAX_ZOOM);
    m_zoomMode = ZoomMode::Custom;
    if (std::abs(zoom - m_zoom) < 1e-6)
    {
        return;
    }
    // Keep the point in the middle of the view in place.
    const QPointF center(viewport()->width() / 2.0, viewport()->height() / 2.0);
    const QPointF userCenter = userToView().inverted().map(center);
    m_zoom = zoom;
    updateScrollBars();
    const QPointF newCenter = userToView().map(userCenter);
    horizontalScrollBar()->setValue(horizontalScrollBar()->value() + int(std::round(newCenter.x() - center.x())));
    verticalScrollBar()->setValue(verticalScrollBar()->value() + int(std::round(newCenter.y() - center.y())));
    Q_EMIT zoomChanged(m_zoom);
    viewport()->update();
}

void PageView::setZoomMode(ZoomMode mode)
{
    m_zoomMode = mode;
    applyZoomMode();
    updateScrollBars();
    viewport()->update();
}

void PageView::zoomIn()
{
    setZoom(m_zoom * 1.25);
}

void PageView::zoomOut()
{
    setZoom(m_zoom / 1.25);
}

void PageView::setSelectedMask(MaskUid mask)
{
    if (m_selectedMask != mask)
    {
        m_selectedMask = mask;
        Q_EMIT selectedMaskChanged(mask);
        viewport()->update();
    }
}

bool PageView::deleteSelectedMask()
{
    if (!m_selectedMask || !m_document->removeMask(m_page, m_selectedMask))
    {
        return false;
    }
    setSelectedMask(0);
    return true;
}

QRectF PageView::selectedMaskViewRect() const
{
    const PageEntry* page = entry();
    if (!page)
    {
        return QRectF();
    }
    for (const Mask& mask : page->masks)
    {
        if (mask.id == m_selectedMask)
        {
            return userToView().mapRect(mask.rect);
        }
    }
    return QRectF();
}

static QRectF handleRect(const QRectF& r, int handle)
{
    const QPointF points[8] = { r.topLeft(), QPointF(r.center().x(), r.top()), r.topRight(), QPointF(r.right(), r.center().y()),
                                r.bottomRight(), QPointF(r.center().x(), r.bottom()), r.bottomLeft(), QPointF(r.left(), r.center().y()) };
    return QRectF(points[handle] - QPointF(HANDLE / 2, HANDLE / 2), QSizeF(HANDLE, HANDLE));
}

int PageView::handleAt(const QPointF& pos, const QRectF& rect) const
{
    if (rect.isNull())
    {
        return -1;
    }
    for (int i = 0; i < 8; ++i)
    {
        if (handleRect(rect, i).adjusted(-3, -3, 3, 3).contains(pos))
        {
            return i;
        }
    }
    return -1;
}

MaskUid PageView::maskAt(const QPointF& pos) const
{
    const PageEntry* page = entry();
    if (!page)
    {
        return 0;
    }
    const QTransform t = userToView();
    for (auto it = page->masks.rbegin(); it != page->masks.rend(); ++it)
    {
        if (t.mapRect(it->rect).adjusted(-2, -2, 2, 2).contains(pos))
        {
            return it->id;
        }
    }
    return 0;
}

QRectF PageView::dragViewRect() const
{
    const QPointF delta = m_dragNow - m_dragStart;
    switch (m_drag)
    {
        case Drag::Create:
            return QRectF(m_dragStart, m_dragNow).normalized();
        case Drag::Move:
            return m_dragOriginal.translated(delta);
        case Drag::Resize:
        {
            QRectF r = m_dragOriginal;
            const int h = m_handle;
            if (h == 0 || h == 6 || h == 7)
                r.setLeft(r.left() + delta.x());
            if (h == 2 || h == 3 || h == 4)
                r.setRight(r.right() + delta.x());
            if (h == 0 || h == 1 || h == 2)
                r.setTop(r.top() + delta.y());
            if (h == 4 || h == 5 || h == 6)
                r.setBottom(r.bottom() + delta.y());
            return r.normalized();
        }
        default:
            return QRectF();
    }
}

void PageView::cancelDrag()
{
    if (m_drag != Drag::None)
    {
        m_drag = Drag::None;
        viewport()->update();
    }
}

void PageView::paintEvent(QPaintEvent*)
{
    QPainter painter(viewport());
    painter.fillRect(viewport()->rect(), palette().color(QPalette::Mid));
    const PageEntry* page = entry();
    const PageGeometry* g = geometry();
    if (!page || !g)
    {
        painter.setPen(palette().color(QPalette::WindowText));
        painter.drawText(viewport()->rect(), Qt::AlignCenter, tr("Öffnen Sie eine PDF-Datei (Strg+O) oder ziehen Sie sie hierher."));
        return;
    }

    const QRectF rect = pageRect();
    painter.fillRect(rect.translated(3, 3), QColor(0, 0, 0, 60));
    painter.fillRect(rect, Qt::white);

    const qreal dpr = devicePixelRatioF();
    const RenderKey key{ page->source, page->sourcePage, quarter(), (rect.size() * dpr).toSize() };
    if (!(key == m_imageKey))
    {
        m_imageKey = key;
        m_image = m_renderer->image(key, true);
    }
    QImage image = m_image;
    if (image.isNull())
    {
        image = m_renderer->anyCachedImage(page->source, page->sourcePage, quarter());
    }
    if (!image.isNull())
    {
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter.drawImage(rect, image);
    }

    // Masks: white area as in the result; the dashed frame is only shown here.
    const QTransform t = userToView();
    const QColor accent(0, 102, 204);
    painter.setRenderHint(QPainter::Antialiasing, false);
    for (const Mask& mask : page->masks)
    {
        QRectF r = t.mapRect(mask.rect);
        if (mask.id == m_selectedMask && (m_drag == Drag::Move || m_drag == Drag::Resize))
        {
            r = dragViewRect();
        }
        painter.fillRect(r, Qt::white);
        QPen pen(accent, 1, mask.id == m_selectedMask ? Qt::SolidLine : Qt::DashLine);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(r.adjusted(0, 0, -1, -1));
    }
    if (m_drag == Drag::Create)
    {
        const QRectF r = dragViewRect().intersected(rect);
        painter.fillRect(r, QColor(255, 255, 255, 230));
        painter.setPen(QPen(accent, 1, Qt::DashLine));
        painter.drawRect(r.adjusted(0, 0, -1, -1));
    }
    if (hasFocus())
    {
        // Visible keyboard focus.
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(palette().color(QPalette::Highlight), 2));
        painter.drawRect(QRectF(viewport()->rect()).adjusted(1, 1, -1, -1));
    }
    const QRectF selected = (m_drag == Drag::Move || m_drag == Drag::Resize) ? dragViewRect() : selectedMaskViewRect();
    if (!selected.isNull())
    {
        painter.setPen(QPen(accent, 1));
        painter.setBrush(Qt::white);
        for (int i = 0; i < 8; ++i)
        {
            painter.drawRect(handleRect(selected, i));
        }
    }
}

void PageView::resizeEvent(QResizeEvent* event)
{
    QAbstractScrollArea::resizeEvent(event);
    applyZoomMode();
    updateScrollBars();
}

void PageView::scrollContentsBy(int, int)
{
    viewport()->update();
}

void PageView::updateCursor(const QPointF& pos)
{
    const int handle = handleAt(pos, selectedMaskViewRect());
    if (handle >= 0)
    {
        static const Qt::CursorShape shapes[8] = { Qt::SizeFDiagCursor, Qt::SizeVerCursor, Qt::SizeBDiagCursor, Qt::SizeHorCursor,
                                                   Qt::SizeFDiagCursor, Qt::SizeVerCursor, Qt::SizeBDiagCursor, Qt::SizeHorCursor };
        viewport()->setCursor(shapes[handle]);
    }
    else if (maskAt(pos))
    {
        viewport()->setCursor(Qt::SizeAllCursor);
    }
    else
    {
        viewport()->setCursor(m_toolActive ? Qt::CrossCursor : Qt::ArrowCursor);
    }
}

void PageView::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton || !entry())
    {
        QAbstractScrollArea::mousePressEvent(event);
        return;
    }
    const QPointF pos = event->position();
    m_dragStart = m_dragNow = pos;
    const int handle = handleAt(pos, selectedMaskViewRect());
    if (handle >= 0)
    {
        m_drag = Drag::Resize;
        m_handle = handle;
        m_dragOriginal = selectedMaskViewRect();
    }
    else if (const MaskUid mask = maskAt(pos))
    {
        setSelectedMask(mask);
        m_drag = Drag::Move;
        m_dragOriginal = selectedMaskViewRect();
    }
    else if (m_toolActive && pageRect().contains(pos))
    {
        setSelectedMask(0);
        m_drag = Drag::Create;
    }
    else
    {
        setSelectedMask(0);
        m_drag = Drag::None;
    }
    viewport()->update();
}

void PageView::mouseMoveEvent(QMouseEvent* event)
{
    if (m_drag == Drag::None)
    {
        updateCursor(event->position());
        return;
    }
    m_dragNow = event->position();
    viewport()->update();
}

void PageView::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton || m_drag == Drag::None)
    {
        return;
    }
    m_dragNow = event->position();
    const Drag drag = m_drag;
    const QRectF viewRect = dragViewRect().intersected(pageRect());
    m_drag = Drag::None;
    const QTransform toUser = userToView().inverted();

    if (drag == Drag::Create)
    {
        if (viewRect.width() >= MIN_MASK_PIXELS && viewRect.height() >= MIN_MASK_PIXELS)
        {
            const MaskUid id = m_document->addMask(m_page, toUser.mapRect(viewRect));
            setSelectedMask(id);
        }
    }
    else if ((m_dragNow - m_dragStart).manhattanLength() >= 1.0 && viewRect.width() >= MIN_MASK_PIXELS &&
             viewRect.height() >= MIN_MASK_PIXELS)
    {
        m_document->setMaskRect(m_page, m_selectedMask, toUser.mapRect(viewRect));
    }
    updateCursor(event->position());
    viewport()->update();
}

void PageView::wheelEvent(QWheelEvent* event)
{
    if (event->modifiers().testFlag(Qt::ControlModifier))
    {
        const int delta = event->angleDelta().y();
        if (delta > 0)
        {
            zoomIn();
        }
        else if (delta < 0)
        {
            zoomOut();
        }
        event->accept();
        return;
    }
    QAbstractScrollArea::wheelEvent(event);
}

void PageView::keyPressEvent(QKeyEvent* event)
{
    switch (event->key())
    {
        case Qt::Key_Escape:
            if (m_drag != Drag::None)
            {
                cancelDrag();
            }
            else if (m_selectedMask)
            {
                setSelectedMask(0);
            }
            else if (m_toolActive)
            {
                setToolActive(false);
                Q_EMIT toolDeactivated();
            }
            event->accept();
            return;
        case Qt::Key_Delete:
        case Qt::Key_Backspace:
            if (deleteSelectedMask())
            {
                event->accept();
                return;
            }
            break;
        case Qt::Key_PageDown:
            if (verticalScrollBar()->value() >= verticalScrollBar()->maximum())
            {
                Q_EMIT nextPageRequested();
                event->accept();
                return;
            }
            break;
        case Qt::Key_PageUp:
            if (verticalScrollBar()->value() <= verticalScrollBar()->minimum())
            {
                Q_EMIT previousPageRequested();
                event->accept();
                return;
            }
            break;
        default:
            break;
    }
    QAbstractScrollArea::keyPressEvent(event);
}

void PageView::contextMenuEvent(QContextMenuEvent* event)
{
    const MaskUid mask = maskAt(event->pos());
    if (!mask)
    {
        return;
    }
    setSelectedMask(mask);
    QMenu menu(this);
    QAction* remove = menu.addAction(tr("Anonymisierung entfernen"));
    if (menu.exec(event->globalPos()) == remove)
    {
        deleteSelectedMask();
    }
}

void PageView::focusOutEvent(QFocusEvent* event)
{
    cancelDrag();
    QAbstractScrollArea::focusOutEvent(event);
    viewport()->update();
}

void PageView::focusInEvent(QFocusEvent* event)
{
    QAbstractScrollArea::focusInEvent(event);
    viewport()->update();
}

} // namespace pdfninja
