// PDF Ninja - central page view with zoom and the rectangle tool for anonymization
// SPDX-License-Identifier: MIT
#include "pageview.h"

#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QScrollBar>
#include <QStyle>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <set>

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
    setAccessibleName(tr("Page view"));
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
                if (m_textEditor && (!page || page->edited != m_textPage))
                {
                    closeTextEditor(false);   // the line may look different now (undo); a turned page keeps it
                }
                if (!page)
                {
                    m_page = 0;
                }
                else if (m_selectedMask && std::none_of(page->masks.begin(), page->masks.end(), [this](const Mask& m) { return m.id == m_selectedMask; }))
                {
                    setSelectedMask(0);
                }
                // Undo or an edit can take the selected object away.
                if (m_selectedElement >= 0 && elementViewRect(m_selectedElement).isNull())
                {
                    setSelectedElement(-1);
                }
                m_hoveredElement = -1;
                applyZoomMode();
                updateScrollBars();
                placeTextEditor();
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
    if (!closeTextEditor(entry() != nullptr))
    {
        return;   // the typed text is not lost by looking at another page
    }
    cancelDrag();
    m_page = uid;
    setSelectedMask(0);
    setSelectedElement(-1);
    m_hoveredElement = -1;
    explainPage();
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

void PageView::setEditActive(bool active)
{
    if (m_editActive == active)
    {
        return;
    }
    if (!closeTextEditor(true))
    {
        return;
    }
    m_newText = false;
    m_editActive = active;
    cancelDrag();
    setSelectedMask(0);
    setSelectedElement(-1);
    m_hoveredElement = -1;
    viewport()->setCursor(Qt::ArrowCursor);
    viewport()->update();
    explainPage();
}

std::shared_ptr<const PageContent> PageView::content() const
{
    const std::shared_ptr<const PageContent> content = m_editActive ? m_document->pageContent(m_page) : nullptr;
    return content && content->isEditable() ? content : nullptr;
}

void PageView::explainPage()
{
    if (m_editActive && entry())
    {
        const std::shared_ptr<const PageContent> content = m_document->pageContent(m_page);
        if (content && !content->isEditable())
        {
            Q_EMIT messageRequested(content->error);
        }
    }
}

QRectF PageView::elementViewRect(int element) const
{
    const std::shared_ptr<const PageContent> c = content();
    const QRectF box = c ? c->editedBounds(element, m_document->pageEdits(m_page)) : QRectF();
    return box.isEmpty() ? QRectF() : userToView().mapRect(box);
}

void PageView::setSelectedElement(int element)
{
    if (m_selectedElement != element)
    {
        m_selectedElement = element;
        Q_EMIT selectedElementChanged(element);
        viewport()->update();
    }
}

bool PageView::reportEdit(bool done, const QString& error, const QString& notice)
{
    QStringList messages{ done ? notice : error };
    // Rule R2, said once per page, not with every step.
    const std::shared_ptr<const PageContent> c = done ? content() : nullptr;
    if (c && !c->invisibleText.empty() && m_textLayerNotice != m_page && losesInvisibleText(*c, m_document->pageEdits(m_page)))
    {
        m_textLayerNotice = m_page;
        messages << tr("This page loses its invisible text from a text recognition. Recognize the text again after editing.");
    }
    messages.removeAll(QString());
    if (messages.isEmpty())
    {
        return false;
    }
    Q_EMIT messageRequested(messages.join(QLatin1Char(' ')));
    return true;
}

bool PageView::deleteSelectedElement()
{
    if (!closeTextEditor(true) || m_selectedElement < 0)
    {
        return false;
    }
    QString error;
    const bool done = m_document->deleteElement(m_page, m_selectedElement, &error);
    reportEdit(done, error);
    return done;
}

bool PageView::orderSelectedElement(bool toFront)
{
    if (!closeTextEditor(true) || m_selectedElement < 0)
    {
        return false;
    }
    QString error;
    const bool done = m_document->orderElement(m_page, m_selectedElement, toFront, &error);
    reportEdit(done, error);
    return done;
}

bool PageView::editSelectedText(const QPointF& viewPos)
{
    if (!closeTextEditor(true))
    {
        return false;
    }
    const std::shared_ptr<const PageContent> c = content();
    if (!c || m_selectedElement < 0 || c->elements[size_t(m_selectedElement)].kind != PageElement::Kind::Text)
    {
        return false;
    }
    const TextLine line = m_document->textLine(m_page, m_selectedElement, userToView().inverted().map(viewPos));
    if (line.segments.empty())
    {
        Q_EMIT messageRequested(tr("This text cannot be changed."));
        return false;
    }
    if (2 * line.text.count(QChar(QChar::ReplacementCharacter)) > line.text.size())
    {
        Q_EMIT messageRequested(tr("The file does not say which letters this text shows. It can only be moved or deleted."));
        return false;
    }
    m_textSegment = line.segments.front();
    m_textBounds = line.bounds;
    m_textSize = line.size * geometry()->userUnit;
    m_textPage = entry()->edited;
    m_textEditor = new QLineEdit(line.text, viewport());
    m_textEditor->setObjectName(QStringLiteral("textEditor"));
    m_textEditor->setAccessibleName(tr("Text of the line"));
    m_textEditor->setModified(false);
    m_textEditor->installEventFilter(this);
    placeTextEditor();
    m_textEditor->show();
    m_textEditor->setFocus();
    m_textEditor->setCursorPosition(m_textEditor->cursorPositionAt(m_textEditor->mapFrom(viewport(), viewPos.toPoint())));
    Q_EMIT messageRequested(tr("Return applies the new text, Esc keeps the old one."));
    return true;
}

void PageView::placeTextEditor()
{
    if (!m_textEditor)
    {
        return;
    }
    const QRectF line = userToView().mapRect(m_textBounds);
    QFont font = m_textEditor->font();
    font.setPixelSize(std::clamp(qRound(m_textSize * pixelsPerPoint() * m_zoom), 12, 40));
    m_textEditor->setFont(font);
    const int height = m_textEditor->sizeHint().height();
    const int width = std::clamp(qRound(line.width()) + 60, 220, std::max(220, viewport()->width() - 8));
    const int x = std::clamp(qRound(line.left()) - 4, 4, std::max(4, viewport()->width() - width - 4));
    m_textEditor->setGeometry(x, qRound(line.center().y()) - height / 2, width, height);
}

bool PageView::finishTextEditing(QString* error)
{
    if (closeTextEditor(true, error))
    {
        return true;
    }
    m_textEditor->setFocus();
    return false;
}

bool PageView::closeTextEditor(bool apply, QString* reason)
{
    if (!m_textEditor || m_applyingText)
    {
        return true;
    }
    bool told = false;
    if (apply && m_textEditor->isModified())
    {
        QString error, notice;
        m_applyingText = true;
        const bool done = m_document->changeText(m_page, m_textSegment, m_textEditor->text(), &error, &notice);
        m_applyingText = false;
        if (!done && !error.isEmpty())
        {
            // The text stays where it was typed (review of 2027-01-02, B2).
            error += QLatin1Char(' ') + tr("Your text is still in the line: change it, or press Esc to keep the old one.");
            reportEdit(false, error);
            viewport()->update();
            if (reason)
            {
                *reason = error;
            }
            return false;
        }
        told = reportEdit(done, error, notice);
    }
    // First forget the editor: taking the focus away comes back here.
    QLineEdit* editor = m_textEditor;
    m_textEditor = nullptr;
    m_textPage.reset();
    editor->removeEventFilter(this);
    const bool hadFocus = editor->hasFocus();
    editor->hide();
    editor->deleteLater();
    if (hadFocus)
    {
        setFocus();
    }
    if (!told)
    {
        Q_EMIT messageRequested(QString());
    }
    viewport()->update();
    return true;
}

static QRectF handleRect(const QRectF& r, int handle);

void PageView::startNewText()
{
    if (!content())
    {
        explainPage();
        return;
    }
    if (!closeTextEditor(true))
    {
        return;
    }
    setSelectedElement(-1);
    m_newText = true;
    viewport()->setCursor(Qt::CrossCursor);
    Q_EMIT messageRequested(tr("Draw a rectangle where the text shall be, or click there. Esc cancels."));
}

void PageView::selectLastElement()
{
    if (const std::shared_ptr<const PageContent> c = content())
    {
        setSelectedElement(int(c->elements.size()) - 1);
        setFocus();
    }
}

void PageView::requestNewText(const QRectF& viewRect)
{
    m_newText = false;
    viewport()->setCursor(Qt::ArrowCursor);
    const QRectF area = pageRect();
    QRectF rect = viewRect;
    if (rect.width() < 12)   // a click: up to the margin, but not wider than a note
    {
        const double point = pixelsPerPoint() * m_zoom;
        rect.setWidth(std::clamp(area.right() - rect.left() - 36 * point, 60 * point, 280 * point));
    }
    // The text is upright as the page is shown, also on a turned page. Its size and width are in points, whatever the
    // unit of the page is (/UserUnit); the matrix leads from points to that unit.
    const double unit = geometry()->userUnit;
    const QTransform toUser = userToView().inverted();
    const QPointF corner = toUser.map(rect.topLeft());
    const QPointF right = toUser.map(rect.topRight()) - corner, down = toUser.map(rect.topLeft() + QPointF(0, 1)) - corner;
    const double width = std::hypot(right.x(), right.y()), height = std::hypot(down.x(), down.y());
    AddedText text;
    text.matrix = QTransform(right.x() / width / unit, right.y() / width / unit, -down.x() / height / unit, -down.y() / height / unit,
                             corner.x(), corner.y());
    text.width = width * unit;
    // As large as the nearest text of the page.
    if (const std::shared_ptr<const PageContent> c = content())
    {
        const PageEdits edits = m_document->pageEdits(m_page);
        double best = 1e18;
        int nearest = -1;
        for (int i = 0; i < int(c->elements.size()); ++i)
        {
            const QRectF box = c->elements[size_t(i)].kind == PageElement::Kind::Text ? c->editedBounds(i, edits) : QRectF();
            const double dx = std::max({ box.left() - corner.x(), corner.x() - box.right(), 0.0 });
            const double dy = std::max({ box.top() - corner.y(), corner.y() - box.bottom(), 0.0 });
            if (!box.isEmpty() && std::hypot(dx, dy) < best)
            {
                best = std::hypot(dx, dy);
                nearest = i;
            }
        }
        const double size = nearest < 0 ? 0.0 : m_document->textLine(m_page, nearest, corner).size * unit;
        if (size > 0)
        {
            text.size = std::clamp(std::round(size * 2) / 2, 6.0, 48.0);
        }
    }
    Q_EMIT newTextRequested(text);
}

int PageView::elementHandleAt(const QPointF& pos) const
{
    const QRectF box = elementViewRect(m_selectedElement);
    const std::shared_ptr<const PageContent> c = content();
    if (box.isNull() || !c || !c->elements[size_t(m_selectedElement)].movable)
    {
        return -1;
    }
    for (const int corner : { 0, 2, 4, 6 })
    {
        if (handleRect(box.adjusted(-6, -6, 6, 6), corner).adjusted(-2, -2, 2, 2).contains(pos))
        {
            return corner;
        }
    }
    return -1;
}

double PageView::resizeFactor() const
{
    // The opposite corner stays; the mouse is projected on the diagonal, so the proportions stay as well.
    const QPointF corners[4] = { m_dragOriginal.topLeft(), m_dragOriginal.topRight(), m_dragOriginal.bottomRight(), m_dragOriginal.bottomLeft() };
    const QPointF fixed = corners[(m_handle / 2 + 2) % 4], diagonal = corners[m_handle / 2] - fixed;
    const double length = QPointF::dotProduct(diagonal, diagonal);
    const double factor = length > 0 ? QPointF::dotProduct(diagonal + m_dragNow - m_dragStart, diagonal) / length : 1.0;
    return std::clamp(factor, 0.05, 20.0);
}

bool PageView::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_textEditor && m_textEditor)
    {
        if (event->type() == QEvent::KeyPress)
        {
            const int key = static_cast<QKeyEvent*>(event)->key();
            if (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Escape || key == Qt::Key_Tab)
            {
                closeTextEditor(key != Qt::Key_Escape);
                return true;
            }
        }
        else if (event->type() == QEvent::FocusOut && static_cast<QFocusEvent*>(event)->reason() != Qt::PopupFocusReason &&
                 static_cast<QFocusEvent*>(event)->reason() != Qt::ActiveWindowFocusReason)
        {
            closeTextEditor(true);
        }
    }
    return QAbstractScrollArea::eventFilter(watched, event);
}

void PageView::mouseDoubleClickEvent(QMouseEvent* event)
{
    const std::shared_ptr<const PageContent> c = content();
    if (event->button() != Qt::LeftButton || !c)
    {
        QAbstractScrollArea::mouseDoubleClickEvent(event);
        return;
    }
    if (!closeTextEditor(true))
    {
        m_textEditor->setFocus();
        return;
    }
    // The text at this place, also when something smaller is in front of it.
    const QPointF point = userToView().inverted().map(event->position());
    const double tolerance = 3.0 / std::max(0.01, pixelsPerPoint() * m_zoom);
    const PageEdits edits = m_document->pageEdits(m_page);
    std::set<int> seen;
    for (int hit = c->elementAt(point, tolerance, edits); hit >= 0 && seen.insert(hit).second; hit = c->elementAt(point, tolerance, edits, hit))
    {
        if (c->elements[size_t(hit)].kind == PageElement::Kind::Text)
        {
            cancelDrag();
            setSelectedElement(hit);
            editSelectedText(event->position());
            return;
        }
    }
}

bool PageView::moveSelectedElement(const QPointF& viewDelta)
{
    if (!closeTextEditor(true) || m_selectedElement < 0)
    {
        return false;
    }
    const QTransform toUser = userToView().inverted();
    QString error;
    const bool done = m_document->moveElement(m_page, m_selectedElement, toUser.map(viewDelta) - toUser.map(QPointF(0, 0)), &error);
    reportEdit(done, error);
    return done;
}

bool PageView::focusNextPrevChild(bool next)
{
    // With the object tool, Tab goes through the objects of the page; Esc ends the tool.
    const std::shared_ptr<const PageContent> c = content();
    const int count = c ? int(c->elements.size()) : 0;
    for (int step = 1; step <= count; ++step)
    {
        const int start = m_selectedElement < 0 ? (next ? -1 : 0) : m_selectedElement;
        const int candidate = ((start + (next ? step : -step)) % count + count) % count;
        if (!elementViewRect(candidate).isNull())
        {
            setSelectedElement(candidate);
            return true;
        }
    }
    return QAbstractScrollArea::focusNextPrevChild(next);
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
    placeTextEditor();
    viewport()->update();
}

void PageView::setZoomMode(ZoomMode mode)
{
    m_zoomMode = mode;
    applyZoomMode();
    updateScrollBars();
    placeTextEditor();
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
        painter.drawText(viewport()->rect(), Qt::AlignCenter, tr("Open a PDF file (Ctrl+O) or drop it here."));
        return;
    }

    const QRectF rect = pageRect();
    painter.fillRect(rect.translated(3, 3), QColor(0, 0, 0, 60));
    painter.fillRect(rect, Qt::white);

    const qreal dpr = devicePixelRatioF();
    const RenderKey key{ page->source, page->sourcePage, quarter(), (rect.size() * dpr).toSize(),
                         page->edited ? page->edited->id : 0 };
    if (!(key == m_imageKey))
    {
        // After an edit the page stays visible as it was until the new image is there.
        const bool samePage = key.source == m_imageKey.source && key.page == m_imageKey.page && key.quarter == m_imageKey.quarter &&
                              key.edit != m_imageKey.edit;
        const QImage previous = samePage ? m_image : QImage();
        m_imageKey = key;
        m_image = m_renderer->image(key, true, page->edited);
        if (m_image.isNull())
        {
            m_image = previous;
        }
    }
    QImage image = m_image;
    if (image.isNull())
    {
        image = m_renderer->anyCachedImage(page->source, page->sourcePage, quarter(), key.edit);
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
    if (m_editActive)
    {
        painter.setBrush(Qt::NoBrush);
        if (m_hoveredElement >= 0 && m_hoveredElement != m_selectedElement && m_drag == Drag::None)
        {
            painter.setPen(QPen(accent, 1, Qt::DotLine));
            painter.drawRect(elementViewRect(m_hoveredElement).adjusted(-1, -1, 1, 1));
        }
        QRectF box = elementViewRect(m_selectedElement);
        if (!box.isNull())
        {
            if (m_drag == Drag::MoveElement)
            {
                // The object under the mouse: its part of the page image, half transparent.
                const QPointF delta = m_dragNow - m_dragStart;
                if (!image.isNull())
                {
                    const double sx = image.width() / rect.width(), sy = image.height() / rect.height();
                    const QRectF part((box.left() - rect.left()) * sx, (box.top() - rect.top()) * sy, box.width() * sx, box.height() * sy);
                    painter.setOpacity(0.6);
                    painter.drawImage(box.translated(delta), image, part);
                    painter.setOpacity(1.0);
                }
                box.translate(delta);
            }
            if (m_drag == Drag::ResizeElement)
            {
                const double factor = resizeFactor();
                const QPointF corners[4] = { box.topLeft(), box.topRight(), box.bottomRight(), box.bottomLeft() };
                const QPointF fixed = corners[(m_handle / 2 + 2) % 4];
                const QRectF old = box;
                box = QRectF(fixed + (old.topLeft() - fixed) * factor, old.size() * factor);
                if (!image.isNull())
                {
                    const double sx = image.width() / rect.width(), sy = image.height() / rect.height();
                    painter.setOpacity(0.6);
                    painter.drawImage(box, image, QRectF((old.left() - rect.left()) * sx, (old.top() - rect.top()) * sy, old.width() * sx, old.height() * sy));
                    painter.setOpacity(1.0);
                }
            }
            painter.setPen(QPen(accent, 2));
            painter.drawRect(box.adjusted(-2, -2, 2, 2));
            const std::shared_ptr<const PageContent> c = content();
            if (m_drag == Drag::None && c && c->elements[size_t(m_selectedElement)].movable && !m_textEditor)
            {
                painter.setPen(QPen(accent, 1));
                painter.setBrush(Qt::white);
                for (const int corner : { 0, 2, 4, 6 })
                {
                    painter.drawRect(handleRect(box.adjusted(-6, -6, 6, 6), corner));
                }
                painter.setBrush(Qt::NoBrush);
            }
        }
        if (m_drag == Drag::NewText)
        {
            painter.setPen(QPen(accent, 1, Qt::DashLine));
            painter.drawRect(QRectF(m_dragStart, m_dragNow).normalized().intersected(rect));
        }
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
    placeTextEditor();
}

void PageView::scrollContentsBy(int, int)
{
    placeTextEditor();
    viewport()->update();
}

void PageView::updateCursor(const QPointF& pos)
{
    if (m_editActive)
    {
        const std::shared_ptr<const PageContent> c = content();
        const QTransform toUser = userToView().inverted();
        const double tolerance = 3.0 / std::max(0.01, pixelsPerPoint() * m_zoom);
        const int hovered = c && pageRect().contains(pos) ? c->elementAt(toUser.map(pos), tolerance, m_document->pageEdits(m_page)) : -1;
        if (hovered != m_hoveredElement)
        {
            m_hoveredElement = hovered;
            viewport()->update();
        }
        const int corner = elementHandleAt(pos);
        viewport()->setCursor(m_newText ? Qt::CrossCursor : corner >= 0 ? (corner % 4 == 0 ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor)
                              : hovered >= 0 ? Qt::SizeAllCursor : Qt::ArrowCursor);
        return;
    }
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
    if (!closeTextEditor(true))
    {
        m_textEditor->setFocus();
        return;
    }
    const QPointF pos = event->position();
    m_dragStart = m_dragNow = pos;
    if (m_editActive && m_newText)
    {
        if (pageRect().contains(pos))
        {
            m_drag = Drag::NewText;
        }
        return;
    }
    if (const int corner = m_editActive ? elementHandleAt(pos) : -1; corner >= 0)
    {
        m_drag = Drag::ResizeElement;
        m_handle = corner;
        m_dragOriginal = elementViewRect(m_selectedElement);
        return;
    }
    if (m_editActive)
    {
        explainPage();
        const std::shared_ptr<const PageContent> c = content();
        const double tolerance = 3.0 / std::max(0.01, pixelsPerPoint() * m_zoom);
        const bool below = event->modifiers().testFlag(Qt::AltModifier);
        // A press inside the selected object keeps it, so a large object can be dragged by any point (a click
        // without a move selects anew, see mouseReleaseEvent); Alt goes on to the next larger object there.
        m_keptByPress = !below && elementViewRect(m_selectedElement).contains(pos);
        const int hit = m_keptByPress ? m_selectedElement : c && pageRect().contains(pos)
                            ? c->elementAt(userToView().inverted().map(pos), tolerance, m_document->pageEdits(m_page), below ? m_selectedElement : -1)
                            : -1;
        setSelectedElement(hit);
        m_drag = hit >= 0 ? Drag::MoveElement : Drag::None;
        viewport()->update();
        return;
    }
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
    if (m_drag == Drag::NewText)
    {
        m_drag = Drag::None;
        viewport()->update();
        requestNewText(QRectF(m_dragStart, m_dragNow).normalized().intersected(pageRect()));
        return;
    }
    if (m_drag == Drag::ResizeElement)
    {
        const double factor = resizeFactor();
        m_drag = Drag::None;
        if ((m_dragNow - m_dragStart).manhattanLength() >= 3.0)
        {
            const QPointF corners[4] = { m_dragOriginal.topLeft(), m_dragOriginal.topRight(), m_dragOriginal.bottomRight(), m_dragOriginal.bottomLeft() };
            QString error;
            const bool done = m_document->scaleElement(m_page, m_selectedElement, factor,
                                                       userToView().inverted().map(corners[(m_handle / 2 + 2) % 4]), &error);
            reportEdit(done, error);
        }
        viewport()->update();
        return;
    }
    if (m_drag == Drag::MoveElement)
    {
        const QPointF delta = m_dragNow - m_dragStart;
        m_drag = Drag::None;
        if (delta.manhattanLength() >= 3.0)   // less is a click that shook
        {
            moveSelectedElement(delta);
        }
        else if (m_keptByPress)
        {
            if (const std::shared_ptr<const PageContent> c = content())
            {
                const double tolerance = 3.0 / std::max(0.01, pixelsPerPoint() * m_zoom);
                setSelectedElement(c->elementAt(userToView().inverted().map(m_dragStart), tolerance, m_document->pageEdits(m_page)));
            }
        }
        updateCursor(event->position());
        viewport()->update();
        return;
    }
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
            if (m_textEditor)
            {
                closeTextEditor(false);
            }
            else if (m_drag != Drag::None)
            {
                cancelDrag();
            }
            else if (m_selectedMask)
            {
                setSelectedMask(0);
            }
            else if (m_newText)
            {
                m_newText = false;
                viewport()->setCursor(Qt::ArrowCursor);
                Q_EMIT messageRequested(QString());
            }
            else if (m_selectedElement >= 0)
            {
                setSelectedElement(-1);
            }
            else if (m_toolActive || m_editActive)
            {
                setToolActive(false);
                setEditActive(false);
                Q_EMIT toolDeactivated();
            }
            event->accept();
            return;
        case Qt::Key_Delete:
        case Qt::Key_Backspace:
            if (deleteSelectedMask() || deleteSelectedElement())
            {
                event->accept();
                return;
            }
            break;
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_F2:
            if (m_selectedElement >= 0 && editSelectedText(elementViewRect(m_selectedElement).topLeft()))
            {
                event->accept();
                return;
            }
            break;
        case Qt::Key_Left:
        case Qt::Key_Right:
        case Qt::Key_Up:
        case Qt::Key_Down:
            if (m_selectedElement >= 0 && m_drag == Drag::None)
            {
                // One point, with Shift ten.
                const double step = pixelsPerPoint() * m_zoom * (event->modifiers().testFlag(Qt::ShiftModifier) ? 10.0 : 1.0);
                const int key = event->key();
                moveSelectedElement(QPointF(key == Qt::Key_Left ? -step : key == Qt::Key_Right ? step : 0.0,
                                            key == Qt::Key_Up ? -step : key == Qt::Key_Down ? step : 0.0));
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
    if (!closeTextEditor(true))
    {
        m_textEditor->setFocus();
        return;
    }
    if (m_editActive)
    {
        const std::shared_ptr<const PageContent> c = content();
        const double tolerance = 3.0 / std::max(0.01, pixelsPerPoint() * m_zoom);
        const QPointF point = userToView().inverted().map(QPointF(event->pos()));
        const bool onSelected = elementViewRect(m_selectedElement).contains(QPointF(event->pos()));
        if (!onSelected)
        {
            setSelectedElement(c ? c->elementAt(point, tolerance, m_document->pageEdits(m_page)) : -1);
        }
        if (m_selectedElement < 0)
        {
            if (c && pageRect().contains(QPointF(event->pos())))
            {
                QMenu menu(this);
                const QAction* insert = menu.addAction(tr("Insert text here"));
                if (menu.exec(event->globalPos()) == insert)
                {
                    requestNewText(QRectF(QPointF(event->pos()), QSizeF(0, 0)));
                }
            }
            return;
        }
        QMenu menu(this);
        const QAction* change = nullptr;
        if (c && c->elements[size_t(m_selectedElement)].kind == PageElement::Kind::Text)
        {
            change = menu.addAction(tr("Change text"));
            menu.addSeparator();
        }
        const QAction* front = menu.addAction(tr("Bring to front"));
        const QAction* back = menu.addAction(tr("Send to back"));
        menu.addSeparator();
        const QAction* remove = menu.addAction(tr("Delete object"));
        const QAction* chosen = menu.exec(event->globalPos());
        if (chosen && chosen == change)
        {
            editSelectedText(QPointF(event->pos()));
        }
        else if (chosen && chosen == remove)
        {
            deleteSelectedElement();
        }
        else if (chosen && (chosen == front || chosen == back))
        {
            orderSelectedElement(chosen == front);
        }
        return;
    }
    const MaskUid mask = maskAt(event->pos());
    if (!mask)
    {
        return;
    }
    setSelectedMask(mask);
    QMenu menu(this);
    QAction* remove = menu.addAction(tr("Remove redaction"));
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
