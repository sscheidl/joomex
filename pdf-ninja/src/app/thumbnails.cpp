// PDF Ninja - page list with numbered thumbnails, multi-selection and drag-and-drop
// SPDX-License-Identifier: MIT
#include "thumbnails.h"

#include "renderservice.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QDataStream>
#include <QDragMoveEvent>
#include <QFileInfo>
#include <QIODevice>
#include <QKeyEvent>
#include <QMimeData>
#include <QPainter>
#include <QScrollBar>

#include <algorithm>
#include <cmath>

namespace pdfninja
{

static const char* const PAGES_MIME = "application/x-pdf-ninja-pages";

// ---- PageListModel ----

PageListModel::PageListModel(DocumentModel* document, QObject* parent) :
    QAbstractListModel(parent),
    m_document(document)
{
}

int PageListModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : m_document->pageCount();
}

QVariant PageListModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= m_document->pageCount())
    {
        return QVariant();
    }
    const PageEntry& page = m_document->pages()[size_t(index.row())];
    switch (role)
    {
        case Qt::DisplayRole:
            return QString::number(index.row() + 1);
        case Qt::AccessibleTextRole:
        case Qt::ToolTipRole:
        {
            QString text = tr("Page %1").arg(index.row() + 1);
            if (!page.masks.empty())
            {
                text += page.masks.size() == 1 ? tr(", 1 redaction")
                                               : tr(", %1 redactions").arg(page.masks.size());
            }
            if (page.edited)
            {
                text += tr(", edited");
            }
            if (const SourceDocument* source = m_document->source(page.source))
            {
                text += tr(" (from %1, page %2)").arg(source->displayName).arg(page.sourcePage + 1);
            }
            return text;
        }
        case UidRole:
            return QVariant::fromValue<quint64>(page.uid);
        default:
            return QVariant();
    }
}

Qt::ItemFlags PageListModel::flags(const QModelIndex& index) const
{
    Qt::ItemFlags flags = QAbstractListModel::flags(index) | Qt::ItemIsDropEnabled;
    if (index.isValid())
    {
        flags |= Qt::ItemIsDragEnabled;
    }
    return flags;
}

Qt::DropActions PageListModel::supportedDropActions() const
{
    return Qt::MoveAction;
}

Qt::DropActions PageListModel::supportedDragActions() const
{
    return Qt::MoveAction;
}

QStringList PageListModel::mimeTypes() const
{
    return { QString::fromLatin1(PAGES_MIME) };
}

QMimeData* PageListModel::mimeData(const QModelIndexList& indexes) const
{
    QModelIndexList sorted = indexes;
    std::sort(sorted.begin(), sorted.end(), [](const QModelIndex& a, const QModelIndex& b) { return a.row() < b.row(); });
    QByteArray encoded;
    QDataStream stream(&encoded, QIODevice::WriteOnly);
    for (const QModelIndex& index : sorted)
    {
        stream << index.data(UidRole).value<quint64>();
    }
    auto* mime = new QMimeData();
    mime->setData(QString::fromLatin1(PAGES_MIME), encoded);
    return mime;
}

std::vector<PageUid> PageListModel::uidsFromMime(const QMimeData* data)
{
    std::vector<PageUid> uids;
    QByteArray encoded = data->data(QString::fromLatin1(PAGES_MIME));
    QDataStream stream(&encoded, QIODevice::ReadOnly);
    while (!stream.atEnd())
    {
        quint64 uid = 0;
        stream >> uid;
        uids.push_back(uid);
    }
    return uids;
}

void PageListModel::refresh()
{
    beginResetModel();
    endResetModel();
}

// ---- ThumbnailDelegate ----

ThumbnailDelegate::ThumbnailDelegate(DocumentModel* document, RenderService* renderer, QObject* parent) :
    QStyledItemDelegate(parent),
    m_document(document),
    m_renderer(renderer)
{
}

static constexpr int LABEL_HEIGHT = 20;
static constexpr int PADDING = 6;

QSize ThumbnailDelegate::pageSize(const PageEntry& page) const
{
    const PageGeometry* geometry = m_document->geometry(page);
    if (!geometry)
    {
        return QSize(m_width, int(m_width * 1.414));
    }
    const QSizeF display = geometry->displaySizePoints(m_document->effectiveQuarter(page));
    const double scale = m_width / std::max(1.0, display.width());
    // Very long pages are limited to two widths so that one page does not fill the whole list.
    return QSize(m_width, std::clamp(int(std::lround(display.height() * scale)), 8, 2 * m_width));
}

QSize ThumbnailDelegate::sizeHint(const QStyleOptionViewItem&, const QModelIndex& index) const
{
    if (index.row() >= m_document->pageCount())
    {
        return QSize();
    }
    const QSize page = pageSize(m_document->pages()[size_t(index.row())]);
    return QSize(page.width() + 2 * PADDING, page.height() + LABEL_HEIGHT + 2 * PADDING);
}

void ThumbnailDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    if (index.row() >= m_document->pageCount())
    {
        return;
    }
    const PageEntry& page = m_document->pages()[size_t(index.row())];
    const PageGeometry* geometry = m_document->geometry(page);
    const int quarter = m_document->effectiveQuarter(page);
    const QSize size = pageSize(page);
    const QRect cell = option.rect;
    const QRect imageRect(cell.left() + (cell.width() - size.width()) / 2, cell.top() + PADDING, size.width(), size.height());
    const bool selected = option.state.testFlag(QStyle::State_Selected);
    const bool focus = option.state.testFlag(QStyle::State_HasFocus);
    const QPalette& palette = option.palette;

    painter->save();
    painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
    if (selected)
    {
        painter->fillRect(cell.adjusted(1, 1, -1, -1), palette.color(QPalette::Highlight).lighter(170));
    }

    // Page image (rendered for the device pixel ratio of the screen).
    painter->fillRect(imageRect, Qt::white);
    const qreal dpr = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
    const RenderKey key{ page.source, page.sourcePage, quarter, (QSizeF(size) * dpr).toSize(),
                         page.edited ? page.edited->id : 0 };
    QImage image = m_renderer->image(key, false, page.edited);
    if (image.isNull())
    {
        image = m_renderer->anyCachedImage(page.source, page.sourcePage, quarter, key.edit);
    }
    if (!image.isNull())
    {
        painter->drawImage(imageRect, image);
    }

    // Planned masks: white areas with an orange outline (the outline is shown only here, never exported).
    if (geometry && !page.masks.empty())
    {
        const QTransform toThumb = geometry->userToDevice(QRectF(imageRect), quarter);
        painter->setPen(QPen(QColor(230, 120, 0), 1));
        painter->setBrush(Qt::white);
        for (const Mask& mask : page.masks)
        {
            painter->drawRect(toThumb.mapRect(mask.rect));
        }
    }

    painter->setBrush(Qt::NoBrush);
    painter->setPen(QPen(selected ? palette.color(QPalette::Highlight) : palette.color(QPalette::Mid), selected ? 3 : 1));
    painter->drawRect(imageRect.adjusted(0, 0, -1, -1));

    // Page number below the image.
    QFont font = option.font;
    font.setBold(selected);
    painter->setFont(font);
    painter->setPen(palette.color(QPalette::WindowText));
    const QRect label(cell.left(), imageRect.bottom() + 2, cell.width(), LABEL_HEIGHT);
    QString text = QString::number(index.row() + 1);
    if (!page.masks.empty())
    {
        text += QStringLiteral("  ▣");
    }
    painter->drawText(label, Qt::AlignHCenter | Qt::AlignVCenter, text);

    if (focus)
    {
        QPen pen(palette.color(QPalette::Highlight), 1, Qt::DotLine);
        painter->setPen(pen);
        painter->drawRect(cell.adjusted(2, 2, -3, -3));
    }
    painter->restore();
}

// ---- ThumbnailView ----

ThumbnailView::ThumbnailView(DocumentModel* document, RenderService* renderer, QWidget* parent) :
    QListView(parent),
    m_model(new PageListModel(document, this)),
    m_delegate(new ThumbnailDelegate(document, renderer, this))
{
    setModel(m_model);
    setItemDelegate(m_delegate);
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setViewMode(QListView::ListMode);
    setFlow(QListView::TopToBottom);
    setWrapping(false);
    setResizeMode(QListView::Adjust);
    setUniformItemSizes(false);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setSpacing(2);
    setDragEnabled(true);
    setAcceptDrops(true);
    setDropIndicatorShown(true);
    setDragDropMode(QAbstractItemView::DragDrop);
    setDefaultDropAction(Qt::MoveAction);
    setDragDropOverwriteMode(false);
    setAutoScroll(true);
    setAutoScrollMargin(32);
    setAccessibleName(tr("Pages"));
    setMinimumWidth(110);

    connect(renderer, &RenderService::imageReady, viewport(), [this](const RenderKey&, const QImage&) { viewport()->update(); });
    connect(selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex& current)
            {
                if (!m_refreshing)
                {
                    rememberSelection();
                    Q_EMIT currentPageChanged(current.isValid() ? current.data(PageListModel::UidRole).value<quint64>() : 0);
                }
            });
    connect(selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] { if (!m_refreshing) rememberSelection(); });
    connect(document, &DocumentModel::changed, this, &ThumbnailView::documentChanged);
}

void ThumbnailView::rememberSelection()
{
    m_selected.clear();
    QModelIndexList indexes = selectionModel()->selectedIndexes();
    std::sort(indexes.begin(), indexes.end(), [](const QModelIndex& a, const QModelIndex& b) { return a.row() < b.row(); });
    for (const QModelIndex& index : indexes)
    {
        m_selected.push_back(index.data(PageListModel::UidRole).value<quint64>());
    }
    m_current = currentUid();
}

void ThumbnailView::documentChanged()
{
    const std::vector<PageUid> selected = m_selected;
    const PageUid current = m_current;
    m_refreshing = true;
    m_model->refresh();
    m_refreshing = false;
    selectUids(selected, current);
}

std::set<PageUid> ThumbnailView::selectedUids() const
{
    std::set<PageUid> uids;
    for (const QModelIndex& index : selectionModel()->selectedIndexes())
    {
        uids.insert(index.data(PageListModel::UidRole).value<quint64>());
    }
    return uids;
}

int ThumbnailView::insertionRowAfterSelection() const
{
    int row = -1;
    for (const QModelIndex& index : selectionModel()->selectedIndexes())
    {
        row = std::max(row, index.row());
    }
    return row >= 0 ? row + 1 : m_model->rowCount();
}

PageUid ThumbnailView::currentUid() const
{
    const QModelIndex index = currentIndex();
    return index.isValid() ? index.data(PageListModel::UidRole).value<quint64>() : 0;
}

void ThumbnailView::selectUids(const std::vector<PageUid>& uids, PageUid current)
{
    QItemSelection selection;
    QModelIndex currentIndex;
    DocumentModel* document = m_model->document();
    for (PageUid uid : uids)
    {
        const int row = document->indexOf(uid);
        if (row >= 0)
        {
            const QModelIndex index = m_model->index(row);
            selection.select(index, index);
        }
    }
    const int currentRow = document->indexOf(current);
    if (currentRow >= 0)
    {
        currentIndex = m_model->index(currentRow);
    }
    else if (!selection.isEmpty())
    {
        currentIndex = selection.indexes().first();
    }
    else if (m_model->rowCount() > 0)
    {
        currentIndex = m_model->index(0);
        selection.select(currentIndex, currentIndex);
    }
    m_refreshing = true;
    selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect);
    if (currentIndex.isValid())
    {
        selectionModel()->setCurrentIndex(currentIndex, QItemSelectionModel::NoUpdate);
        scrollTo(currentIndex);
    }
    m_refreshing = false;
    rememberSelection();
    Q_EMIT currentPageChanged(currentUid());
}

void ThumbnailView::setCurrentUid(PageUid uid)
{
    selectUids({ uid }, uid);
}

void ThumbnailView::movePagesTo(const std::vector<PageUid>& uids, int row)
{
    const PageUid current = currentUid();
    m_model->document()->movePages(std::set<PageUid>(uids.begin(), uids.end()), row);
    selectUids(uids, std::find(uids.begin(), uids.end(), current) != uids.end() ? current : (uids.empty() ? 0 : uids.front()));
}

void ThumbnailView::updateThumbnailWidth()
{
    const int width = std::max(60, viewport()->width() - 2 * PADDING - 2 * spacing());
    if (width != m_delegate->thumbnailWidth())
    {
        m_delegate->setThumbnailWidth(width);
        doItemsLayout();
    }
}

void ThumbnailView::resizeEvent(QResizeEvent* event)
{
    QListView::resizeEvent(event);
    updateThumbnailWidth();
}

void ThumbnailView::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Delete)
    {
        Q_EMIT deleteRequested();
        event->accept();
        return;
    }
    QListView::keyPressEvent(event);
}

int ThumbnailView::dropRow(const QPoint& pos) const
{
    const QModelIndex index = indexAt(pos);
    if (!index.isValid())
    {
        return m_model->rowCount();
    }
    const QRect rect = visualRect(index);
    return pos.y() > rect.center().y() ? index.row() + 1 : index.row();
}

static QStringList pdfPaths(const QMimeData* data)
{
    QStringList paths;
    if (data->hasUrls())
    {
        for (const QUrl& url : data->urls())
        {
            const QString path = url.toLocalFile();
            if (!path.isEmpty() && QFileInfo(path).suffix().compare(QLatin1String("pdf"), Qt::CaseInsensitive) == 0)
            {
                paths << path;
            }
        }
    }
    return paths;
}

void ThumbnailView::dragEnterEvent(QDragEnterEvent* event)
{
    if (event->source() == this && event->mimeData()->hasFormat(QString::fromLatin1(PAGES_MIME)))
    {
        QListView::dragEnterEvent(event);
        event->setDropAction(Qt::MoveAction);
        event->accept();
    }
    else if (!pdfPaths(event->mimeData()).isEmpty())
    {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    }
    else
    {
        event->ignore();
    }
}

void ThumbnailView::dragMoveEvent(QDragMoveEvent* event)
{
    if (event->source() == this)
    {
        QListView::dragMoveEvent(event); // drop indicator and auto scroll
        event->setDropAction(Qt::MoveAction);
        event->accept();
    }
    else if (!pdfPaths(event->mimeData()).isEmpty())
    {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    }
    else
    {
        event->ignore();
    }
}

void ThumbnailView::dropEvent(QDropEvent* event)
{
    const QPoint pos = event->position().toPoint();
    if (event->source() == this)
    {
        // The model reorders the pages; the view must not remove anything itself (the model has no removeRows).
        movePagesTo(PageListModel::uidsFromMime(event->mimeData()), dropRow(pos));
        event->setDropAction(Qt::MoveAction);
        event->accept();
        stopAutoScroll();
        setState(NoState);
        viewport()->update();
        return;
    }
    const QStringList paths = pdfPaths(event->mimeData());
    if (!paths.isEmpty())
    {
        event->setDropAction(Qt::CopyAction);
        event->accept();
        Q_EMIT filesDropped(paths, dropRow(pos));
        return;
    }
    event->ignore();
}

void ThumbnailView::contextMenuEvent(QContextMenuEvent* event)
{
    const QModelIndex index = indexAt(event->pos());
    if (index.isValid() && !selectionModel()->isSelected(index))
    {
        selectionModel()->select(index, QItemSelectionModel::ClearAndSelect);
        selectionModel()->setCurrentIndex(index, QItemSelectionModel::NoUpdate);
    }
    Q_EMIT contextMenuRequested(event->globalPos());
}

} // namespace pdfninja
