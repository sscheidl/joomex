// PDF Ninja - interface tests (QtTest, offscreen). Mouse and keyboard events are sent to the real widgets.
// These are not interactive tests on Windows; see docs/TEST_REPORT.md.
// SPDX-License-Identifier: MIT
#include "language.h"
#include "mainwindow.h"
#include "newtextdialog.h"
#include "pageview.h"
#include "pdfengine.h"
#include "safefile.h"
#include "textedit.h"
#include "thumbnails.h"

#include <QAbstractButton>
#include <QAbstractItemModel>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QToolBar>
#include <QToolButton>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QtTest>

#include <memory>

using namespace pdfninja;

class GuiTest : public QObject
{
    Q_OBJECT

private:
    QString fixture(const char* name) const
    {
        return QDir(qEnvironmentVariable("PDF_NINJA_FIXTURES")).filePath(QString::fromLatin1(name));
    }

    static ThumbnailView* thumbnails(MainWindow& w) { return w.findChild<ThumbnailView*>(); }

    /// Opens a fixture in a new window and waits until the page view has its first sharp image.
    std::unique_ptr<MainWindow> open(const char* name)
    {
        auto w = std::make_unique<MainWindow>();
        w->resize(1100, 800);
        w->show();
        if (!QTest::qWaitForWindowExposed(w.get()))
        {
            return nullptr;
        }
        if (!w->openFile(fixture(name)))
        {
            return nullptr;
        }
        QTest::qWait(50);
        return w;
    }

    static void drag(QWidget* widget, QPoint from, QPoint to)
    {
        QTest::mousePress(widget, Qt::LeftButton, Qt::NoModifier, from);
        const int steps = 6;
        for (int i = 1; i <= steps; ++i)
        {
            const QPoint p = from + (to - from) * i / steps;
            QMouseEvent move(QEvent::MouseMove, p, widget->mapToGlobal(p), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(widget, &move);
        }
        QTest::mouseRelease(widget, Qt::LeftButton, Qt::NoModifier, to);
    }

    /// Answers the next modal dialog with \p key, as a user would (Return: the default button; Escape: cancel).
    static void pressInNextDialog(Qt::Key key)
    {
        auto* timer = new QTimer;
        timer->setInterval(20);
        auto tries = std::make_shared<int>(0);
        QObject::connect(timer, &QTimer::timeout, [timer, key, tries]
        {
            QWidget* dialog = QApplication::activeModalWidget();
            if (dialog || ++*tries > 250)
            {
                timer->stop();
                timer->deleteLater();
            }
            if (dialog)
            {
                QTest::keyClick(dialog, key);
            }
        });
        timer->start();
    }

    /// Presses \p key in the next message box and returns its text through \p seen. Other modal windows (the progress
    /// window of a save) are left alone.
    static void pressInNextMessageBox(Qt::Key key, std::shared_ptr<QString> seen = nullptr)
    {
        auto* timer = new QTimer;
        timer->setInterval(20);
        auto tries = std::make_shared<int>(0);
        QObject::connect(timer, &QTimer::timeout, [timer, key, tries, seen]
        {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (box || ++*tries > 1500)
            {
                timer->stop();
                timer->deleteLater();
            }
            if (box)
            {
                if (seen)
                {
                    *seen = box->text();
                }
                QTest::keyClick(box, key);
            }
        });
        timer->start();
    }

    static QByteArray contents(const QString& path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

private slots:
    void initTestCase()
    {
        QVERIFY2(QFileInfo::exists(fixture("scan.pdf")), "PDF_NINJA_FIXTURES must point to the generated fixtures");
        initializeEngineResources();
    }

    void opensAndShowsNumberedThumbnails()
    {
        auto w = open("scan.pdf");
        QVERIFY(w);
        ThumbnailView* list = thumbnails(*w);
        QCOMPARE(list->model()->rowCount(), 3);
        QCOMPARE(list->model()->index(2, 0).data().toString(), QStringLiteral("3"));
        QCOMPARE(w->pageView()->page(), w->document()->pages().front().uid);
        QVERIFY(w->windowTitle().contains(QStringLiteral("scan.pdf")));
        // Thumbnails are rendered in the background: the cell of page 1 gets dark pixels within a few seconds.
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                const QImage shot = list->viewport()->grab().toImage();
                int dark = 0;
                for (int y = 0; y < std::min(shot.height(), 200); y += 2)
                    for (int x = 0; x < shot.width(); x += 2)
                        dark += qGray(shot.pixel(x, y)) < 100;
                return dark > 30;
            }(),
            8000);
    }

    void reorderKeepsSelectionAndMasks()
    {
        auto w = open("scan.pdf");
        QVERIFY(w);
        DocumentModel* doc = w->document();
        ThumbnailView* list = thumbnails(*w);
        const PageUid p1 = doc->pages()[0].uid, p2 = doc->pages()[1].uid, p3 = doc->pages()[2].uid;
        QVERIFY(doc->addMask(p3, QRectF(100, 100, 50, 50)));
        // Move pages 1 and 3 behind page 2 (as dropping them below page 2 does).
        list->selectUids({ p1, p3 }, p3);
        list->movePagesTo({ p1, p3 }, 2);
        QCOMPARE(doc->pages()[0].uid, p2);
        QCOMPARE(doc->pages()[1].uid, p1);
        QCOMPARE(doc->pages()[2].uid, p3);
        QCOMPARE(list->selectedUids(), (std::set<PageUid>{ p1, p3 }));
        QCOMPARE(list->currentUid(), p3);
        QCOMPARE(int(doc->page(p3)->masks.size()), 1);
        QCOMPARE(list->model()->index(2, 0).data().toString(), QStringLiteral("3")); // numbers follow the order
        // Undo restores the order, the selection stays on the same pages.
        QVERIFY(doc->undo());
        QCOMPARE(doc->pages()[0].uid, p1);
        QCOMPARE(list->selectedUids(), (std::set<PageUid>{ p1, p3 }));
        QVERIFY(w->isWindowModified());   // the mask is still there
        QVERIFY(doc->undo());
        QVERIFY(!w->isWindowModified()); // back to the opened state
    }

    void dropOfPdfFilesInsertsPages()
    {
        auto w = open("scan.pdf");
        QVERIFY(w);
        ThumbnailView* list = thumbnails(*w);
        QMimeData mime;
        mime.setUrls({ QUrl::fromLocalFile(fixture("scan-ocr.pdf")) });
        const QRect first = list->visualRect(list->model()->index(0, 0));
        const QPoint below(first.center().x(), first.bottom() - 2); // lower half of page 1 -> insert after it
        QDragEnterEvent enter(below, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(list->viewport(), &enter);
        QDropEvent drop(QPointF(below), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(list->viewport(), &drop);
        QCOMPARE(w->document()->pageCount(), 5);
        const SourceDocument* inserted = w->document()->source(w->document()->pages()[1].source);
        QVERIFY(inserted && inserted->displayName == QStringLiteral("scan-ocr.pdf"));
        QCOMPARE(list->selectedUids().size(), size_t(2));
        QVERIFY(w->isWindowModified());
    }

    void rectangleToolCreatesEditsAndDeletesMasks()
    {
        auto w = open("geometry.pdf");
        QVERIFY(w);
        DocumentModel* doc = w->document();
        PageView* view = w->pageView();
        QWidget* vp = view->viewport();
        const PageUid page = view->page();

        // Without the tool, dragging creates nothing.
        drag(vp, QPoint(200, 200), QPoint(300, 260));
        QCOMPARE(doc->maskCount(), 0);

        view->setToolActive(true);
        drag(vp, QPoint(200, 200), QPoint(300, 260));
        QCOMPARE(doc->maskCount(), 1);
        const Mask created = doc->page(page)->masks.front();
        QCOMPARE(view->selectedMask(), created.id);
        // The rectangle is stored in user space: its size is the dragged size divided by the screen scale.
        const double scale = view->zoom() * view->logicalDpiX() / 72.0;
        QVERIFY(std::abs(created.rect.width() - 100.0 / scale) < 1.0 / scale + 1e-6);
        QVERIFY(std::abs(created.rect.height() - 60.0 / scale) < 1.0 / scale + 1e-6);

        // A tiny drag (an accidental click) is ignored.
        drag(vp, QPoint(500, 500), QPoint(502, 501));
        QCOMPARE(doc->maskCount(), 1);

        // Move the selected mask by dragging its inside.
        drag(vp, QPoint(250, 230), QPoint(290, 250));
        const QRectF moved = doc->page(page)->masks.front().rect;
        QVERIFY(std::abs((moved.left() - created.rect.left()) * scale - 40.0) < 1.5);
        QVERIFY(std::abs((moved.top() - created.rect.top()) * scale + 20.0) < 1.5); // view y down = user y up
        QCOMPARE(moved.size(), created.rect.size());

        // Resize with the bottom-right handle.
        drag(vp, QPoint(340, 280), QPoint(380, 300));
        const QRectF resized = doc->page(page)->masks.front().rect;
        QVERIFY(std::abs((resized.width() - moved.width()) * scale - 40.0) < 1.5);

        // Undo/redo step through the changes.
        QVERIFY(doc->undo());
        QCOMPARE(doc->page(page)->masks.front().rect, moved);
        QVERIFY(doc->redo());

        // Delete removes the selected mask, Esc ends the tool.
        view->setFocus();
        QTest::keyClick(view, Qt::Key_Delete);
        QCOMPARE(doc->maskCount(), 0);
        QSignalSpy deactivated(view, &PageView::toolDeactivated);
        QTest::keyClick(view, Qt::Key_Escape);
        QCOMPARE(deactivated.count(), 1);
        QVERIFY(!view->toolActive());
    }

    /// Editing objects (docs/EDITING_DESIGN.md): select with the mouse and the keyboard, move, order, delete, undo; the
    /// saved file holds the edit; a page that cannot be edited says why.
    void objectToolMovesOrdersAndDeletes()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("objects.pdf");
        QVERIFY(QFile::copy(fixture("edit-objects.pdf"), path));
        MainWindow w;
        w.resize(1100, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(path));
        DocumentModel* doc = w.document();
        PageView* view = w.pageView();
        view->setZoomMode(PageView::ZoomMode::FitPage);
        const PageUid page = view->page();
        const auto content = doc->pageContent(page);
        QVERIFY(content && content->isEditable());
        const auto at = [view](const QPointF& user)
        {
            const double scale = view->zoom() * view->logicalDpiX() / 72.0;
            const double left = std::round((view->viewport()->width() - 595.28 * scale) / 2.0);
            return QPoint(qRound(left + user.x() * scale), qRound(16.0 + (841.89 - user.y()) * scale));
        };

        view->setToolActive(true);
        view->setToolActive(false);
        view->setEditActive(true);
        view->setFocus();
        // Drag the picture (object 3) 90 points to the right and 150 down.
        const QPointF start(160, 600);
        drag(view->viewport(), at(start), at(start + QPointF(90, -150)));
        QCOMPARE(view->selectedElement(), 3);
        QCOMPARE(doc->pageEdits(page).size(), size_t(1));
        const QPointF offset = doc->pageEdits(page).at(3).offset;
        QVERIFY2(std::abs(offset.x() - 90) < 2.0 && std::abs(offset.y() + 150) < 2.0, qPrintable(QStringLiteral("%1 %2").arg(offset.x()).arg(offset.y())));
        QCOMPARE(doc->editedPageCount(), 1);
        QVERIFY(doc->isModified());
        // Arrow keys: one point, with Shift ten; every step can be undone.
        QTest::keyClick(view, Qt::Key_Right, Qt::ShiftModifier);
        QVERIFY(std::abs(doc->pageEdits(page).at(3).offset.x() - offset.x() - 10) < 0.01);
        QVERIFY(doc->undo());
        QCOMPARE(doc->pageEdits(page).at(3).offset, offset);
        QVERIFY(view->orderSelectedElement(true));
        QCOMPARE(doc->pageEdits(page).at(3).layer, 1);
        QVERIFY(!view->orderSelectedElement(true));   // it is in front already
        // Tab goes to the next object; Delete deletes it; undo brings it back.
        QTest::keyClick(view, Qt::Key_Tab);
        QCOMPARE(view->selectedElement(), 4);
        QTest::keyClick(view, Qt::Key_Delete);
        QVERIFY(doc->pageEdits(page).at(4).deleted);
        QCOMPARE(view->selectedElement(), -1);
        QVERIFY(doc->undo());
        QVERIFY(!doc->pageEdits(page).count(4));
        // The pattern-filled object stays where it is, and the window says so.
        QSignalSpy messages(view, &PageView::messageRequested);
        drag(view->viewport(), at({ 340, 410 }), at({ 360, 400 }));
        QCOMPARE(view->selectedElement(), 7);
        QCOMPARE(messages.count(), 1);
        QVERIFY(!doc->pageEdits(page).count(7));
        // The first edit of a page with an invisible text layer says that the layer goes; a new text keeps it.
        const PageUid scan = doc->pages()[1].uid;
        AddedText note;
        note.text = QStringLiteral("note");
        note.matrix = QTransform::fromTranslate(72, 200);
        QVERIFY(doc->addText(scan, note));
        QVERIFY(!losesInvisibleText(*doc->pageContent(scan), doc->pageEdits(scan)));
        Q_EMIT view->nextPageRequested();
        QCOMPARE(view->page(), scan);
        view->setFocus();
        messages.clear();
        QTest::keyClick(view, Qt::Key_Tab);
        QCOMPARE(view->selectedElement(), 0);
        QTest::keyClick(view, Qt::Key_Right);
        QTest::keyClick(view, Qt::Key_Right);
        QVERIFY(losesInvisibleText(*doc->pageContent(scan), doc->pageEdits(scan)));
        QCOMPARE(messages.count(), 1);
        Q_EMIT view->previousPageRequested();
        QCOMPARE(view->page(), page);
        // Undo to the start leaves an unmodified document.
        while (doc->canUndo())
        {
            QVERIFY(doc->undo());
        }
        QCOMPARE(doc->editedPageCount(), 0);
        QVERIFY(!doc->isModified());

        // Delete a text and save over the file.
        QVERIFY(doc->deleteElement(page, 1));
        QVERIFY(w.saveDocument(false, false));
        const LoadResult written = loadPdfFile(path, [](QString*) { return false; });
        QCOMPARE(written.status, LoadResult::Status::Ok);
        PageDrawContext context(written.source.document);
        QVERIFY(!context.extractText(0).contains(QStringLiteral("EDIT_BULLET")));
        QVERIFY(context.extractText(0).contains(QStringLiteral("EDIT_INHERITS")));

        // A page that cannot be read completely: a message instead of objects.
        QVERIFY(w.openFile(fixture("edit-layers.pdf")));
        view->setPage(doc->pages()[1].uid);
        messages.clear();
        view->setEditActive(false);
        view->setEditActive(true);
        QCOMPARE(messages.count(), 1);
        view->setFocus();
        QSignalSpy deactivated(view, &PageView::toolDeactivated);
        QTest::keyClick(view, Qt::Key_Escape);
        QCOMPARE(deactivated.count(), 1);
        QVERIFY(!view->editActive());
    }

    /// Changing text (docs/EDITING_DESIGN.md, section 4b): double-click opens the line, Return applies, Esc does not.
    void objectToolChangesText()
    {
        MainWindow w;
        w.resize(1100, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(fixture("edit-text.pdf")));
        DocumentModel* doc = w.document();
        PageView* view = w.pageView();
        view->setZoomMode(PageView::ZoomMode::FitPage);
        const PageUid page = view->page();
        const auto at = [view](const QPointF& user)
        {
            const double scale = view->zoom() * view->logicalDpiX() / 72.0;
            const double left = std::round((view->viewport()->width() - 595.28 * scale) / 2.0);
            return QPoint(qRound(left + user.x() * scale), qRound(16.0 + (841.89 - user.y()) * scale));
        };
        const auto lineText = [&](const QPointF& user)
        {
            const auto content = doc->pageContent(page);
            const int element = content->elementAt(user, 1.0, doc->pageEdits(page));
            return element < 0 ? QString() : doc->textLine(page, element, user).text;
        };
        const QPointF bold(112, 764);
        QTest::mouseDClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, at(bold));
        QVERIFY(!view->textEditor());   // only with the object tool
        view->setEditActive(true);
        QSignalSpy messages(view, &PageView::messageRequested);
        QTest::mouseDClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, at(bold));
        QVERIFY(view->textEditor());
        QCOMPARE(view->textEditor()->text(), QStringLiteral("Name: fett und weiter"));   // three text objects, one line
        // Return without a change is no step; Esc drops what was typed.
        QTest::keyClick(view->textEditor(), Qt::Key_Return);
        QVERIFY(!view->textEditor() && !doc->canUndo());
        QTest::mouseDClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, at(bold));
        QVERIFY(view->textEditor());
        QTest::keyClicks(view->textEditor(), "abc");
        QTest::keyClick(view->textEditor(), Qt::Key_Escape);
        QVERIFY(!view->textEditor() && !doc->canUndo() && view->editActive());
        // A new text, one undo step; the line can be opened again with the keyboard.
        QTest::mouseDClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, at(bold));
        view->textEditor()->selectAll();
        QTest::keyClicks(view->textEditor(), "Name: breit und weiter");
        QTest::keyClick(view->textEditor(), Qt::Key_Return);
        QVERIFY(!view->textEditor());
        QCOMPARE(lineText(bold), QStringLiteral("Name: breit und weiter"));
        QCOMPARE(doc->editedPageCount(), 1);
        view->setFocus();
        QTest::keyClick(view, Qt::Key_F2);
        QVERIFY(view->textEditor());
        QCOMPARE(view->textEditor()->text(), QStringLiteral("Name: breit und weiter"));
        QVERIFY(doc->undo());
        QVERIFY(!view->textEditor());   // the line it showed is gone
        QCOMPARE(lineText(bold), QStringLiteral("Name: fett und weiter"));
        QVERIFY(!doc->isModified());
        // A character no font has: the text stays, and the window says why.
        QTest::mouseDClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, at(bold));
        view->textEditor()->insert(QString(QChar(0x0378)));
        QVERIFY(view->textEditor()->isModified());
        messages.clear();
        view->setEditActive(false);     // leaving the tool applies, like a click elsewhere
        QVERIFY(!doc->canUndo());
        QVERIFY(std::any_of(messages.begin(), messages.end(), [](const auto& m) { return m.front().toString().contains(QChar(0x0378)); }));
    }

    /// Review of pull requests #89 and #90: what is typed in the line editor is not lost when the window is closed or the
    /// document is saved, and the note about a lost text layer stays in the status bar.
    void openTextEditorCountsAsChange()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("text.pdf");
        QVERIFY(QFile::copy(fixture("edit-text.pdf"), path));
        MainWindow w;
        w.resize(1100, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(path));
        DocumentModel* doc = w.document();
        PageView* view = w.pageView();
        view->setEditActive(true);
        view->setFocus();
        const auto type = [view](const QString& text)
        {
            QTest::keyClick(view, Qt::Key_Tab);
            QTest::keyClick(view, Qt::Key_F2);
            if (view->textEditor())
            {
                view->textEditor()->selectAll();
                view->textEditor()->insert(text);
            }
            return view->textEditor() != nullptr;
        };
        // Answers the next message box with \p button and keeps its text.
        QString asked;
        const auto answer = [&asked](QMessageBox::StandardButton button)
        {
            asked.clear();
            QTimer::singleShot(200, qApp, [&asked, button]
            {
                if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
                {
                    asked = box->text();
                    box->button(button)->click();
                }
            });
        };
        QVERIFY(type(QStringLiteral("Name: neu")));
        QVERIFY(!doc->isModified());
        answer(QMessageBox::Cancel);
        QVERIFY(!w.close());
        QVERIFY(!asked.isEmpty() && w.isVisible() && doc->isModified());
        QVERIFY(doc->undo());
        // A change that is not possible: the window stays and says why.
        view->setFocus();
        QVERIFY(type(QString(QChar(0x0378))));
        answer(QMessageBox::Ok);
        QVERIFY(!w.close());
        QVERIFY2(asked.contains(QChar(0x0378)), qPrintable(asked));
        QVERIFY(!doc->isModified());
        // Review of 2027-01-02, B2: the typed text is still there, for every way to leave it, until Esc.
        const PageUid first = view->page();
        const auto typed = [view] { return view->textEditor() && view->textEditor()->text() == QString(QChar(0x0378)); };
        QVERIFY(typed());
        answer(QMessageBox::Ok);
        QVERIFY(!w.saveDocument(false, false));
        QVERIFY(!asked.isEmpty() && typed());
        Q_EMIT view->nextPageRequested();
        QTest::qWait(50);
        QCOMPARE(view->page(), first);
        QVERIFY(typed());
        view->setEditActive(false);
        QVERIFY(view->editActive() && typed());
        QVERIFY(doc->rotatePages({ first }, 1));   // the line is the same on the turned page
        QVERIFY(typed());
        QVERIFY(doc->undo() && typed());
        QTest::keyClick(view->textEditor(), Qt::Key_Escape);
        QVERIFY(!view->textEditor() && !doc->isModified());
        // A command of the window applies what is typed first.
        view->setFocus();
        QVERIFY(type(QStringLiteral("Name: gedreht")));
        for (QAction* action : w.findChildren<QAction*>())
        {
            if (action->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_R))
            {
                action->trigger();
            }
        }
        QCOMPARE(doc->editedPageCount(), 1);
        QCOMPARE(doc->page(first)->userQuarter, 1);
        QVERIFY(doc->undo() && doc->undo() && !doc->isModified());
        // Saving takes the typed line along.
        view->setFocus();
        QVERIFY(type(QStringLiteral("Name: gespeichert")));
        QVERIFY(w.saveDocument(false, false));
        const LoadResult written = loadPdfFile(path, [](QString*) { return false; });
        QCOMPARE(written.status, LoadResult::Status::Ok);
        PageDrawContext context(written.source.document);
        QVERIFY(context.extractText(0).contains(QStringLiteral("gespeichert")));
        // Page 2 has an invisible text layer: the last message is the note about it, not an empty one.
        Q_EMIT view->nextPageRequested();
        view->setEditActive(true);
        view->setFocus();
        QSignalSpy messages(view, &PageView::messageRequested);
        const auto content = doc->pageContent(view->page());
        QVERIFY(content && content->isEditable() && !content->invisibleText.empty());
        const TextLine line = doc->textLine(view->page(), 0, QPointF(80, 724));
        QCOMPARE(line.text, QStringLiteral("Below"));
        const double scale = view->zoom() * view->logicalDpiX() / 72.0;
        const double left = std::max(16.0, std::round((view->viewport()->width() - 595.28 * scale) / 2.0));
        QTest::mouseDClick(view->viewport(), Qt::LeftButton, Qt::NoModifier,
                           QPoint(qRound(left + 80 * scale), qRound(16.0 + (841.89 - 724) * scale) - view->verticalScrollBar()->value()));
        QVERIFY(view->textEditor());
        view->textEditor()->insert(QStringLiteral("x"));
        QTest::keyClick(view->textEditor(), Qt::Key_Return);
        QVERIFY(doc->isModified());
        QVERIFY(!messages.isEmpty() && !messages.last().front().toString().isEmpty());
    }

    /// Review of 2027-01-02, B9 and B10: sizes of new texts are points on a page with another unit, too, and the widths
    /// written for the standard fonts are those of the standard fonts.
    void newTextsAreMeasuredInPoints()
    {
        MainWindow w;
        w.resize(1100, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(fixture("edit-review.pdf")));
        DocumentModel* doc = w.document();
        PageView* view = w.pageView();
        const PageUid page = doc->pages().back().uid;
        for (int i = 1; i < doc->pageCount(); ++i)
        {
            Q_EMIT view->nextPageRequested();
        }
        QCOMPARE(view->page(), page);
        QSignalSpy requested(view, &PageView::newTextRequested);
        w.insertText();
        pressInNextDialog(Qt::Key_Escape);
        const double scale = view->zoom() * view->logicalDpiX() / 72.0;
        const QPoint start(view->viewport()->width() / 2, 200);
        drag(view->viewport(), start, start + QPoint(qRound(100 * scale), 60));
        QCOMPARE(requested.count(), 1);
        AddedText text = requested.front().front().value<AddedText>();
        QCOMPARE(text.size, 24.0);               // as the text on the page: 12 units of 2 points
        QCOMPARE(text.matrix.m11(), 0.5);
        QVERIFY2(std::abs(text.width - 100.0) < 2.0, qPrintable(QString::number(text.width)));
        text.text = QStringLiteral("Test");
        text.size = 12.0;
        QString error;
        QVERIFY2(doc->addText(page, text, &error), qPrintable(error));
        const int added = int(doc->pageContent(page)->elements.size()) - 1;
        const QRectF box = doc->pageContent(page)->editedBounds(added, doc->pageEdits(page));
        QVERIFY(std::abs(doc->textLine(page, added, box.center()).size - 6.0) < 0.01);

        const auto widths = [&](AddedText::Family family)
        {
            AddedText next = text;
            next.family = family;
            doc->addText(page, next, &error);
            std::vector<double> result = doc->page(page)->edited->stream.fonts.back().standardWidths;
            result.resize(95);   // space to tilde
            return result;
        };
        const std::vector<double> helvetica = {
            278, 278, 355, 556, 556, 889, 667, 191, 333, 333, 389, 584, 278, 333, 278, 278, 556, 556, 556, 556, 556, 556, 556, 556,
            556, 556, 278, 278, 584, 584, 584, 556, 1015, 667, 667, 722, 722, 667, 611, 778, 722, 278, 500, 667, 556, 833, 722, 778,
            667, 778, 722, 667, 611, 722, 667, 944, 667, 667, 611, 278, 278, 278, 469, 556, 333, 556, 556, 500, 556, 556, 278, 556,
            556, 222, 222, 500, 222, 833, 556, 556, 556, 556, 333, 500, 278, 556, 500, 722, 500, 500, 500, 334, 260, 334, 584 };
        const std::vector<double> times = {
            250, 333, 408, 500, 500, 833, 778, 180, 333, 333, 500, 564, 250, 333, 250, 278, 500, 500, 500, 500, 500, 500, 500, 500,
            500, 500, 278, 278, 564, 564, 564, 444, 921, 722, 667, 667, 722, 611, 556, 722, 722, 333, 389, 722, 611, 889, 722, 722,
            556, 722, 667, 556, 611, 722, 722, 944, 722, 722, 611, 333, 278, 333, 469, 500, 333, 444, 500, 444, 500, 444, 333, 500,
            500, 278, 278, 500, 278, 778, 500, 500, 500, 500, 333, 389, 278, 500, 500, 722, 500, 500, 444, 480, 200, 480, 541 };
        const auto compare = [](const std::vector<double>& got, const std::vector<double>& wanted)
        {
            QStringList different;
            for (size_t i = 0; i < wanted.size(); ++i)
            {
                if (std::abs(got[i] - wanted[i]) > 1.0)
                {
                    different << QStringLiteral("%1: %2, not %3").arg(QChar(char16_t(32 + i))).arg(got[i]).arg(wanted[i]);
                }
            }
            return different.join(QStringLiteral("; "));
        };
        QCOMPARE(compare(doc->page(page)->edited->stream.fonts.back().standardWidths, helvetica), QString());
        QCOMPARE(compare(widths(AddedText::Family::Serif), times), QString());
        QCOMPARE(compare(widths(AddedText::Family::Mono), std::vector<double>(95, 600.0)), QString());
    }

    /// A new text and a new size (docs/EDITING_DESIGN.md, section 4c): the rectangle, the dialog, the corner handles.
    void newTextsAndResizing()
    {
        MainWindow w;
        w.resize(1100, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(fixture("edit-text.pdf")));
        DocumentModel* doc = w.document();
        PageView* view = w.pageView();
        view->setZoomMode(PageView::ZoomMode::FitPage);
        const PageUid page = view->page();
        const size_t objects = doc->pageContent(page)->elements.size();
        const auto at = [view](const QPointF& user)
        {
            const double scale = view->zoom() * view->logicalDpiX() / 72.0;
            const double left = std::round((view->viewport()->width() - 595.28 * scale) / 2.0);
            return QPoint(qRound(left + user.x() * scale), qRound(16.0 + (841.89 - user.y()) * scale));
        };
        // Fills in the dialog, or cancels it.
        bool seen = false;
        const auto answer = [&seen](const QString& text, bool accept)
        {
            seen = false;
            QTimer::singleShot(200, qApp, [&seen, text, accept]
            {
                auto* dialog = qobject_cast<NewTextDialog*>(QApplication::activeModalWidget());
                if (!dialog)
                {
                    return;
                }
                seen = true;
                auto* ok = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
                auto* edit = dialog->findChild<QPlainTextEdit*>();
                seen = !ok->isEnabled();     // nothing to insert yet
                edit->setPlainText(text);
                if (qEnvironmentVariableIsSet("PDF_NINJA_SHOTS"))
                {
                    dialog->grab().save(qEnvironmentVariable("PDF_NINJA_SHOTS") + "/dialog.png");
                }
                accept ? ok->click() : dialog->reject();
            });
        };
        // Esc ends waiting for the rectangle, not the tool.
        w.insertText();
        QVERIFY(view->editActive());
        QSignalSpy requested(view, &PageView::newTextRequested);
        QTest::keyClick(view, Qt::Key_Escape);
        QVERIFY(view->editActive());
        drag(view->viewport(), at({ 320, 400 }), at({ 480, 300 }));
        QCOMPARE(requested.count(), 0);
        // Cancelled in the dialog: nothing happens.
        w.insertText();
        answer("x", false);
        drag(view->viewport(), at({ 320, 400 }), at({ 480, 300 }));
        QVERIFY(seen && requested.count() == 1 && !doc->canUndo());
        // A text in the rectangle, broken at its width, as large as the text nearby; it is selected.
        w.insertText();
        answer(QStringLiteral("Notiz zu dieser Aufgabe: bitte noch einmal lesen"), true);
        drag(view->viewport(), at({ 320, 400 }), at({ 480, 300 }));
        QVERIFY(seen);
        QCOMPARE(doc->pageContent(page)->elements.size(), objects + 1);
        QCOMPARE(view->selectedElement(), int(objects));
        QRectF box = doc->pageContent(page)->editedBounds(int(objects), doc->pageEdits(page));
        QVERIFY2(box.left() > 318 && box.right() < 482 && box.bottom() < 402 && box.height() > 20,
                 qPrintable(QStringLiteral("%1 %2 %3 %4").arg(box.left()).arg(box.right()).arg(box.bottom()).arg(box.height())));
        QCOMPARE(doc->textLine(page, int(objects), QPointF(box.left() + 5, box.bottom() - 5)).size, 12.0);
        // Drag the upper right corner: twice as large, the lower left corner stays.
        const double scale = view->zoom() * view->logicalDpiX() / 72.0;
        const QPoint corner = at(box.bottomRight()) + QPoint(6, -6);
        drag(view->viewport(), corner, corner + QPoint(qRound(box.width() * scale * 0.5), -qRound(box.height() * scale * 0.5)));
        QRectF larger = doc->pageContent(page)->editedBounds(int(objects), doc->pageEdits(page));
        QVERIFY2(std::abs(larger.width() / box.width() - 1.5) < 0.05, qPrintable(QString::number(larger.width() / box.width())));
        QVERIFY(std::abs(larger.left() - box.left()) < 1.0 && std::abs(larger.top() - box.top()) < 1.0);
        if (qEnvironmentVariableIsSet("PDF_NINJA_SHOTS"))
        {
            QTest::qWait(1500);
            w.grab().save(qEnvironmentVariable("PDF_NINJA_SHOTS") + "/window.png");
        }
        // The new text is a line like the others.
        QString error;
        const TextLine line = doc->textLine(page, int(objects), QPointF(larger.left() + 5, larger.bottom() - 5));
        QVERIFY(line.text.startsWith(QStringLiteral("Notiz")));
        QVERIFY2(doc->changeText(page, line.segments.front(), QStringLiteral("Hinweis"), &error, nullptr), qPrintable(error));
        // Every step back: change, size, text.
        QVERIFY(doc->undo() && doc->undo());
        QCOMPARE(doc->pageContent(page)->editedBounds(int(objects), doc->pageEdits(page)), box);
        QVERIFY(doc->undo());
        QCOMPARE(doc->pageContent(page)->elements.size(), objects);
        QVERIFY(!doc->isModified());
        QVERIFY(doc->redo());
        QCOMPARE(doc->pageContent(page)->elements.size(), objects + 1);
        QVERIFY(doc->undo());
        // On a turned page the text is upright as the page is shown: along the y axis of the page itself.
        QVERIFY(doc->rotatePages({ page }, 1));
        w.insertText();
        answer(QStringLiteral("turned"), true);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, view->viewport()->rect().center());
        QVERIFY(seen);
        QCOMPARE(doc->pageContent(page)->elements.size(), objects + 1);
        box = doc->pageContent(page)->elements.back().bounds;
        QVERIFY(box.height() > 1.5 * box.width());
    }

    void masksAreShownWhiteAndFollowRotation()
    {
        auto w = open("geometry.pdf");
        QVERIFY(w);
        DocumentModel* doc = w->document();
        PageView* view = w->pageView();
        const PageUid page = view->page();
        // geometry.pdf page 1: a black target square at 30..55 % of the width, 55..70 % of the height (600 x 800).
        auto blackPixels = [&] {
            const QImage shot = view->viewport()->grab().toImage();
            int black = 0;
            for (int y = 0; y < shot.height(); y += 2)
                for (int x = 0; x < shot.width(); x += 2)
                {
                    const QColor c = shot.pixelColor(x, y);
                    black += (c.red() < 40 && c.green() < 40 && c.blue() < 40);
                }
            return black;
        };
        QTRY_VERIFY_WITH_TIMEOUT(blackPixels() > 100, 8000); // the target is visible before masking
        const QRectF target(180, 440, 150, 120);
        QVERIFY(doc->addMask(page, target));
        QTRY_COMPARE_WITH_TIMEOUT(blackPixels(), 0, 8000);
        QVERIFY(doc->rotatePages({ page }, 1));
        QCOMPARE(doc->page(page)->masks.front().rect, target); // stored independent of the rotation
        QTRY_COMPARE_WITH_TIMEOUT(blackPixels(), 0, 8000);   // still covered in the rotated view
        QVERIFY(doc->undo());
        QVERIFY(doc->undo());
        QTRY_VERIFY_WITH_TIMEOUT(blackPixels() > 100, 8000);
    }

    void escapeCancelsDrawing()
    {
        auto w = open("scan.pdf");
        QVERIFY(w);
        PageView* view = w->pageView();
        view->setToolActive(true);
        view->setFocus();
        QTest::mousePress(view->viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(200, 200));
        QMouseEvent move(QEvent::MouseMove, QPointF(300, 300), view->viewport()->mapToGlobal(QPointF(300, 300)), Qt::NoButton,
                         Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(view->viewport(), &move);
        QTest::keyClick(view, Qt::Key_Escape);
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(300, 300));
        QCOMPARE(w->document()->maskCount(), 0);
        QVERIFY(view->toolActive()); // first Esc cancels the drawing, the tool stays active
    }

    /// Review findings L2 and M2: the searchable export through the main window with a redacted page. Page 2 is a scan
    /// below a digital header of 41 characters: OCR leaves it out, the window reports it with the count and, when the
    /// user agrees, recognizes it in a second save; the header is not added a second time.
    void searchableSaveRedactsReportsAndRecognizesSkippedPages_data()
    {
        QTest::addColumn<bool>("recognize");
        QTest::newRow("answer close") << false;
        QTest::newRow("answer recognize") << true;
    }

    void searchableSaveRedactsReportsAndRecognizesSkippedPages()
    {
        QFETCH(bool, recognize);
        auto w = open("ocr-ui.pdf");
        QVERIFY(w);
        QFile manifestFile(fixture("fixtures.json"));
        QVERIFY(manifestFile.open(QIODevice::ReadOnly));
        const QJsonArray name = QJsonDocument::fromJson(manifestFile.readAll()).object().value("ocr-ui.pdf").toObject()
                                    .value("pages").toArray().at(0).toObject().value("markers").toObject()
                                    .value("TEST_NAME_9A_XYZ").toArray();
        QCOMPARE(name.size(), 4);
        const QRectF box = QRectF(QPointF(name[0].toDouble(), name[1].toDouble()),
                                  QPointF(name[2].toDouble(), name[3].toDouble())).normalized();
        QVERIFY(w->document()->addMask(w->document()->pages().front().uid, box));

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString target = dir.filePath(QStringLiteral("Arbeitsblatt durchsuchbar ä.pdf"));
        w->setTestHooks({ target, recognize });
        QVERIFY(w->saveDocument(true, true));

        const QList<ExportResult>& results = w->lastExportResults();
        QCOMPARE(results.size(), recognize ? 2 : 1);
        QVERIFY2(results[0].ok, qPrintable(results[0].error));
        QCOMPARE(results[0].statistics.rasterizedPages, 1);
        QCOMPARE(results[0].statistics.ocrPages, QList<int>{ 0 });
        QCOMPARE(w->lastOfferedOcrPages().size(), 1);
        QCOMPARE(w->lastOfferedOcrPages()[0].page, 1);
        QCOMPARE(w->lastOfferedOcrPages()[0].visibleCharacters, 41);
        if (recognize)
        {
            QVERIFY2(results[1].ok, qPrintable(results[1].error));
            QCOMPARE(results[1].statistics.ocrPages, QList<int>{ 1 });
            QVERIFY(results[1].statistics.ocrSkipped.isEmpty());
            QCOMPARE(results[1].statistics.ocrCurrentLayers, 1);
        }

        // The written file, read back with the engine: page 1 searchable without the redacted name, page 2 searchable
        // only after the second save, its header once.
        LoadResult written = loadPdfFile(target, [](QString*) { return false; });
        QCOMPARE(int(written.status), int(LoadResult::Status::Ok));
        PageDrawContext context(written.source.document);
        const QString page1 = context.extractText(0);
        const QString page2 = context.extractText(1);
        QVERIFY2(page1.contains(QStringLiteral("MITOCHONDRIEN")) && page1.contains(QStringLiteral("RIBOSOMEN")),
                 qPrintable(page1));
        QVERIFY2(!page1.contains(QStringLiteral("TEST_NAME")) && !page1.contains(QStringLiteral("XYZ")), qPrintable(page1));
        QCOMPARE(page2.contains(QStringLiteral("CHLOROPHYLL")), recognize);
        QCOMPARE(page2.count(QStringLiteral("Arbeitsblatt")), 1);
        QCOMPARE(w->document()->pageCount(), 2);
    }

    /// Advanced OCR: through the main window, a file made searchable before is saved again with the profile "Science &
    /// Technology" and "recognize again": both earlier PDF Ninja layers are replaced and no text is doubled. Without
    /// "recognize again", the earlier layers are kept.
    void searchableSaveWithScienceProfileReplacesEarlierLayers()
    {
        auto w = open("ocr-ui.pdf");
        QVERIFY(w);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        w->setTestHooks({ dir.filePath(QStringLiteral("standard.pdf")), true });
        QVERIFY(w->saveDocument(true, true));
        QCOMPARE(w->lastExportResults().size(), 2);

        w->setTestHooks({ dir.filePath(QStringLiteral("kept.pdf")), false, OcrSettings{ OcrProfile::Science, false } });
        QVERIFY(w->saveDocument(true, true));
        QCOMPARE(w->lastExportResults().constLast().statistics.ocrCurrentLayers, 2);
        QVERIFY(w->lastExportResults().constLast().statistics.ocrPages.isEmpty());

        const QString target = dir.filePath(QStringLiteral("science.pdf"));
        w->setTestHooks({ target, false, OcrSettings{ OcrProfile::Science, true } });
        QVERIFY(w->saveDocument(true, true));
        const ExportResult& result = w->lastExportResults().constLast();
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(result.statistics.ocrReplacedLayers, 2);
        QCOMPARE(result.statistics.ocrPages, (QList<int>{ 0, 1 }));
        QCOMPARE(result.statistics.ocrCurrentLayers, 0);

        LoadResult written = loadPdfFile(target, [](QString*) { return false; });
        QCOMPARE(int(written.status), int(LoadResult::Status::Ok));
        PageDrawContext context(written.source.document);
        const QString page1 = context.extractText(0);
        const QString page2 = context.extractText(1);
        // The fixture is a coarse bitmap font, so the text itself is not compared here (reading quality: benchmark).
        // What matters: the earlier words are gone (no doubled text) and the digital header is still there once.
        QVERIFY2(page1.count(QStringLiteral("BIOLOGIE")) == 1, qPrintable(page1));
        QVERIFY2(page2.count(QStringLiteral("Arbeitsblatt")) == 1, qPrintable(page2));
        QVERIFY2(page1.count(QStringLiteral("RIBOSOMEN")) <= 1 && page2.count(QStringLiteral("CHLOROPHYLL")) <= 1,
                 qPrintable(page1 + page2));
        QVERIFY(context.analyzeExistingText(0).ownLayerCurrent && context.analyzeExistingText(1).ownLayerCurrent);
    }

    /// RC3: the recognition profile preselected for searchable saves is Science & Technology (chemistry tests), and
    /// typed page numbers are read as expected.
    void ocrDefaultsAndPageNumbers()
    {
        MainWindow w;
        QCOMPARE(int(w.ocrSettings().profile), int(OcrProfile::Science));
        QVERIFY(!w.ocrSettings().pages.has_value());
        QCOMPARE(parsePageList(QStringLiteral("1-3, 5"), 6), (QSet<int>{ 0, 1, 2, 4 }));
        QCOMPARE(parsePageList(QStringLiteral("4-"), 6), (QSet<int>{ 3, 4, 5 }));
        QCOMPARE(parsePageList(QStringLiteral(" -2; 6 "), 6), (QSet<int>{ 0, 1, 5 }));
        QCOMPARE(parsePageList(QStringLiteral("2–3"), 6), (QSet<int>{ 1, 2 }));
        QCOMPARE(parsePageList(QStringLiteral(" 1 – 2 "), 6), (QSet<int>{ 0, 1 }));
        for (const char* wrong : { "", "0", "7", "3-2", "a", "1,,x", "1-9", "-", "–", " – ", "--", "––", "1,–", "–;2", "1,,2", "1;;2",
                                   ",1", "1,", ",", "1-2-3", "—" })
        {
            QVERIFY2(parsePageList(QString::fromUtf8(wrong), 6).isEmpty(), wrong);
        }
    }

    /// RC4 (review RC3 A5-M1, A5-M2): the dialog for a searchable save fits on the screen (also at 200 %, gui-hidpi),
    /// its buttons are in view without scrolling, every option can be scrolled to, and a dash alone does not enable
    /// Continue.
    void ocrDialogFitsOnTheScreen()
    {
        auto w = open("ocr-ui.pdf");
        QVERIFY(w);
        for (const UiLanguage language : { UiLanguage::German, UiLanguage::English })
        {
            QVERIFY(setUiLanguage(language));
            QTest::qWait(50);
            std::unique_ptr<QDialog> dialog(w->createOcrDialog(MainWindow::OcrScope::ChosenPages));
            dialog->show();
            QVERIFY(QTest::qWaitForWindowExposed(dialog.get()));
            const QSize usable = dialog->screen()->availableGeometry().size();
            QVERIFY2(dialog->frameGeometry().width() <= usable.width() && dialog->frameGeometry().height() <= usable.height(),
                     qPrintable(QStringLiteral("%1x%2 on %3x%4").arg(dialog->frameGeometry().width()).arg(dialog->frameGeometry().height())
                                    .arg(usable.width()).arg(usable.height())));
            auto* buttons = dialog->findChild<QDialogButtonBox*>();
            QVERIFY(buttons);
            for (QAbstractButton* button : buttons->buttons())
            {
                const QRect inDialog(button->mapTo(dialog.get(), QPoint()), button->size());
                QVERIFY2(button->isVisible() && dialog->rect().contains(inDialog), qPrintable(button->text()));
                QVERIFY(button->visibleRegion().boundingRect() == button->rect());
            }
            if (const QString folder = qEnvironmentVariable("PDF_NINJA_SCREENSHOTS"); !folder.isEmpty())
            {
                QDir().mkpath(folder);
                const char* name = language == UiLanguage::German ? "04-ocr-dialog-de.png" : "04-ocr-dialog-en.png";
                dialog->grab().save(QDir(folder).filePath(QLatin1String(name)));
            }
            auto* scroll = dialog->findChild<QScrollArea*>();
            QVERIFY(scroll && scroll->widget());
            const QSize room = scroll->maximumViewportSize();
            QCOMPARE(scroll->verticalScrollBar()->isVisible(), scroll->widget()->heightForWidth(room.width()) > room.height());
            QVERIFY2(scroll->widget()->width() <= scroll->viewport()->width() || scroll->horizontalScrollBar()->isVisible(),
                     "options cut off at the right");
            QList<QWidget*> options;
            for (QAbstractButton* option : scroll->widget()->findChildren<QAbstractButton*>())
            {
                options << option;
            }
            auto* pageList = dialog->findChild<QLineEdit*>(QStringLiteral("ocrPageList"));
            QVERIFY(pageList && options.size() == 6);
            options << pageList;
            for (QWidget* option : options)
            {
                scroll->ensureWidgetVisible(option, 0, 0);
                scroll->horizontalScrollBar()->setValue(0);
                const QRect place(option->mapTo(scroll->viewport(), QPoint()), option->size());
                QVERIFY(place.top() >= 0 && place.bottom() < scroll->viewport()->height());
                QVERIFY(place.left() >= 0 && place.left() < scroll->viewport()->width());
            }
            QPushButton* ok = buttons->button(QDialogButtonBox::Ok);
            QVERIFY(ok->isEnabled());
            for (const char* wrong : { "-", "–", "1,,2", "" })
            {
                pageList->setText(QString::fromUtf8(wrong));
                QVERIFY2(!ok->isEnabled(), wrong);
            }
            pageList->setText(QStringLiteral("1–2"));
            QVERIFY(ok->isEnabled());
            if (language == UiLanguage::English)
            {
                ok->click();
                QCOMPARE(w->ocrSettings().pages.value_or(QSet<int>()), (QSet<int>{ 0, 1 }));
            }
        }
    }

    /// RC4 (review RC3 A5-L1): no letter is underlined twice in one menu or in the dialog for a searchable save.
    void mnemonicsAreUnique()
    {
        auto w = open("ocr-ui.pdf");
        QVERIFY(w);
        const auto repeated = [](const QStringList& texts)
        {
            QStringList problems;
            QHash<QChar, QString> known;
            for (QString text : texts)
            {
                text.replace(QStringLiteral("&&"), QStringLiteral(" "));
                const qsizetype at = text.indexOf(QLatin1Char('&'));
                if (at < 0 || at + 1 >= text.size())
                {
                    continue;
                }
                const QChar letter = text.at(at + 1).toUpper();
                if (known.contains(letter))
                {
                    problems << QStringLiteral("%1: \"%2\", \"%3\"").arg(letter).arg(known.value(letter), text);
                }
                known.insert(letter, text);
            }
            return problems;
        };
        const auto textsOf = [](const QList<QAction*>& actions)
        {
            QStringList texts;
            for (const QAction* a : actions)
            {
                texts << a->text();
            }
            return texts;
        };
        for (const UiLanguage language : { UiLanguage::German, UiLanguage::English })
        {
            QVERIFY(setUiLanguage(language));
            QTest::qWait(50);
            QStringList problems = repeated(textsOf(w->menuBar()->actions()));
            const QList<QMenu*> menus = w->findChildren<QMenu*>();
            QVERIFY(menus.size() >= 7);
            for (const QMenu* menu : menus)
            {
                problems << repeated(textsOf(menu->actions()));
            }
            // The context menu of the page list exists only while it is open.
            QStringList context;
            QTimer::singleShot(0, w.get(), [&context, &textsOf]
            {
                if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget()))
                {
                    context = textsOf(menu->actions());
                    menu->close();
                }
            });
            w->showThumbnailMenu(w->mapToGlobal(QPoint(20, 20)));
            QVERIFY(context.size() >= 8);
            problems << repeated(context);

            std::unique_ptr<QDialog> dialog(w->createOcrDialog(MainWindow::OcrScope::AllPages));
            QStringList inDialog;
            for (const QAbstractButton* button : dialog->findChildren<QAbstractButton*>())
            {
                inDialog << button->text();
            }
            problems << repeated(inDialog);
            QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QStringLiteral("; "))));
        }
    }

    /// RC3: only the chosen page is recognized; the other page keeps no text layer.
    void searchableSaveOfTheCurrentPageOnly()
    {
        auto w = open("ocr-ui.pdf");
        QVERIFY(w);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString target = dir.filePath(QStringLiteral("page2.pdf"));
        w->setTestHooks({ target, false, OcrSettings{ OcrProfile::Standard, false, QSet<int>{ 1 } } });
        QVERIFY(w->saveDocument(true, true));
        const ExportResult& result = w->lastExportResults().constLast();
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(result.statistics.ocrPages, (QList<int>{ 1 }));
        LoadResult written = loadPdfFile(target, [](QString*) { return false; });
        QCOMPARE(int(written.status), int(LoadResult::Status::Ok));
        PageDrawContext context(written.source.document);
        QVERIFY(!context.analyzeExistingText(0).ownLayerCurrent && !context.analyzeExistingText(0).ownLayerStale);
        QVERIFY(context.analyzeExistingText(1).ownLayerCurrent);
    }

    /// RC3: Ctrl+C / Ctrl+X / Ctrl+V copy, cut and paste pages (with their redactions) after the current page; each
    /// is one undo step. Pasting after another file was opened inserts nothing.
    void copyCutAndPastePages()
    {
        auto w = open("scan.pdf");
        QVERIFY(w);
        DocumentModel* doc = w->document();
        ThumbnailView* list = thumbnails(*w);
        const std::vector<PageEntry> original = doc->pages();
        QVERIFY(doc->addMask(original[0].uid, QRectF(50, 50, 100, 40)) != 0);
        list->selectUids({ original[0].uid }, original[0].uid);
        QTest::keyClick(w.get(), Qt::Key_C, Qt::ControlModifier);
        list->selectUids({ original[2].uid }, original[2].uid);
        QTest::qWait(20);
        QTest::keyClick(w.get(), Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(doc->pageCount(), 4);
        const PageEntry& pasted = doc->pages()[3];
        QCOMPARE(pasted.sourcePage, original[0].sourcePage);
        QCOMPARE(int(pasted.masks.size()), 1);
        QVERIFY(pasted.uid != original[0].uid && pasted.masks[0].id != doc->pages()[0].masks[0].id);

        list->selectUids({ original[1].uid }, original[1].uid);
        QTest::keyClick(w.get(), Qt::Key_X, Qt::ControlModifier);
        QCOMPARE(doc->pageCount(), 3);
        list->selectUids({ doc->pages()[0].uid }, doc->pages()[0].uid);
        QTest::qWait(20);
        QTest::keyClick(w.get(), Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(doc->pageCount(), 4);
        QCOMPARE(doc->pages()[1].sourcePage, original[1].sourcePage);
        QVERIFY(doc->undo());
        QCOMPARE(doc->pageCount(), 3);

        doc->markSaved(); // no question about unsaved changes
        QVERIFY(w->openFile(fixture("ocr-ui.pdf")));
        const int pages = doc->pageCount();
        w->pastePages();
        QCOMPARE(doc->pageCount(), pages);
    }

    /// 1.3.0: the tool bar in the order of the owner's request of 2026-12-16 (no searchable save, no undo/redo there);
    /// the interface switches to German and back while the window is open.
    void toolBarAndLanguage()
    {
        auto w = open("scan.pdf");
        QVERIFY(w);
        auto* bar = w->findChild<QToolBar*>(QStringLiteral("toolbar"));
        QVERIFY(bar);
        QStringList order;
        for (QAction* a : bar->actions())
        {
            const QWidget* widget = bar->widgetForAction(a);
            if (a->isSeparator())
            {
                continue;
            }
            if (widget && widget->objectName() == QLatin1String("ocrButton"))
            {
                order << QStringLiteral("OCR");
            }
            else if (widget && widget->objectName() == QLatin1String("languageButton"))
            {
                order << QStringLiteral("Language");
            }
            else if (!a->iconText().isEmpty())
            {
                order << a->iconText();
            }
        }
        QCOMPARE(order, (QStringList{ QStringLiteral("Open"), QStringLiteral("Save as"), QStringLiteral("Insert pages"),
                                      QStringLiteral("Rotate pages left"), QStringLiteral("Rotate pages right"),
                                      QStringLiteral("Objects"), QStringLiteral("Redact"), QStringLiteral("OCR"), QStringLiteral("Zoom out"),
                                      QStringLiteral("Zoom in"), QStringLiteral("Language") }));
        auto* ocr = w->findChild<QToolButton*>(QStringLiteral("ocrButton"));
        QVERIFY(ocr && ocr->menu() && ocr->menu()->actions().size() == 3);
        QVERIFY(!ocr->icon().pixmap(QSize(24, 24)).isNull());

        const QString file = w->menuBar()->actions().value(0)->text();
        QCOMPARE(file, QStringLiteral("&File"));
        QVERIFY(setUiLanguage(UiLanguage::German));
        QTest::qWait(50); // the language change reaches the widgets as posted events
        QCOMPARE(w->menuBar()->actions().value(0)->text(), QStringLiteral("&Datei"));
        QCOMPARE(ocr->menu()->actions().value(1)->text(), QStringLiteral("Texterkennung: a&ktuelle Seite …"));
        QCOMPARE(w->findChild<QToolButton*>(QStringLiteral("languageButton"))->text(), QStringLiteral("DE"));
        QVERIFY(setUiLanguage(UiLanguage::English));
        QTest::qWait(50);
        QCOMPARE(w->menuBar()->actions().value(0)->text(), QStringLiteral("&File"));
    }

    /// 1.3.0: Save writes over the opened file (no new name), also a second time; a file inserted in this session
    /// stays protected; Close removes the document without saving and without a question.
    void saveOverwritesTheOpenedFileAndCloseDiscards()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("Arbeitsblatt ä.pdf"));
        const QString other = dir.filePath(QStringLiteral("eingefügt.pdf"));
        QVERIFY(QFile::copy(fixture("scan.pdf"), path));
        QVERIFY(QFile::copy(fixture("ocr-ui.pdf"), other));
        auto w = std::make_unique<MainWindow>();
        w->resize(1100, 800);
        w->show();
        QVERIFY(QTest::qWaitForWindowExposed(w.get()));
        QVERIFY(w->openFile(path));
        DocumentModel* doc = w->document();
        const int pages = doc->pageCount();
        QVERIFY(pages >= 3);

        QVERIFY(doc->deletePages({ doc->pages().back().uid }));
        QVERIFY(w->saveDocument(false, false));
        QVERIFY2(w->lastExportResults().constLast().ok, qPrintable(w->lastExportResults().constLast().error));
        QCOMPARE(QDir(dir.path()).entryList({ QStringLiteral("*.pdf") }, QDir::Files).size(), 2);
        LoadResult written = loadPdfFile(path, [](QString*) { return false; });
        QCOMPARE(int(written.status), int(LoadResult::Status::Ok));
        QCOMPARE(int(written.source.pages.size()), pages - 1);
        QVERIFY(w->windowTitle().contains(QStringLiteral("Arbeitsblatt ä.pdf")));
        QVERIFY(!doc->isModified());

        QVERIFY(doc->addMask(doc->pages().front().uid, QRectF(50, 50, 100, 40)) != 0);
        QVERIFY(w->saveDocument(false, false));
        QCOMPARE(w->lastExportResults().constLast().statistics.rasterizedPages, 1);
        written = loadPdfFile(path, [](QString*) { return false; });
        QCOMPARE(int(written.source.pages.size()), pages - 1);

        // Pages of another file: that file is not replaced, also when chosen in Save as.
        LoadResult insert = loadPdfFile(other, [](QString*) { return false; });
        QCOMPARE(int(insert.status), int(LoadResult::Status::Ok));
        doc->insertSourcePages(doc->addSource(std::move(insert.source)), doc->pageCount());
        const QByteArray before = contents(other);
        w->setTestHooks({ other });
        pressInNextDialog(Qt::Key_Escape);
        QVERIFY(!w->saveDocument(true, false));
        QCOMPARE(contents(other), before);

        // Close: no question, nothing written, the window stays open and empty.
        const QByteArray saved = contents(path);
        QVERIFY(doc->isModified());
        w->closeDocument();
        QCOMPARE(doc->pageCount(), 0);
        QVERIFY(w->isVisible());
        QCOMPARE(contents(path), saved);
        QCOMPARE(w->windowTitle(), QStringLiteral("PDF Ninja[*]"));
        QVERIFY(!w->isWindowModified());
    }

    /// 1.3.1 (review of 2027-01-01, A1-H1): Save does not overwrite a version that another program wrote into the
    /// opened file; the work can be saved under another name, and the other version stays.
    void saveKeepsAVersionWrittenByAnotherProgram()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("Arbeitsblatt.pdf"));
        const QString elsewhere = dir.filePath(QStringLiteral("Arbeitsblatt neu.pdf"));
        QVERIFY(QFile::copy(fixture("scan.pdf"), path));
        auto w = std::make_unique<MainWindow>();
        w->resize(1100, 800);
        w->show();
        QVERIFY(QTest::qWaitForWindowExposed(w.get()));
        QVERIFY(w->openFile(path));
        DocumentModel* doc = w->document();
        const int pages = doc->pageCount();
        QVERIFY(pages >= 3);

        // Another program writes a newer version into the same file (same name, same file, other bytes).
        const QString identity = fileIdentity(path);
        const QByteArray newer = contents(fixture("ocr-ui.pdf"));
        {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QCOMPARE(file.write(newer), newer.size());
        }
        QCOMPARE(fileIdentity(path), identity);

        QVERIFY(doc->deletePages({ doc->pages().back().uid }));
        auto question = std::make_shared<QString>();
        pressInNextMessageBox(Qt::Key_Escape, question);
        QVERIFY(!w->saveDocument(false, false));
        QVERIFY(question->contains(QStringLiteral("no longer holds what was opened here")));
        QVERIFY(w->lastExportResults().constLast().targetChanged);
        QCOMPARE(contents(path), newer);
        QVERIFY(doc->isModified());
        QCOMPARE(doc->pageCount(), pages - 1);
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden).size(), 1);

        // The same question answered with its default button, Save as: the work goes to the other name.
        w->setTestHooks({ elsewhere });
        pressInNextMessageBox(Qt::Key_Return);
        QVERIFY(w->saveDocument(false, false));
        QVERIFY2(w->lastExportResults().constLast().ok, qPrintable(w->lastExportResults().constLast().error));
        QCOMPARE(contents(path), newer);
        const LoadResult written = loadPdfFile(elsewhere, [](QString*) { return false; });
        QCOMPARE(int(written.status), int(LoadResult::Status::Ok));
        QCOMPARE(int(written.source.pages.size()), pages - 1);
        QVERIFY(w->windowTitle().contains(QStringLiteral("Arbeitsblatt neu.pdf")));
        QVERIFY(!doc->isModified());

        // The new file is the document now: Save writes over it as before.
        w->setTestHooks({});
        QVERIFY(doc->deletePages({ doc->pages().back().uid }));
        QVERIFY(w->saveDocument(false, false));
        QCOMPARE(int(loadPdfFile(elsewhere, [](QString*) { return false; }).source.pages.size()), pages - 2);
        QCOMPARE(contents(path), newer);
    }

    /// Review of 2027-01-02, A2: the answer to "replace it?" is about the file as it was when the question was asked.
    void saveAsReplacesOnlyTheFileThatWasConfirmed()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("a.pdf")), other = dir.filePath(QStringLiteral("b.pdf"));
        QVERIFY(QFile::copy(fixture("scan.pdf"), path) && QFile::copy(fixture("ocr-ui.pdf"), other));
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.openFile(path));
        const QByteArray old = contents(other), newer = old + "% newer\n";
        MainWindow::TestHooks hooks;
        hooks.saveTarget = other;
        hooks.replaceFile = [] { return false; };
        w.setTestHooks(hooks);
        QVERIFY(!w.saveDocument(true, false));
        QCOMPARE(contents(other), old);
        // Another program writes while the question is open.
        hooks.replaceFile = [&]
        {
            QFile file(other);
            return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(newer) == newer.size();
        };
        w.setTestHooks(hooks);
        auto message = std::make_shared<QString>();
        pressInNextMessageBox(Qt::Key_Return, message);
        QVERIFY(!w.saveDocument(true, false));
        QVERIFY2(message->contains(QStringLiteral("changed or replaced")), qPrintable(*message));
        QCOMPARE(contents(other), newer);
        hooks.replaceFile = [] { return true; };
        w.setTestHooks(hooks);
        QVERIFY(w.saveDocument(true, false));
        QVERIFY(contents(other) != newer);
    }

    /// 1.3.1 (review of 2027-01-01, A1-M1): when the saved file cannot be read back, the window does not go on with
    /// the old pages as if they were saved; the document is closed and the saved file is complete.
    void saveThatCannotBeReadBackClosesTheDocument()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("Arbeitsblatt.pdf"));
        QVERIFY(QFile::copy(fixture("scan.pdf"), path));
        auto w = std::make_unique<MainWindow>();
        w->resize(1100, 800);
        w->show();
        QVERIFY(QTest::qWaitForWindowExposed(w.get()));
        QVERIFY(w->openFile(path));
        DocumentModel* doc = w->document();
        const int pages = doc->pageCount();
        QVERIFY(doc->deletePages({ doc->pages().back().uid }));
        w->copyPages();

        MainWindow::TestHooks hooks;
        hooks.failReloadAfterSave = true;
        w->setTestHooks(hooks);
        auto message = std::make_shared<QString>();
        pressInNextMessageBox(Qt::Key_Return, message);
        QVERIFY(w->saveDocument(false, false));
        QVERIFY(message->contains(QStringLiteral("was saved, but it could not be read again")));
        QVERIFY(w->lastExportResults().constLast().ok);
        QCOMPARE(doc->pageCount(), 0);
        QVERIFY(!doc->isModified());
        QVERIFY(!doc->canUndo());
        QCOMPARE(w->windowTitle(), QStringLiteral("PDF Ninja[*]"));
        const LoadResult written = loadPdfFile(path, [](QString*) { return false; });
        QCOMPARE(int(written.status), int(LoadResult::Status::Ok));
        QCOMPARE(int(written.source.pages.size()), pages - 1);

        // The file can be opened again and saved as usual.
        w->setTestHooks({});
        QVERIFY(w->openFile(path));
        QCOMPARE(doc->pageCount(), pages - 1);
        QVERIFY(doc->deletePages({ doc->pages().back().uid }));
        QVERIFY(w->saveDocument(false, false));
        QCOMPARE(int(loadPdfFile(path, [](QString*) { return false; }).source.pages.size()), pages - 2);
    }

    /// 1.3.0-rc.1: a file made searchable by PDF Ninja can be redacted afterwards. Before, the leak check counted the
    /// engine's /Producer of the written file as a leftover of the redacted page, whose OCR layer data hold the same
    /// text, and nothing could be saved (owner's report of 2026-12-16).
    void redactAFileMadeSearchableBefore()
    {
        auto w = open("ocr-ui.pdf");
        QVERIFY(w);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        w->setTestHooks({ dir.filePath(QStringLiteral("searchable.pdf")), false });
        QVERIFY(w->saveDocument(true, true));
        QVERIFY2(w->lastExportResults().constLast().ok, qPrintable(w->lastExportResults().constLast().error));
        QVERIFY(!w->lastExportResults().constLast().statistics.ocrPages.isEmpty());

        DocumentModel* doc = w->document();
        QVERIFY(doc->addMask(doc->pages().front().uid, QRectF(50, 50, 100, 40)) != 0);
        const QString target = dir.filePath(QStringLiteral("redacted.pdf"));
        w->setTestHooks({ target });
        QVERIFY(w->saveDocument(true, false));
        const ExportResult& result = w->lastExportResults().constLast();
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(result.statistics.rasterizedPages, 1);
        QVERIFY(QFileInfo::exists(target));
    }

    /// 1.3.0: in the question before pages are deleted, Yes is the default button (Return deletes).
    void deletePagesDefaultsToYes()
    {
        auto w = open("scan.pdf");
        QVERIFY(w);
        DocumentModel* doc = w->document();
        const int pages = doc->pageCount();
        thumbnails(*w)->selectUids({ doc->pages()[1].uid }, doc->pages()[1].uid);
        pressInNextDialog(Qt::Key_Return);
        Q_EMIT thumbnails(*w)->deleteRequested();
        QCOMPARE(doc->pageCount(), pages - 1);
    }

    void screenshots()
    {
        const QString folder = qEnvironmentVariable("PDF_NINJA_SCREENSHOTS");
        if (folder.isEmpty())
        {
            QSKIP("PDF_NINJA_SCREENSHOTS not set");
        }
        QDir().mkpath(folder);
        auto w = open("scan-ocr.pdf");
        QVERIFY(w);
        w->resize(1200, 820);
        DocumentModel* doc = w->document();
        ThumbnailView* list = thumbnails(*w);
        auto settle = [] { QTest::qWait(1500); };
        settle();
        w->grab().save(QDir(folder).filePath("01-main-window.png"));

        // Insert a second file after page 1 (as a drop from the file manager) and move the last page to the front.
        QMimeData mime;
        mime.setUrls({ QUrl::fromLocalFile(fixture("scan.pdf")) });
        const QRect first = list->visualRect(list->model()->index(0, 0));
        const QPointF below(first.center().x(), first.bottom() - 2);
        QDragEnterEvent enter(below.toPoint(), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(list->viewport(), &enter);
        QDropEvent drop(below, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(list->viewport(), &drop);
        list->movePagesTo({ doc->pages().back().uid }, 0);
        settle();
        w->grab().save(QDir(folder).filePath("02-reorder-and-import.png"));

        // Anonymization tool: the two markers of the first scan-ocr page, boxes from the fixture manifest.
        QFile manifestFile(fixture("fixtures.json"));
        QVERIFY(manifestFile.open(QIODevice::ReadOnly));
        const QJsonObject markers = QJsonDocument::fromJson(manifestFile.readAll()).object()
                                        .value("scan-ocr.pdf").toObject().value("pages").toArray().at(0).toObject()
                                        .value("markers").toObject();
        auto box = [&](const char* name) {
            const QJsonArray a = markers.value(QLatin1String(name)).toArray();
            return QRectF(QPointF(a[0].toDouble(), a[1].toDouble()), QPointF(a[2].toDouble(), a[3].toDouble())).normalized();
        };
        PageUid scanOcrPage1 = 0;
        for (const PageEntry& p : doc->pages())
        {
            const SourceDocument* src = doc->source(p.source);
            if (src && src->displayName == QStringLiteral("scan-ocr.pdf") && p.sourcePage == 0)
                scanOcrPage1 = p.uid;
        }
        QVERIFY(scanOcrPage1);
        list->setCurrentUid(scanOcrPage1);
        PageView* view = w->pageView();
        view->setZoomMode(PageView::ZoomMode::FitPage);
        view->setToolActive(true);
        QVERIFY(doc->addMask(scanOcrPage1, box("TEST_NAME_9A_XYZ")));
        QVERIFY(doc->addMask(scanOcrPage1, box("TEST_GRADE_123")));
        settle();
        drag(view->viewport(), QPoint(500, 300), QPoint(620, 340));
        settle();
        w->grab().save(QDir(folder).filePath("03-anonymization-tool.png"));
    }

    void zoomModes()
    {
        auto w = open("scan.pdf");
        QVERIFY(w);
        PageView* view = w->pageView();
        view->setZoom(1.0);
        QCOMPARE(view->zoom(), 1.0);
        view->zoomIn();
        QVERIFY(view->zoom() > 1.2);
        view->setZoomMode(PageView::ZoomMode::FitPage);
        const double fitPage = view->zoom();
        view->setZoomMode(PageView::ZoomMode::FitWidth);
        QVERIFY(view->zoom() >= fitPage);
        // Page Down scrolls to the end of the page first, then shows the next page.
        for (int i = 0; i < 10 && w->document()->indexOf(view->page()) == 0; ++i)
        {
            QTest::keyClick(view, Qt::Key_PageDown);
        }
        QCOMPARE(w->document()->indexOf(view->page()), 1);
        QCOMPARE(view->verticalScrollBar()->value(), 0);
    }
};

QTEST_MAIN(GuiTest)
#include "tst_gui.moc"
