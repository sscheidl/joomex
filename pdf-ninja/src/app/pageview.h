// PDF Ninja - central page view with zoom and the rectangle tool for anonymization
// SPDX-License-Identifier: MIT
#pragma once

#include "documentmodel.h"
#include "renderservice.h"

#include <QAbstractScrollArea>
#include <QImage>

class QLineEdit;

namespace pdfninja
{

/// Shows one page. Masks are drawn as white areas with a dashed frame (the frame exists only on screen).
/// With the anonymization tool active, dragging with the left mouse button creates a mask; existing masks can be
/// selected, moved, resized with the handles and deleted. All changes go through the DocumentModel (undo/redo).
class PageView : public QAbstractScrollArea
{
    Q_OBJECT

public:
    enum class ZoomMode
    {
        Custom,
        FitWidth,
        FitPage
    };

    PageView(DocumentModel* document, RenderService* renderer, QWidget* parent = nullptr);

    void setPage(PageUid uid);
    PageUid page() const { return m_page; }

    bool toolActive() const { return m_toolActive; }
    void setToolActive(bool active);

    /// The tool for the objects of the page: select, move, order, delete. Excludes the redaction tool.
    bool editActive() const { return m_editActive; }
    void setEditActive(bool active);
    int selectedElement() const { return m_selectedElement; }   ///< index in PageContent::elements; -1: none
    bool deleteSelectedElement();
    bool orderSelectedElement(bool toFront);
    /// Opens the line of the selected text at \p viewPos for editing. Return or a click elsewhere applies, Esc cancels.
    bool editSelectedText(const QPointF& viewPos);
    /// The next rectangle drawn (or a click) is the place of a new text; newTextRequested follows. Needs the object tool.
    void startNewText();
    void selectLastElement();      ///< the new text
    /// Applies what is typed in the line editor, as Return does; needed before saving, closing and every change of the
    /// document. False: the change is not possible; the editor stays open with the text, \p error says why.
    bool finishTextEditing(QString* error);
    void discardTextEditing() { closeTextEditor(false); }   ///< as Esc does
    QLineEdit* textEditor() const { return m_textEditor; }   ///< null: no line is open

    double zoom() const { return m_zoom; }   ///< 1.0 = 100 % (physical size on the screen)
    void setZoom(double zoom);
    void setZoomMode(ZoomMode mode);
    ZoomMode zoomMode() const { return m_zoomMode; }
    void zoomIn();
    void zoomOut();

    MaskUid selectedMask() const { return m_selectedMask; }
    bool deleteSelectedMask();

Q_SIGNALS:
    void zoomChanged(double zoom);
    void toolDeactivated();
    void nextPageRequested();
    void previousPageRequested();
    void selectedMaskChanged(pdfninja::MaskUid mask);
    void selectedElementChanged(int element);
    void newTextRequested(const pdfninja::AddedText& text);   ///< place, width and size; the text itself is empty
    void messageRequested(const QString& text);   ///< for the status bar

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void scrollContentsBy(int dx, int dy) override;
    void focusOutEvent(QFocusEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    bool focusNextPrevChild(bool next) override;

private:
    enum class Drag
    {
        None,
        Create,
        Move,
        Resize,
        MoveElement,
        ResizeElement,
        NewText
    };

    const PageEntry* entry() const;
    const PageGeometry* geometry() const;
    int quarter() const;
    double pixelsPerPoint() const;           ///< logical pixels per point at 100 %
    QSizeF pageSizeOnScreen() const;          ///< logical pixels at the current zoom
    QRectF pageRect() const;                  ///< page rectangle in viewport coordinates
    QTransform userToView() const;
    void updateScrollBars();
    void applyZoomMode();
    void setSelectedMask(MaskUid mask);
    int handleAt(const QPointF& pos, const QRectF& rect) const;
    MaskUid maskAt(const QPointF& pos) const;
    QRectF selectedMaskViewRect() const;
    QRectF dragViewRect() const;
    void updateCursor(const QPointF& pos);
    void cancelDrag();
    std::shared_ptr<const PageContent> content() const;   ///< null unless the page can be edited
    QRectF elementViewRect(int element) const;
    void setSelectedElement(int element);
    bool moveSelectedElement(const QPointF& viewDelta);
    /// Says what the user has to know about an edit; false: nothing.
    bool reportEdit(bool done, const QString& error, const QString& notice = QString());
    /// False: what is typed cannot be applied; then the editor stays open.
    bool closeTextEditor(bool apply, QString* error = nullptr);
    void placeTextEditor();
    int elementHandleAt(const QPointF& pos) const;        ///< a corner of the selected object; -1: none
    double resizeFactor() const;                          ///< while a corner is dragged
    void requestNewText(const QRectF& viewRect);
    void explainPage();                                   ///< says so when the page cannot be edited

    DocumentModel* m_document;
    RenderService* m_renderer;
    PageUid m_page = 0;
    bool m_toolActive = false;
    bool m_editActive = false;
    int m_selectedElement = -1;
    int m_hoveredElement = -1;
    bool m_keptByPress = false;
    PageUid m_textLayerNotice = 0;  ///< the page for which the loss of the invisible text was announced
    bool m_newText = false;        ///< startNewText() waits for the rectangle
    QLineEdit* m_textEditor = nullptr;
    bool m_applyingText = false;   ///< the document changes because of the editor
    std::shared_ptr<const EditedPage> m_textPage;   ///< the version of the page the editor was opened on
    int m_textSegment = -1;        ///< the line that is open
    QRectF m_textBounds;           ///< where it is, default user space
    double m_textSize = 0.0;
    double m_zoom = 1.0;
    ZoomMode m_zoomMode = ZoomMode::FitWidth;
    MaskUid m_selectedMask = 0;
    QImage m_image;                ///< sharp image for m_imageKey
    RenderKey m_imageKey;

    Drag m_drag = Drag::None;
    QPointF m_dragStart;
    QPointF m_dragNow;
    QRectF m_dragOriginal;         ///< view rectangle of the mask when a move/resize started
    int m_handle = -1;             ///< 0..7 clockwise from top-left
};

} // namespace pdfninja
