// PDF Ninja - page list with numbered thumbnails, multi-selection and drag-and-drop
// SPDX-License-Identifier: MIT
#pragma once

#include "documentmodel.h"

#include <QAbstractListModel>
#include <QListView>
#include <QStyledItemDelegate>

namespace pdfninja
{

class RenderService;

/// Rows = pages of the DocumentModel in their current order.
class PageListModel : public QAbstractListModel
{
    Q_OBJECT

public:
    enum Roles
    {
        UidRole = Qt::UserRole + 1
    };

    explicit PageListModel(DocumentModel* document, QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    Qt::DropActions supportedDropActions() const override;
    Qt::DropActions supportedDragActions() const override;
    QStringList mimeTypes() const override;
    QMimeData* mimeData(const QModelIndexList& indexes) const override;

    DocumentModel* document() const { return m_document; }
    static std::vector<PageUid> uidsFromMime(const QMimeData* data);

    /// Re-reads the page list (after any change of the document model).
    void refresh();

private:
    DocumentModel* m_document;
};

class ThumbnailDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    ThumbnailDelegate(DocumentModel* document, RenderService* renderer, QObject* parent = nullptr);

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;

    /// Width available for the page image (depends on the width of the list).
    void setThumbnailWidth(int width) { m_width = width; }
    int thumbnailWidth() const { return m_width; }

private:
    QSize pageSize(const PageEntry& page) const;

    DocumentModel* m_document;
    RenderService* m_renderer;
    int m_width = 140;
};

class ThumbnailView : public QListView
{
    Q_OBJECT

public:
    ThumbnailView(DocumentModel* document, RenderService* renderer, QWidget* parent = nullptr);

    PageListModel* pageModel() const { return m_model; }
    std::set<PageUid> selectedUids() const;
    /// Row behind the last selected page (insert position for imported pages).
    int insertionRowAfterSelection() const;
    void selectUids(const std::vector<PageUid>& uids, PageUid current);
    PageUid currentUid() const;
    void setCurrentUid(PageUid uid);
    /// Moves the given pages before \p row (as a drop does) and keeps them selected.
    void movePagesTo(const std::vector<PageUid>& uids, int row);

Q_SIGNALS:
    void currentPageChanged(pdfninja::PageUid uid);
    void deleteRequested();
    void contextMenuRequested(const QPoint& globalPos);
    /// PDF files were dropped from the file manager; \p row is the insert position.
    void filesDropped(const QStringList& paths, int row);

protected:
    void resizeEvent(QResizeEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    int dropRow(const QPoint& pos) const;
    void updateThumbnailWidth();
    void documentChanged();
    void rememberSelection();

    PageListModel* m_model;
    ThumbnailDelegate* m_delegate;
    std::vector<PageUid> m_selected;   ///< selection by identity, survives reordering
    PageUid m_current = 0;
    bool m_refreshing = false;
};

} // namespace pdfninja
