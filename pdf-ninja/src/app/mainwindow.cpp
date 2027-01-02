// PDF Ninja - main window
// SPDX-License-Identifier: MIT
#include "mainwindow.h"

#include "exporter.h"
#include "icons.h"
#include "language.h"
#include "newtextdialog.h"
#include "pageview.h"
#include "pdfengine.h"
#include "safefile.h"
#include "thumbnails.h"

#include <QActionGroup>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QCloseEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDirIterator>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QInputDialog>
#include <QLineEdit>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QScrollArea>
#include <QSplitter>
#include <QStatusBar>
#include <QTextBrowser>
#include <QSignalBlocker>
#include <QThread>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QHBoxLayout>
#include <QStyleHints>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <atomic>
#include <memory>
#include <utility>

namespace pdfninja
{

/// Singular/plural without a loaded translation file; \p many contains %1.
static QString plural(int n, const QString& one, const QString& many)
{
    return n == 1 ? one : many.arg(n);
}

/// Accent color of the PDF Ninja branding (the red of the logo); lighter in dark mode so it stays readable.
static QColor accentColor()
{
    const bool dark = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
    return dark ? QColor(0xF0, 0x63, 0x6B) : QColor(0xB8, 0x1D, 0x2A);
}

/// Icon and name at the start of the tool bar, like the brand block of Markup Ninja (icon, two-colored name).
static QWidget* createBrand(QWidget* parent)
{
    auto* brand = new QWidget(parent);
    brand->setObjectName(QStringLiteral("brand"));
    auto* layout = new QHBoxLayout(brand);
    layout->setContentsMargins(6, 0, 10, 0);
    layout->setSpacing(6);
#ifdef PDF_NINJA_HAS_BRANDING
    QIcon icon;
    for (int size : { 16, 24, 32, 48, 64 })
    {
        icon.addFile(QStringLiteral(":/pdf-ninja/branding/pdf-ninja-icon-%1.png").arg(size), QSize(size, size));
    }
    if (!icon.isNull() && !icon.availableSizes().isEmpty())
    {
        auto* picture = new QLabel(brand);
        picture->setPixmap(icon.pixmap(QSize(24, 24), brand->devicePixelRatioF()));
        layout->addWidget(picture);
    }
#endif
    auto* name = new QLabel(brand);
    name->setTextFormat(Qt::RichText);
    name->setText(QStringLiteral("<span style=\"font-weight:700\"><span style=\"color:%1\">PDF</span> Ninja</span>")
                      .arg(accentColor().name()));
    QFont font = name->font();
    font.setPointSizeF(font.pointSizeF() * 1.2);
    name->setFont(font);
    name->setAccessibleName(QStringLiteral("PDF Ninja"));
    layout->addWidget(name);
    return brand;
}

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent)
{
    setAcceptDrops(true);
    setWindowTitle(QStringLiteral("PDF Ninja[*]"));

    m_thumbnails = new ThumbnailView(&m_document, &m_renderer, this);
    m_view = new PageView(&m_document, &m_renderer, this);

    auto* splitter = new QSplitter(Qt::Horizontal, this);
    splitter->addWidget(m_thumbnails);
    splitter->addWidget(m_view);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setChildrenCollapsible(false);
    splitter->setSizes({ 190, 900 });
    setCentralWidget(splitter);

    m_statusPage = new QLabel(this);
    m_statusMasks = new QLabel(this);
    statusBar()->addWidget(m_statusPage);
    statusBar()->addWidget(m_statusMasks, 1);

    createActions();
    createMenusAndToolBar();

    connect(&m_document, &DocumentModel::changed, this, [this]
            {
                m_renderer.setSources(m_document.sources());
                updateActions();
                updateStatus();
                updateTitle();
            });
    connect(m_thumbnails, &ThumbnailView::currentPageChanged, this, [this](PageUid uid)
            {
                m_view->setPage(uid);
                if (m_view->page() != uid)
                {
                    // A typed text that cannot be applied keeps its page open.
                    QTimer::singleShot(0, this, [this] { m_thumbnails->setCurrentUid(m_view->page()); });
                }
                updateStatus();
            });
    connect(m_thumbnails, &ThumbnailView::deleteRequested, this, &MainWindow::deleteSelection);
    connect(m_thumbnails, &ThumbnailView::contextMenuRequested, this, &MainWindow::showThumbnailMenu);
    connect(m_thumbnails, &ThumbnailView::filesDropped, this, [this](const QStringList& paths, int row)
            {
                if (m_document.pageCount() == 0)
                {
                    openFile(paths.first());
                }
                else
                {
                    insertFiles(paths, row);
                }
            });
    connect(m_thumbnails->selectionModel(), &QItemSelectionModel::selectionChanged, this, &MainWindow::updateActions);
    connect(m_view, &PageView::toolDeactivated, this, [this]
            {
                m_anonymize->setChecked(false);
                m_objects->setChecked(false);
            });
    connect(m_view, &PageView::messageRequested, this, [this](const QString& text) { statusBar()->showMessage(text, 10000); });
    connect(m_view, &PageView::newTextRequested, this, &MainWindow::addNewText);
    connect(m_view, &PageView::selectedMaskChanged, this, &MainWindow::updateActions);
    connect(m_view, &PageView::zoomChanged, this, [this](double zoom) { m_zoomButton->setText(QStringLiteral("%1 %").arg(qRound(zoom * 100))); });
    connect(m_view, &PageView::nextPageRequested, this, [this]
            {
                const int row = m_document.indexOf(m_view->page());
                if (row >= 0 && row + 1 < m_document.pageCount())
                    m_thumbnails->setCurrentUid(m_document.pages()[size_t(row + 1)].uid);
            });
    connect(m_view, &PageView::previousPageRequested, this, [this]
            {
                const int row = m_document.indexOf(m_view->page());
                if (row > 0)
                    m_thumbnails->setCurrentUid(m_document.pages()[size_t(row - 1)].uid);
            });

    updateActions();
    updateStatus();
    updateTitle();
    resize(1200, 820);
}

MainWindow::~MainWindow() = default;

void MainWindow::createActions()
{
    // Texts are set in retranslate(), also when the language changes.
    auto makeAlways = [this](const QIcon& icon, const QList<QKeySequence>& shortcuts, auto slot) -> QAction*
    {
        QAction* action = new QAction(icon, QString(), this);
        action->setShortcuts(shortcuts);
        connect(action, &QAction::triggered, this, slot);
        return action;
    };
    // A line of text that is being typed is part of the document before anything else happens to the document.
    auto make = [this, makeAlways](const QIcon& icon, const QList<QKeySequence>& shortcuts, auto slot) -> QAction*
    {
        return makeAlways(icon, shortcuts, [this, slot]
                          {
                              if (finishTextEditing())
                              {
                                  slot();
                              }
                          });
    };
    using TI = QIcon::ThemeIcon;
    m_open = make(QIcon::fromTheme(TI::DocumentOpen), { QKeySequence::Open }, [this] { openWithDialog(); });
    m_insert = make(QIcon::fromTheme(TI::ListAdd), { QKeySequence(Qt::CTRL | Qt::Key_I) }, [this] { insertWithDialog(); });
    m_saveAction = make(QIcon::fromTheme(TI::DocumentSave), { QKeySequence::Save }, [this] { save(false); });
    m_saveAs = make(QIcon::fromTheme(TI::DocumentSaveAs), { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S) },
                    [this] { save(true); });
    m_saveSearchable = make(QIcon::fromTheme(TI::EditFind), { QKeySequence(Qt::CTRL | Qt::Key_E) },
                            [this] { startOcr(OcrScope::AllPages); });
    m_ocrAll = make(ocrIcon(), {}, [this] { startOcr(OcrScope::AllPages); });
    m_ocrCurrent = make(QIcon(), { QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_E) }, [this] { startOcr(OcrScope::CurrentPage); });
    m_ocrChosen = make(QIcon(), {}, [this] { startOcr(OcrScope::ChosenPages); });
    // Close: the document goes without saving and without a question (owner's decision of 2026-12-16).
    m_closeDocument = makeAlways(QIcon::fromTheme(TI::WindowClose), { QKeySequence(Qt::CTRL | Qt::Key_W) }, [this] { closeDocument(); });
    m_quit = make(QIcon::fromTheme(TI::ApplicationExit), { QKeySequence(Qt::CTRL | Qt::Key_Q) }, [this] { close(); });
    m_undo = make(QIcon::fromTheme(TI::EditUndo), { QKeySequence::Undo }, [this] { m_document.undo(); });
    m_redo = make(QIcon::fromTheme(TI::EditRedo), { QKeySequence(Qt::CTRL | Qt::Key_Y), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z) },
                  [this] { m_document.redo(); });
    m_cutPages = make(QIcon::fromTheme(TI::EditCut), { QKeySequence::Cut }, [this] { cutPages(); });
    m_copyPages = make(QIcon::fromTheme(TI::EditCopy), { QKeySequence::Copy }, [this] { copyPages(); });
    m_pastePages = make(QIcon::fromTheme(TI::EditPaste), { QKeySequence::Paste }, [this] { pastePages(); });
    m_selectAll = make(QIcon::fromTheme(TI::EditSelectAll), { QKeySequence::SelectAll }, [this]
                       {
                           std::vector<PageUid> all;
                           for (const PageEntry& page : m_document.pages())
                           {
                               all.push_back(page.uid);
                           }
                           if (!all.empty())
                           {
                               m_thumbnails->selectUids(all, m_view->page());
                           }
                       });

    m_anonymize = new QAction(QIcon::fromTheme(TI::EditSelectAll), QString(), this);
    m_anonymize->setCheckable(true);
    connect(m_anonymize, &QAction::toggled, this, &MainWindow::setToolActive);
    m_objects = new QAction(objectsIcon(), QString(), this);
    m_objects->setCheckable(true);
    connect(m_objects, &QAction::toggled, this, &MainWindow::setObjectToolActive);
    m_insertText = make(QIcon(), { QKeySequence(Qt::CTRL | Qt::Key_T) }, [this] { insertText(); });

    m_removeMask = make(QIcon::fromTheme(TI::EditDelete), {}, [this] { m_view->deleteSelectedMask(); });
    m_rotateLeft = make(rotateIcon(false), { QKeySequence(Qt::CTRL | Qt::Key_L) }, [this] { rotateSelection(-1); });
    m_rotateRight = make(rotateIcon(true), { QKeySequence(Qt::CTRL | Qt::Key_R) }, [this] { rotateSelection(1); });
    m_duplicate = make(QIcon::fromTheme(TI::DocumentNew), { QKeySequence(Qt::CTRL | Qt::Key_D) }, [this] { duplicateSelection(); });
    // Del on the page list deletes pages there; in the page view it removes the selected redaction.
    m_delete = make(QIcon::fromTheme(TI::EditDelete), {}, [this] { deleteSelection(); });

    m_zoomIn = makeAlways(QIcon::fromTheme(TI::ZoomIn), { QKeySequence::ZoomIn }, [this] { m_view->zoomIn(); });
    m_zoomOut = makeAlways(QIcon::fromTheme(TI::ZoomOut), { QKeySequence::ZoomOut }, [this] { m_view->zoomOut(); });
    m_zoom100 = makeAlways(QIcon::fromTheme(TI::ZoomFitBest), { QKeySequence(Qt::CTRL | Qt::Key_0) }, [this] { m_view->setZoom(1.0); });
    m_fitWidth = makeAlways(QIcon::fromTheme(TI::ZoomFitBest), { QKeySequence(Qt::CTRL | Qt::Key_2) },
                      [this] { m_view->setZoomMode(PageView::ZoomMode::FitWidth); });
    m_fitPage = makeAlways(QIcon::fromTheme(TI::ZoomFitBest), { QKeySequence(Qt::CTRL | Qt::Key_1) },
                     [this] { m_view->setZoomMode(PageView::ZoomMode::FitPage); });
    m_about = makeAlways(QIcon::fromTheme(TI::HelpAbout), { QKeySequence::HelpContents }, [this] { showAbout(); });

    // Language: the names are always shown in their own language.
    m_english = new QAction(QStringLiteral("English"), this);
    m_german = new QAction(QStringLiteral("Deutsch"), this);
    auto* languages = new QActionGroup(this);
    for (QAction* a : { m_english, m_german })
    {
        a->setCheckable(true);
        languages->addAction(a);
    }
    connect(m_english, &QAction::triggered, this, [] { setUiLanguage(UiLanguage::English); });
    connect(m_german, &QAction::triggered, this, [] { setUiLanguage(UiLanguage::German); });
}

void MainWindow::createMenusAndToolBar()
{
    m_fileMenu = menuBar()->addMenu(QString());
    m_fileMenu->addAction(m_open);
    m_fileMenu->addAction(m_insert);
    m_fileMenu->addSeparator();
    m_fileMenu->addAction(m_saveAction);
    m_fileMenu->addAction(m_saveAs);
    m_fileMenu->addSeparator();
    m_fileMenu->addAction(m_saveSearchable);
    m_fileMenu->addAction(m_ocrCurrent);
    m_fileMenu->addAction(m_ocrChosen);
    m_fileMenu->addSeparator();
    m_fileMenu->addAction(m_closeDocument);
    m_fileMenu->addAction(m_quit);

    m_editMenu = menuBar()->addMenu(QString());
    m_editMenu->addAction(m_undo);
    m_editMenu->addAction(m_redo);
    m_editMenu->addSeparator();
    m_editMenu->addAction(m_cutPages);
    m_editMenu->addAction(m_copyPages);
    m_editMenu->addAction(m_pastePages);
    m_editMenu->addAction(m_selectAll);
    m_editMenu->addSeparator();
    m_editMenu->addAction(m_objects);
    m_editMenu->addAction(m_insertText);
    m_editMenu->addAction(m_anonymize);
    m_editMenu->addAction(m_removeMask);
    m_editMenu->addSeparator();
    m_editMenu->addAction(m_rotateLeft);
    m_editMenu->addAction(m_rotateRight);
    m_editMenu->addAction(m_duplicate);
    m_editMenu->addAction(m_delete);

    m_viewMenu = menuBar()->addMenu(QString());
    m_viewMenu->addAction(m_zoomIn);
    m_viewMenu->addAction(m_zoomOut);
    m_viewMenu->addAction(m_zoom100);
    m_viewMenu->addAction(m_fitWidth);
    m_viewMenu->addAction(m_fitPage);
    m_viewMenu->addSeparator();
    m_languageMenu = m_viewMenu->addMenu(QString());
    m_languageMenu->addAction(m_english);
    m_languageMenu->addAction(m_german);

    m_helpMenu = menuBar()->addMenu(QString());
    m_helpMenu->addAction(m_about);

    QToolBar* bar = addToolBar(QString());
    m_toolBar = bar;
    bar->setObjectName(QStringLiteral("toolbar"));
    bar->setMovable(false);
    bar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    const auto iconOnly = [bar](QAction* action)
    {
        if (auto* button = qobject_cast<QToolButton*>(bar->widgetForAction(action)))
            button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    };
    // Order of the owner's request of 2026-12-16: open, save as, insert pages, rotate left/right, redact, OCR, zoom,
    // language. The searchable save stays in the File menu (Ctrl+E); undo and redo in the Edit menu (Ctrl+Z, Ctrl+Y).
    bar->addWidget(createBrand(bar));
    bar->addSeparator();
    bar->addAction(m_open);
    bar->addAction(m_saveAs);
    bar->addAction(m_insert);
    bar->addSeparator();
    bar->addAction(m_rotateLeft);
    bar->addAction(m_rotateRight);
    iconOnly(m_rotateLeft);
    iconOnly(m_rotateRight);
    bar->addSeparator();
    bar->addAction(m_objects);
    bar->addAction(m_anonymize);
    for (QAction* tool : { m_objects, m_anonymize })
    {
        QWidget* w = bar->widgetForAction(tool);
        if (!w)
        {
            continue;
        }
        // The active tool is marked with the accent color.
        const QColor accent = accentColor();
        w->setStyleSheet(QStringLiteral("QToolButton:checked { border: 1px solid %1; border-radius: 4px; "
                                        "background: rgba(%2, %3, %4, 40); }")
                             .arg(accent.name()).arg(accent.red()).arg(accent.green()).arg(accent.blue()));
    }
    m_ocrMenu = new QMenu(bar);
    m_ocrMenu->addAction(m_ocrAll);
    m_ocrMenu->addAction(m_ocrCurrent);
    m_ocrMenu->addAction(m_ocrChosen);
    m_ocrButton = new QToolButton(bar);
    m_ocrButton->setObjectName(QStringLiteral("ocrButton"));
    m_ocrButton->setIcon(ocrIcon());
    m_ocrButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_ocrButton->setPopupMode(QToolButton::InstantPopup);
    m_ocrButton->setMenu(m_ocrMenu);
    bar->addWidget(m_ocrButton);
    bar->addSeparator();
    bar->addAction(m_zoomOut);
    iconOnly(m_zoomOut);
    m_zoomButton = new QToolButton(bar);
    m_zoomButton->setText(QStringLiteral("100 %"));
    m_zoomButton->setPopupMode(QToolButton::InstantPopup);
    auto* zoomMenu = new QMenu(m_zoomButton);
    zoomMenu->addAction(m_fitWidth);
    zoomMenu->addAction(m_fitPage);
    zoomMenu->addSeparator();
    for (int percent : { 50, 75, 100, 150, 200, 300, 400 })
    {
        zoomMenu->addAction(QStringLiteral("%1 %").arg(percent), this, [this, percent] { m_view->setZoom(percent / 100.0); });
    }
    m_zoomButton->setMenu(zoomMenu);
    bar->addWidget(m_zoomButton);
    bar->addAction(m_zoomIn);
    iconOnly(m_zoomIn);

    // The language at the right end of the tool bar.
    auto* spacer = new QWidget(bar);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    bar->addWidget(spacer);
    m_languageButton = new QToolButton(bar);
    m_languageButton->setObjectName(QStringLiteral("languageButton"));
    m_languageButton->setPopupMode(QToolButton::InstantPopup);
    auto* languageMenu = new QMenu(m_languageButton);
    languageMenu->addAction(m_english);
    languageMenu->addAction(m_german);
    m_languageButton->setMenu(languageMenu);
    bar->addWidget(m_languageButton);

    retranslate();
}

/// Text, text on the tool bar and tooltip with the first shortcut.
static void setActionTexts(QAction* action, const QString& text, const QString& iconText = QString(),
                           const QString& tip = QString())
{
    action->setText(text);
    action->setIconText(iconText.isEmpty() ? QString(text).remove(QLatin1Char('&')).remove(QStringLiteral(" …"))
                                           : iconText);
    const QString plain = tip.isEmpty() ? QString(text).remove(QLatin1Char('&')) : tip;
    const QKeySequence shortcut = action->shortcut();
    action->setToolTip(shortcut.isEmpty() ? plain
                                          : QStringLiteral("%1 (%2)").arg(plain, shortcut.toString(QKeySequence::NativeText)));
}

void MainWindow::retranslate()
{
    setActionTexts(m_open, tr("&Open …"), tr("Open"));
    setActionTexts(m_insert, tr("&Insert pages from PDF …"), tr("Insert pages"));
    setActionTexts(m_saveAction, tr("&Save"));
    setActionTexts(m_saveAs, tr("Save &as …"), tr("Save as"));
    setActionTexts(m_saveSearchable, tr("Save as searchable PDF …"), tr("Searchable PDF"),
                   tr("Save as searchable PDF: recognize the text of scanned pages (OCR)"));
    setActionTexts(m_ocrAll, tr("Recognize text: &all pages …"));
    setActionTexts(m_ocrCurrent, tr("Recognize text: &current page …"));
    setActionTexts(m_ocrChosen, tr("Recognize text: c&hoose pages …"));
    setActionTexts(m_closeDocument, tr("C&lose"), QString(), tr("Close the document without saving"));
    setActionTexts(m_quit, tr("E&xit"));
    setActionTexts(m_undo, tr("&Undo"));
    setActionTexts(m_redo, tr("&Redo"));
    setActionTexts(m_cutPages, tr("Cu&t pages"));
    setActionTexts(m_copyPages, tr("&Copy pages"));
    setActionTexts(m_pastePages, tr("&Paste pages"), QString(), tr("Paste the copied pages after the current page"));
    setActionTexts(m_selectAll, tr("Select all pa&ges"));
    m_objects->setText(tr("Edit &objects"));
    m_objects->setIconText(tr("Objects"));
    m_insertText->setText(tr("Insert te&xt"));
    m_objects->setToolTip(tr("Objects: select, move, order and delete texts, drawings and pictures of the page. Esc ends the tool.\n"
                             "Double-click a text to change it.\n"
                             "Deleting is not redacting: to remove content for sure, use Redact."));
    m_anonymize->setText(tr("R&edact"));
    m_anonymize->setIconText(tr("Redact"));
    m_anonymize->setToolTip(tr("Redact: draw white rectangles. Esc ends the tool."));
    m_anonymize->setStatusTip(tr("Drag with the left mouse button over the areas to remove."));
    setActionTexts(m_removeMask, tr("Remove selected redaction"));
    setActionTexts(m_rotateLeft, tr("Rotate pages le&ft"));
    setActionTexts(m_rotateRight, tr("Rotate pages rig&ht"));
    setActionTexts(m_duplicate, tr("&Duplicate pages"));
    setActionTexts(m_delete, tr("De&lete pages …"), QString(), tr("Delete pages (Del in the page list)"));
    setActionTexts(m_zoomIn, tr("Zoom &in"));
    setActionTexts(m_zoomOut, tr("Zoom &out"));
    setActionTexts(m_zoom100, tr("&100 %"));
    setActionTexts(m_fitWidth, tr("Fit &width"));
    setActionTexts(m_fitPage, tr("Fit &page"));
    setActionTexts(m_about, tr("&About PDF Ninja"));
    m_fileMenu->setTitle(tr("&File"));
    m_editMenu->setTitle(tr("&Edit"));
    m_viewMenu->setTitle(tr("&View"));
    m_helpMenu->setTitle(tr("&Help"));
    m_languageMenu->setTitle(tr("&Language"));
    m_toolBar->setWindowTitle(tr("Tools"));
    m_ocrButton->setText(tr("OCR"));
    m_ocrButton->setToolTip(tr("Text recognition (OCR): all pages, the current page or chosen pages"));
    m_ocrButton->setAccessibleName(tr("Text recognition (OCR)"));
    m_zoomButton->setToolTip(tr("Zoom"));
    m_zoomButton->setAccessibleName(tr("Zoom"));
    const bool german = currentUiLanguage() == UiLanguage::German;
    (german ? m_german : m_english)->setChecked(true);
    m_languageButton->setText(german ? QStringLiteral("DE") : QStringLiteral("EN"));
    m_languageButton->setToolTip(tr("Language of the user interface"));
    m_languageButton->setAccessibleName(tr("Language of the user interface"));
    updateActions();
    updateStatus();
}

void MainWindow::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::LanguageChange && m_fileMenu)
    {
        retranslate();
    }
    QMainWindow::changeEvent(event);
}

void MainWindow::updateActions()
{
    const bool hasDocument = m_document.pageCount() > 0;
    const bool hasSelection = hasDocument && !m_thumbnails->selectedUids().empty();
    m_insert->setEnabled(hasDocument && !m_busy);
    m_saveAction->setEnabled(hasDocument && !m_busy);
    m_saveAs->setEnabled(hasDocument && !m_busy);
    m_saveSearchable->setEnabled(hasDocument && !m_busy);
    m_open->setEnabled(!m_busy);
    m_closeDocument->setEnabled(hasDocument && !m_busy);
    for (QAction* a : { m_ocrAll, m_ocrCurrent, m_ocrChosen })
    {
        a->setEnabled(hasDocument && !m_busy);
    }
    m_ocrButton->setEnabled(hasDocument && !m_busy);
    m_selectAll->setEnabled(hasDocument && !m_busy);
    m_copyPages->setEnabled(hasSelection && !m_busy);
    m_cutPages->setEnabled(hasSelection && !m_busy);
    m_pastePages->setEnabled(hasDocument && !m_pageClipboard.empty() && !m_busy);
    m_undo->setEnabled(m_document.canUndo() && !m_busy);
    m_redo->setEnabled(m_document.canRedo() && !m_busy);
    // Short texts in menu and tool bar; the step that would be undone is shown in the tooltip.
    m_undo->setToolTip(m_document.canUndo() ? tr("Undo: %1 (Ctrl+Z)").arg(m_document.undoText()) : tr("Undo (Ctrl+Z)"));
    m_redo->setToolTip(m_document.canRedo() ? tr("Redo: %1 (Ctrl+Y)").arg(m_document.redoText()) : tr("Redo (Ctrl+Y)"));
    m_anonymize->setEnabled(hasDocument && !m_busy);
    m_objects->setEnabled(hasDocument && !m_busy);
    m_insertText->setEnabled(hasDocument && !m_busy);
    m_removeMask->setEnabled(m_view->selectedMask() != 0 && !m_busy);
    for (QAction* a : { m_rotateLeft, m_rotateRight, m_duplicate, m_delete })
    {
        a->setEnabled(hasSelection && !m_busy);
    }
    for (QAction* a : { m_zoomIn, m_zoomOut, m_zoom100, m_fitWidth, m_fitPage })
    {
        a->setEnabled(hasDocument);
    }
}

void MainWindow::updateStatus()
{
    const int count = m_document.pageCount();
    const int row = m_document.indexOf(m_view->page());
    m_statusPage->setText(count ? tr("Page %1 of %2").arg(row + 1).arg(count) : QString());
    const int masks = m_document.maskCount();
    if (!count)
    {
        m_statusMasks->clear();
        m_statusMasks->setStyleSheet(QString());
    }
    else if (masks)
    {
        m_statusMasks->setStyleSheet(QStringLiteral("color: %1;").arg(accentColor().name()));
        m_statusMasks->setText(plural(masks, tr("1 redaction – applied permanently when saved"),
                                        tr("%1 redactions – applied permanently when saved")));
    }
    else
    {
        m_statusMasks->setStyleSheet(QString());
        m_statusMasks->setText(tr("No redactions"));
    }
    if (const int edited = m_document.editedPageCount())
    {
        m_statusMasks->setText(m_statusMasks->text() + QStringLiteral(" · ") +
                               plural(edited, tr("1 page edited"), tr("%1 pages edited")));
    }
}

void MainWindow::updateTitle()
{
    const QString name = m_currentPath.isEmpty() ? QString() : QFileInfo(m_currentPath).fileName();
    setWindowTitle(name.isEmpty() ? QStringLiteral("PDF Ninja[*]") : QStringLiteral("PDF Ninja – %1[*]").arg(name));
    setWindowModified(m_document.isModified());
}

void MainWindow::setObjectToolActive(bool active)
{
    if (!active && !finishTextEditing())
    {
        const QSignalBlocker blocker(m_objects);
        m_objects->setChecked(true);
        return;
    }
    if (active)
    {
        m_anonymize->setChecked(false);
        m_view->setFocus();
        statusBar()->showMessage(tr("Click an object, drag it or use the arrow keys. Del deletes it, the right mouse button shows more. "
                                    "Alt+click: the object below."), 10000);
    }
    m_view->setEditActive(active);   // after the hint: it may say that this page cannot be edited
}

void MainWindow::insertText()
{
    m_objects->setChecked(true);
    m_view->setFocus();
    m_view->startNewText();
}

void MainWindow::addNewText(const AddedText& place)
{
    AddedText start = place;
    start.family = m_lastText.family;
    start.bold = m_lastText.bold;
    start.italic = m_lastText.italic;
    start.colour = m_lastText.colour;
    NewTextDialog dialog(start, this);
    const PageUid page = m_view->page();
    while (true)
    {
        if (dialog.exec() != QDialog::Accepted)
        {
            return;
        }
        const AddedText text = dialog.result();
        m_lastText = text;
        QString error;
        if (m_document.addText(page, text, &error))
        {
            break;
        }
        // The dialog comes back with what was typed.
        QMessageBox::warning(this, tr("Insert text"), error.isEmpty() ? tr("The text was not inserted.") : error);
    }
    m_view->selectLastElement();
    statusBar()->showMessage(tr("Text inserted. Drag it to move it, double-click a line to change it, Del deletes it."), 10000);
}

void MainWindow::setToolActive(bool active)
{
    if (active && !finishTextEditing())
    {
        const QSignalBlocker blocker(m_anonymize);
        m_anonymize->setChecked(false);
        return;
    }
    if (active)
    {
        m_objects->setChecked(false);
    }
    m_view->setToolActive(active);
    if (active)
    {
        m_view->setFocus();
        statusBar()->showMessage(tr("Draw a rectangle with the left mouse button. Esc ends the tool."), 6000);
    }
}

// ---- files ----

static QString askPassword(QWidget* parent, const QString& fileName, QString* password)
{
    bool ok = false;
    *password = QInputDialog::getText(parent, QObject::tr("Password required"),
                                      QObject::tr("\"%1\" is protected. Password:").arg(fileName), QLineEdit::Password,
                                      QString(), &ok);
    return ok ? QStringLiteral("ok") : QString();
}

bool MainWindow::loadIntoDocument(const QString& path, bool replace, int insertRow, std::vector<PageUid>* inserted,
                                  QString* error)
{
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const QString fileName = QFileInfo(path).fileName();
    LoadResult result = loadPdfFile(path, [this, fileName](QString* password)
                                    {
                                        QApplication::restoreOverrideCursor();
                                        const bool ok = !askPassword(this, fileName, password).isEmpty();
                                        QApplication::setOverrideCursor(Qt::WaitCursor);
                                        return ok;
                                    });
    QApplication::restoreOverrideCursor();

    if (result.status == LoadResult::Status::Cancelled)
    {
        return false;
    }
    if (result.status != LoadResult::Status::Ok)
    {
        if (error)
        {
            *error = result.errorMessage;
        }
        else
        {
            QMessageBox::critical(this, tr("Cannot open file"),
                                  tr("\"%1\" could not be opened.\n\n%2").arg(fileName, result.errorMessage));
        }
        return false;
    }
    const bool encrypted = result.source.encrypted;
    const QString revision = result.source.revision;
    const SourceId id = m_document.addSource(std::move(result.source));
    if (replace)
    {
        m_currentRevision = revision;
        m_renderer.clear();
        m_document.resetToSource(id);
        m_renderer.setSources(m_document.sources());
        m_thumbnails->setCurrentUid(m_document.pages().front().uid);
    }
    else
    {
        m_renderer.setSources(m_document.sources());
        std::vector<PageUid> uids = m_document.insertSourcePages(id, insertRow);
        if (inserted)
        {
            *inserted = uids;
        }
        m_thumbnails->selectUids(uids, uids.empty() ? 0 : uids.front());
    }
    if (encrypted)
    {
        QMessageBox::information(this, tr("Encrypted file"),
                                 tr("\"%1\" is encrypted. You can view and edit its pages, but encrypted files cannot "
                                    "be saved in this version.").arg(fileName));
    }
    return true;
}

bool MainWindow::openFile(const QString& path)
{
    if (!maybeSave())
    {
        return false;
    }
    if (!loadIntoDocument(path, true, 0, nullptr))
    {
        return false;
    }
    m_currentPath = QFileInfo(path).absoluteFilePath();
    rememberOriginal(m_currentPath);
    m_anonymize->setChecked(false);
    m_objects->setChecked(false);
    m_view->setZoomMode(PageView::ZoomMode::FitWidth);
    updateTitle();
    updateActions();
    updateStatus();
    return true;
}

void MainWindow::openWithDialog()
{
    if (!maybeSave())
    {
        return;
    }
    const QString start = m_currentPath.isEmpty() ? QString() : QFileInfo(m_currentPath).absolutePath();
    const QString path = QFileDialog::getOpenFileName(this, tr("Open PDF"), start, tr("PDF files (*.pdf)"));
    if (!path.isEmpty())
    {
        openFile(path);
    }
}

void MainWindow::insertFiles(const QStringList& paths, int row)
{
    std::vector<PageUid> all;
    for (const QString& path : paths)
    {
        std::vector<PageUid> inserted;
        if (loadIntoDocument(path, false, row, &inserted))
        {
            rememberOriginal(QFileInfo(path).absoluteFilePath());
            row += int(inserted.size());
            all.insert(all.end(), inserted.begin(), inserted.end());
        }
    }
    if (!all.empty())
    {
        m_thumbnails->selectUids(all, all.front());
        statusBar()->showMessage(plural(int(all.size()), tr("1 page inserted."), tr("%1 pages inserted.")), 5000);
    }
}

void MainWindow::insertWithDialog()
{
    const QString start = m_currentPath.isEmpty() ? QString() : QFileInfo(m_currentPath).absolutePath();
    const QStringList paths = QFileDialog::getOpenFileNames(this, tr("Insert pages from PDF"), start, tr("PDF files (*.pdf)"));
    if (!paths.isEmpty())
    {
        insertFiles(paths, m_thumbnails->insertionRowAfterSelection());
    }
}

void MainWindow::rememberOriginal(const QString& path)
{
    // Every file the user opened or inserted stays protected for the whole session, also after its pages were deleted
    // (review finding A1-C3). The one exception is the file of the current document: Save writes over it (owner's
    // decision of 2026-12-16), see exportOnce().
    if (!m_originals.contains(path))
    {
        m_originals << path;
    }
}

QString MainWindow::suggestedName() const
{
    // The name of the document itself: saving under it replaces the file (owner's decision of 2026-12-16); exportOnce()
    // asks before an existing file is replaced.
    return m_currentPath;
}

bool MainWindow::finishTextEditing()
{
    QString error;
    if (m_view->finishTextEditing(&error))
    {
        return true;
    }
    QMessageBox::warning(this, tr("Change text"), error);
    return false;
}

bool MainWindow::maybeSave()
{
    // A line that is typed but not finished with Return counts as a change.
    if (!finishTextEditing())
    {
        return false;
    }
    if (!m_document.isModified() || m_document.pageCount() == 0)
    {
        return true;
    }
    const auto answer = QMessageBox::warning(this, tr("Unsaved changes"),
                                             tr("The document has unsaved changes. Save them?"),
                                             QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Save)
    {
        return save(false);
    }
    return answer == QMessageBox::Discard;
}

QSet<int> parsePageList(const QString& text, int pageCount)
{
    QSet<int> pages;
    QString normalized = text;
    normalized.replace(QChar(0x2013), QLatin1Char('-')).replace(QLatin1Char(';'), QLatin1Char(','));
    for (const QString& rawPart : normalized.split(QLatin1Char(',')))
    {
        const QString part = rawPart.trimmed();
        if (part.isEmpty() || part == QLatin1String("-"))
        {
            return {};   // nothing between two commas; a dash alone must not mean all pages (review RC3 A5-M1)
        }
        const qsizetype dash = part.indexOf(QLatin1Char('-'));
        bool okFirst = true, okLast = true;
        int first = 0, last = 0;
        if (dash < 0)
        {
            first = last = part.toInt(&okFirst);
        }
        else
        {
            const QString from = part.left(dash).trimmed();
            const QString to = part.mid(dash + 1).trimmed();
            first = from.isEmpty() ? 1 : from.toInt(&okFirst);
            last = to.isEmpty() ? pageCount : to.toInt(&okLast);
        }
        if (!okFirst || !okLast || first < 1 || last > pageCount || first > last)
        {
            return {};
        }
        for (int page = first; page <= last; ++page)
        {
            pages.insert(page - 1);
        }
    }
    return pages;
}

void MainWindow::startOcr(OcrScope scope)
{
    m_ocrScope = scope;
    save(true, true);
}

/// Scroll area for a panel of wrapped texts. QScrollArea measures such a panel at the width it had before the resize and
/// keeps a scroll bar that is not needed any more; a second look after a change of its size or its texts removes it.
class OptionsArea : public QScrollArea
{
public:
    using QScrollArea::QScrollArea;

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QScrollArea::resizeEvent(event);
        showBarWhenNeeded();
    }

    bool event(QEvent* event) override
    {
        const bool handled = QScrollArea::event(event);
        if (event->type() == QEvent::LayoutRequest)
        {
            showBarWhenNeeded();
        }
        return handled;
    }

private:
    void showBarWhenNeeded()
    {
        const bool fits = widget() && widget()->heightForWidth(maximumViewportSize().width()) <= maximumViewportSize().height();
        setVerticalScrollBarPolicy(fits ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
    }
};

bool MainWindow::askOcrSettings(OcrScope scope)
{
    if (!m_testHooks.saveTarget.isEmpty())
    {
        m_ocrSettings = m_testHooks.ocrSettings.value_or(OcrSettings());
        return true;
    }
    const std::unique_ptr<QDialog> dialog(createOcrDialog(scope));
    return dialog->exec() == QDialog::Accepted;
}

QDialog* MainWindow::createOcrDialog(OcrScope scope)
{
    auto* dialog = new QDialog(this);
    dialog->setWindowTitle(tr("Save as searchable PDF"));
    // The options scroll when the screen is too low for them (200 % scaling); the buttons below always stay in view
    // (review RC3 A5-M2).
    auto* dialogLayout = new QVBoxLayout(dialog);
    auto* scroll = new OptionsArea(dialog);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setFocusPolicy(Qt::NoFocus);
    auto* panel = new QWidget(scroll);
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    const auto addText = [&](const QString& text, int indent)
    {
        auto* label = new QLabel(text, panel);
        label->setWordWrap(true);
        label->setContentsMargins(indent, 0, 0, 0);
        layout->addWidget(label);
        return label;
    };
    const auto addHeading = [&](const QString& text)
    {
        auto* label = new QLabel(QStringLiteral("<b>%1</b>").arg(text.toHtmlEscaped()), panel);
        layout->addWidget(label);
    };
    addText(tr("PDF Ninja adds an invisible text layer to the scanned pages. Recognition runs on this computer; "
               "nothing is sent anywhere."), 0);
    layout->addSpacing(8);

    addHeading(tr("Pages"));
    const int pageCount = m_document.pageCount();
    const int current = std::max(0, m_document.indexOf(m_view->page()));
    auto* allPages = new QRadioButton(tr("&All pages"), panel);
    auto* currentPage = new QRadioButton(tr("C&urrent page (%1)").arg(current + 1), panel);
    auto* chosenPages = new QRadioButton(tr("&Pages:"), panel);
    auto* pageList = new QLineEdit(panel);
    pageList->setObjectName(QStringLiteral("ocrPageList"));
    pageList->setPlaceholderText(tr("e.g. 1-3, 5"));
    pageList->setAccessibleName(tr("Page numbers"));
    auto* pageError = new QLabel(panel);
    pageError->setWordWrap(true);
    pageError->setStyleSheet(QStringLiteral("color: %1;").arg(accentColor().name()));
    QSizePolicy keepsItsPlace = pageError->sizePolicy();
    keepsItsPlace.setRetainSizeWhenHidden(true);   // the options below do not jump while a page list is typed
    pageError->setSizePolicy(keepsItsPlace);
    auto* scopeGroup = new QButtonGroup(dialog);
    for (QRadioButton* b : { allPages, currentPage, chosenPages })
    {
        scopeGroup->addButton(b);
    }
    layout->addWidget(allPages);
    layout->addWidget(currentPage);
    auto* chosenRow = new QHBoxLayout;
    chosenRow->addWidget(chosenPages);
    chosenRow->addWidget(pageList, 1);
    layout->addLayout(chosenRow);
    layout->addWidget(pageError);
    const int indent = allPages->sizeHint().height() + 4;
    addText(tr("Pages that are not chosen are saved as they are."), indent);
    (scope == OcrScope::CurrentPage ? currentPage : scope == OcrScope::ChosenPages ? chosenPages : allPages)->setChecked(true);
    if (scope == OcrScope::ChosenPages)
    {
        pageList->setText(QString::number(current + 1));
        pageList->selectAll();
    }
    layout->addSpacing(10);

    addHeading(tr("Recognition"));
    auto* science = new QRadioButton(tr("Science && &Technology (recommended for chemistry)"), panel);
    auto* standard = new QRadioButton(tr("&Standard"), panel);
    layout->addWidget(science);
    addText(tr("German and English text with chemical formulas, ionic charges, reaction and equilibrium arrows, Greek "
               "letters, operators and units, for example H₂SO₄, SO₄²⁻, Fe³⁺, →, ⇌, Δ, ≤, 10⁻² mol/L. Takes longer. "
               "Characters are written as recognized on the page; nothing is corrected or completed. Structural "
               "formulas and diagrams are not recognized."), indent);
    layout->addSpacing(6);
    layout->addWidget(standard);
    addText(tr("Printed German and English text. Fastest. The recognizer of PDF Ninja 1.1."), indent);
    auto* group = new QButtonGroup(dialog);
    group->addButton(standard);
    group->addButton(science);
    (m_ocrSettings.profile == OcrProfile::Science ? science : standard)->setChecked(true);
    layout->addSpacing(10);
    auto* replace = new QCheckBox(tr("&Recognize again pages that PDF Ninja already made searchable"), panel);
    replace->setChecked(m_ocrSettings.replaceOwnLayers);
    layout->addWidget(replace);
    addText(tr("Replaces the text layer PDF Ninja added earlier, for example to apply another profile to a file saved "
               "as searchable before. Without this, such pages keep their text layer."), indent);
    layout->addSpacing(6);
    addText(tr("Check the recognized text before passing the file on."), 0);
    layout->addStretch(1);
    scroll->setWidget(panel);
    dialogLayout->addWidget(scroll, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    QPushButton* ok = buttons->button(QDialogButtonBox::Ok);
    ok->setText(tr("Continue …"));
    const auto validate = [=]
    {
        const bool invalid = chosenPages->isChecked() && parsePageList(pageList->text(), pageCount).isEmpty();
        pageError->setText(invalid ? tr("Enter page numbers from 1 to %1, for example 1-3, 5.").arg(pageCount) : QString());
        pageError->setVisible(invalid);
        ok->setEnabled(!invalid);
    };
    connect(pageList, &QLineEdit::textChanged, dialog, validate);
    connect(pageList, &QLineEdit::textEdited, dialog, [chosenPages] { chosenPages->setChecked(true); });
    connect(scopeGroup, &QButtonGroup::buttonToggled, dialog, validate);
    validate();
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(dialog, &QDialog::accepted, this, [=, this]
    {
        m_ocrSettings.profile = science->isChecked() ? OcrProfile::Science : OcrProfile::Standard;
        m_ocrSettings.replaceOwnLayers = replace->isChecked();
        if (allPages->isChecked())
        {
            m_ocrSettings.pages.reset();
        }
        else if (currentPage->isChecked())
        {
            m_ocrSettings.pages = QSet<int>{ current };
        }
        else
        {
            m_ocrSettings.pages = parsePageList(pageList->text(), pageCount);
        }
    });
    dialogLayout->addWidget(buttons);

    // As high as the options need, but with its title bar inside the usable part of the screen.
    const QScreen* display = screen();
    const QSize usable = (display ? display->availableGeometry().size() : QSize(960, 516)) -
                         QSize(16, std::max(frameGeometry().height() - geometry().height(),
                                            style()->pixelMetric(QStyle::PM_TitleBarHeight)) + 16);
    for (QWidget* widget : dialog->findChildren<QWidget*>())
    {
        widget->ensurePolished();   // the final fonts, before anything is measured
    }
    layout->invalidate();
    layout->activate();
    const QMargins margins = dialogLayout->contentsMargins();
    const int aroundPanel = margins.left() + margins.right() + style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    const int needed = std::max(540, layout->minimumSize().width() + aroundPanel);
    const int width = std::min(needed, usable.width());
    scroll->setHorizontalScrollBarPolicy(needed > width ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
    const int panelHeight = std::max(layout->heightForWidth(width - aroundPanel), layout->minimumSize().height());
    const int wanted = panelHeight + dialogLayout->spacing() + buttons->sizeHint().height() + margins.top() + margins.bottom();
    dialog->setMinimumWidth(width);
    dialog->resize(width, std::min(wanted, usable.height()));
    if (scope == OcrScope::ChosenPages)
    {
        pageList->setFocus();
    }
    return dialog;
}

bool MainWindow::save(bool askForName, bool searchable, const QList<int>& ocrForcePages)
{
    if (!finishTextEditing())
    {
        return false;
    }
    m_lastExports.clear();
    m_lastOffered.clear();
    const OcrScope scope = std::exchange(m_ocrScope, OcrScope::AllPages);
    if (searchable && (m_document.pageCount() == 0 || m_busy || !askOcrSettings(scope)))
    {
        return false;
    }
    bool reloaded = false;
    if (!exportOnce(askForName, searchable, ocrForcePages, &reloaded))
    {
        return false;
    }
    // Scan pages that OCR left out because of their own text are reported, and can be recognized on request (review
    // finding M2). Only when the saved file is the current document, so the page numbers are those of the file.
    const ExportResult& result = m_lastExports.constLast();
    if (searchable && reloaded && !result.statistics.ocrSkipped.isEmpty())
    {
        offerSkippedOcrPages(result.statistics.ocrSkipped);
    }
    return true;
}

void MainWindow::offerSkippedOcrPages(const QList<OcrSkippedPage>& skipped)
{
    m_lastOffered = skipped;
    constexpr int shown = 12;
    QStringList lines;
    QList<int> pages;
    for (const OcrSkippedPage& page : skipped)
    {
        pages << page.page;
        if (lines.size() < shown)
        {
            lines << (page.visibleCharacters >= 40
                          ? tr("Page %1: %2 characters of visible text").arg(page.page + 1).arg(page.visibleCharacters)
                          : tr("Page %1: %2 characters of invisible text, for example from another OCR program")
                                .arg(page.page + 1).arg(page.invisibleCharacters));
        }
    }
    if (skipped.size() > shown)
    {
        lines << tr("… and %1 more pages").arg(skipped.size() - shown);
    }
    bool recognize = false;
    if (m_testHooks.recognizeSkippedPages)
    {
        recognize = *m_testHooks.recognizeSkippedPages;
    }
    else
    {
        QMessageBox box(QMessageBox::Information, tr("Some pages were not recognized"),
                        tr("OCR left out these pages. They contain images, but also 40 or more characters of text, so "
                           "they may already be searchable:\n\n%1\n\nIf that text covers only part of a page – a header, "
                           "a stamp, a page number – the scanned text on the rest of the page is not searchable yet. "
                           "Recognize these pages too? Words over the existing text are not added a second time, and "
                           "\"%2\" is saved again.")
                            .arg(lines.join(QLatin1Char('\n')), QFileInfo(m_currentPath).fileName()),
                        QMessageBox::Close, this);
        QPushButton* yes = box.addButton(tr("Recognize these pages too"), QMessageBox::AcceptRole);
        box.setDefaultButton(QMessageBox::Close);
        box.exec();
        recognize = box.clickedButton() == yes;
    }
    if (recognize)
    {
        exportOnce(false, true, pages, nullptr);
    }
}

bool MainWindow::exportOnce(bool askForName, bool searchable, const QList<int>& ocrForcePages, bool* reloaded)
{
    if (m_document.pageCount() == 0 || m_busy)
    {
        return false;
    }
    m_anonymize->setChecked(false);
    m_objects->setChecked(false);
    const ExportJob job = ExportJob::fromModel(m_document);
    const ExportAnalysis analysis = analyzeExport(job);
    if (!analysis.blocking.isEmpty())
    {
        QMessageBox::warning(this, tr("Cannot save"), analysis.blocking.join(QStringLiteral("\n\n")));
        return false;
    }

    // Target: Save (Ctrl+S) writes over the file of the current document without a dialog; Save as asks, with the
    // document's own name suggested (owner's decision of 2026-12-16). The file is replaced in one step after the new
    // file was written and checked, so an error leaves it unchanged.
    QString target;
    QString absolute;
    bool replacingCurrent = false;
    QStringList protectedFiles;
    bool targetExisted = false;
    QString targetIdentity;
    QString targetRevision;
    const bool withDialog = askForName || m_currentPath.isEmpty();
    while (true)
    {
        if (!withDialog)
        {
            target = m_currentPath;
        }
        else
        {
            // The dialog of the system does not ask about an existing file: its answer would not say which version of
            // the file was meant (review of 2027-01-02, A2). The question follows below.
            target = !m_testHooks.saveTarget.isEmpty()
                         ? m_testHooks.saveTarget
                         : QFileDialog::getSaveFileName(this, searchable ? tr("Save as searchable PDF") : tr("Save as"),
                                                        target.isEmpty() ? suggestedName() : target, tr("PDF files (*.pdf)"),
                                                        nullptr, QFileDialog::DontConfirmOverwrite);
            if (target.isEmpty())
            {
                return false;
            }
            if (QFileInfo(target).suffix().compare(QLatin1String("pdf"), Qt::CaseInsensitive) != 0)
            {
                target += QStringLiteral(".pdf");
            }
        }
        // Every other file opened or inserted in this session stays protected (review finding A1-C3).
        absolute = QFileInfo(target).absoluteFilePath();
        replacingCurrent = !m_currentPath.isEmpty() && isSameFile(m_currentPath, absolute);
        protectedFiles.clear();
        QStringList candidates = m_originals;
        for (const auto& [id, source] : m_document.sources())
        {
            candidates << source.filePath;
        }
        for (const QString& path : std::as_const(candidates))
        {
            if (m_currentPath.isEmpty() || !isSameFile(path, m_currentPath))
            {
                protectedFiles << path;
            }
        }
        for (const QString& path : std::as_const(protectedFiles))
        {
            if (isSameFile(path, absolute))
            {
                QMessageBox::warning(this, tr("Original is kept"),
                                     tr("\"%1\" was opened or inserted in this session and is not overwritten. Only the file "
                                        "of the current document can be replaced. Please choose another name.")
                                         .arg(QFileInfo(absolute).fileName()));
                return false;
            }
        }
        // The state of the target the user decides about, taken before the question: absent, or this file with this
        // content. Whatever else is there when the new file is ready is not replaced.
        targetExisted = QFileInfo::exists(target);
        targetIdentity = targetExisted ? fileIdentity(target) : QString();
        targetRevision.clear();
        if (targetExisted)
        {
            // The document's own file: the bytes it was read from, so a version another program wrote since then is not
            // overwritten (review of 2027-01-01, A1-H1). Another file chosen in Save as: what it holds now.
            QApplication::setOverrideCursor(Qt::WaitCursor);
            targetRevision = replacingCurrent ? m_currentRevision : fileRevision(target);
            QApplication::restoreOverrideCursor();
            if (targetRevision.isEmpty())
            {
                QMessageBox::warning(this, tr("Cannot save"),
                                     tr("\"%1\" cannot be read, so it cannot be compared with what is replaced (it may be "
                                        "open in another program). It was not changed. Please choose another name.")
                                         .arg(QFileInfo(absolute).fileName()));
                return false;
            }
        }
        if (!withDialog || !targetExisted)
        {
            break;
        }
        if (!m_testHooks.saveTarget.isEmpty())
        {
            if (m_testHooks.replaceFile && !m_testHooks.replaceFile())
            {
                return false;
            }
            break;
        }
        if (QMessageBox::question(this, tr("Replace file?"), tr("\"%1\" already exists. Replace it?").arg(QFileInfo(target).fileName()),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes)
        {
            break;
        }
    }

    // No information dialog before saving (owner's decision of 2026-12-03): only problems that block saving are
    // reported (above) and errors after it. Graphics shared with unmasked pages are accepted: what is visible on those
    // pages stays as shown in the view.
    ExportOptions options;
    options.searchable = searchable;
    options.ocrForcePages = ocrForcePages;
    options.ocr = m_ocrSettings;
    // The second save for pages left out because of their own text keeps the layers written by the first one.
    options.ocr.replaceOwnLayers = m_ocrSettings.replaceOwnLayers && ocrForcePages.isEmpty();
    if (!ocrForcePages.isEmpty())
    {
        options.ocr.pages.reset();
    }
    options.acceptSharedResources = true;
    // Only the target the user confirmed may be replaced: it existed then and is still the same file with the same
    // content (checked again right before the move); a file that appears later is not overwritten.
    options.allowOverwrite = targetExisted;
    options.confirmedTargetIdentity = targetIdentity;
    options.confirmedTargetRevision = targetRevision;
    options.protectedPaths = protectedFiles;
    if (replacingCurrent)
    {
        options.replaceableOutput = m_currentPath;
    }

    auto cancel = std::make_shared<std::atomic_bool>(false);
    QProgressDialog progress(tr("Saving …"), tr("Cancel"), 0, 0, this);
    QPointer<QProgressDialog> commitPointer(&progress);
    options.commitStarted = [commitPointer]
    {
        QMetaObject::invokeMethod(qApp, [commitPointer]
                                  {
                                      if (commitPointer)
                                      {
                                          commitPointer->setCancelButton(nullptr);
                                          commitPointer->setLabelText(tr("Moving the file into place …"));
                                      }
                                  }, Qt::QueuedConnection);
    };
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(300);
    progress.setAutoClose(false);
    progress.setAutoReset(false);
    connect(&progress, &QProgressDialog::canceled, this, [cancel] { cancel->store(true); });
    QPointer<QProgressDialog> progressPointer(&progress);
    auto report = [progressPointer](int done, int total, const QString& text)
    {
        QMetaObject::invokeMethod(qApp, [progressPointer, done, total, text]
                                  {
                                      if (progressPointer)
                                      {
                                          progressPointer->setMaximum(total);
                                          progressPointer->setValue(done);
                                          progressPointer->setLabelText(text);
                                      }
                                  }, Qt::QueuedConnection);
    };

    m_busy = true;
    updateActions();
    QFutureWatcher<ExportResult> watcher;
    QEventLoop loop;
    connect(&watcher, &QFutureWatcher<ExportResult>::finished, &loop, &QEventLoop::quit);
    watcher.setFuture(QtConcurrent::run([job, target, options, report, cancel] { return exportPdf(job, target, options, report, cancel.get()); }));
    progress.show();
    loop.exec();
    const ExportResult result = watcher.result();
    m_lastExports.append(result);
    progress.close();
    m_busy = false;
    updateActions();

    if (!result.ok && result.targetChanged && replacingCurrent)
    {
        // Another program wrote a newer version of the document's file, or replaced it. It is kept; the work can be
        // saved under another name (review of 2027-01-01, A1-H1).
        QMessageBox box(QMessageBox::Warning, tr("File was changed"),
                        tr("\"%1\" no longer holds what was opened here: another program changed, replaced or removed "
                           "it. It is not overwritten, so that the other version is kept. Your work is unchanged; you "
                           "can save it under another name.").arg(QFileInfo(absolute).fileName()),
                        QMessageBox::Cancel, this);
        QPushButton* saveAs = box.addButton(tr("Save as …"), QMessageBox::AcceptRole);
        box.setDefaultButton(saveAs);
        box.exec();
        return box.clickedButton() == saveAs && exportOnce(true, searchable, ocrForcePages, reloaded);
    }
    if (!result.ok)
    {
        if (!result.cancelled)
        {
            QMessageBox::critical(this, tr("Saving failed"),
                                  tr("The file was not saved. The original and your work are unchanged.\n\n%1").arg(result.error));
        }
        else
        {
            statusBar()->showMessage(tr("Saving cancelled – nothing was written."), 6000);
        }
        return false;
    }

    // The saved file becomes the current document; the history starts again (removed content cannot be restored
    // into the new file).
    const int row = std::max(0, m_document.indexOf(m_view->page()));
    QString reloadError;
    bool shown = false;
    for (int attempt = 0; attempt < 3 && !shown; ++attempt)
    {
        if (attempt > 0)
        {
            QThread::msleep(300);   // a virus scanner or a sync program can hold a new file for a moment
        }
        shown = !m_testHooks.failReloadAfterSave && loadIntoDocument(target, true, 0, nullptr, &reloadError);
    }
    if (!shown)
    {
        // The file is written and checked, but the window cannot show it. Going on with the old pages would offer
        // undo, the clipboard and masks for content that is no longer in the file (review of 2027-01-01, A1-M1), so
        // the document is closed; nothing is lost, the work is in the saved file.
        discardDocument();
        QMessageBox::warning(this, tr("Saved, but not shown"),
                             tr("\"%1\" was saved, but it could not be read again, so the document was closed. Please "
                                "open the file again.\n\n%2").arg(QFileInfo(target).fileName(), reloadError));
        return true;
    }
    m_currentPath = QFileInfo(target).absoluteFilePath();
    if (reloaded)
    {
        *reloaded = true;
    }
    if (row < m_document.pageCount())
    {
        m_thumbnails->setCurrentUid(m_document.pages()[size_t(row)].uid);
    }
    updateTitle();
    updateActions();
    updateStatus();

    QString message = tr("Saved: %1").arg(QFileInfo(target).fileName());
    if (result.statistics.rasterizedPages)
    {
        message += plural(result.statistics.rasterizedPages, tr(" – 1 page redacted."), tr(" – %1 pages redacted."));
    }
    if (searchable)
    {
        message += tr(" – OCR (%3) added text to %1 page(s) in %2 s.")
                       .arg(result.statistics.ocrPages.size()).arg(result.statistics.ocrMilliseconds / 1000.0, 0, 'f', 1)
                       .arg(options.ocr.profile == OcrProfile::Science ? tr("Science & Technology") : tr("Standard"));
        if (result.statistics.ocrCurrentLayers > 0)
        {
            message += plural(result.statistics.ocrCurrentLayers,
                              tr(" 1 page kept the text layer PDF Ninja added earlier."),
                              tr(" %1 pages kept the text layer PDF Ninja added earlier."));
        }
        if (!result.statistics.ocrSkipped.isEmpty())
        {
            message += plural(int(result.statistics.ocrSkipped.size()),
                              tr(" 1 page with images was left out because of its own text."),
                              tr(" %1 pages with images were left out because of their own text."));
        }
    }
    statusBar()->showMessage(message, 10000);
    if (!result.warnings.isEmpty())
    {
        QMessageBox::warning(this, tr("Saved – please check"),
                             tr("The file was saved with warnings. Please check these pages in the new file:\n\n%1")
                                 .arg(result.warnings.mid(0, 12).join(QLatin1Char('\n'))));
    }
    return true;
}

// ---- pages ----

void MainWindow::rotateSelection(int quarters)
{
    m_document.rotatePages(m_thumbnails->selectedUids(), quarters);
}

void MainWindow::duplicateSelection()
{
    const std::vector<PageUid> copies = m_document.duplicatePages(m_thumbnails->selectedUids());
    if (!copies.empty())
    {
        m_thumbnails->selectUids(copies, copies.front());
    }
}

void MainWindow::copyPages()
{
    const std::set<PageUid> uids = m_thumbnails->selectedUids();
    if (uids.empty())
    {
        return;
    }
    m_pageClipboard = m_document.copyPages(uids);
    statusBar()->showMessage(plural(int(m_pageClipboard.size()), tr("1 page copied. Paste it with Ctrl+V."),
                                    tr("%1 pages copied. Paste them with Ctrl+V.")), 5000);
    updateActions();
}

void MainWindow::cutPages()
{
    const std::set<PageUid> uids = m_thumbnails->selectedUids();
    if (uids.empty())
    {
        return;
    }
    if (int(uids.size()) >= m_document.pageCount())
    {
        QMessageBox::information(this, tr("Cut pages"), tr("The last page of a document cannot be removed. Use Copy pages "
                                                           "instead."));
        return;
    }
    m_pageClipboard = m_document.copyPages(uids);
    m_document.deletePages(uids);
    statusBar()->showMessage(plural(int(m_pageClipboard.size()), tr("1 page cut. Paste it with Ctrl+V."),
                                    tr("%1 pages cut. Paste them with Ctrl+V.")), 5000);
    updateActions();
}

void MainWindow::pastePages()
{
    if (m_pageClipboard.empty() || m_document.pageCount() == 0)
    {
        return;
    }
    const int current = m_document.indexOf(m_view->page());
    const std::vector<PageUid> inserted =
        m_document.insertPages(m_pageClipboard, current < 0 ? m_document.pageCount() : current + 1, tr("Paste pages"));
    if (inserted.empty())
    {
        // The pages came from a file that is no longer open (another file was opened, or the document was saved and
        // reloaded): their content is gone and cannot be pasted.
        m_pageClipboard.clear();
        updateActions();
        statusBar()->showMessage(tr("The copied pages are no longer available. Copy them again."), 6000);
        return;
    }
    m_thumbnails->selectUids(inserted, inserted.front());
    statusBar()->showMessage(plural(int(inserted.size()), tr("1 page pasted."), tr("%1 pages pasted.")), 5000);
}

void MainWindow::deleteSelection()
{
    const std::set<PageUid> uids = m_thumbnails->selectedUids();
    if (uids.empty())
    {
        return;
    }
    if (int(uids.size()) >= m_document.pageCount())
    {
        QMessageBox::information(this, tr("Delete pages"), tr("The last page of a document cannot be deleted."));
        return;
    }
    const auto answer = QMessageBox::question(this, tr("Delete pages"),
                                              plural(int(uids.size()), tr("Delete the selected page? (Undo with Ctrl+Z)"),
                                                     tr("Delete %1 selected pages? (Undo with Ctrl+Z)")),
                                              QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    if (answer == QMessageBox::Yes)
    {
        m_document.deletePages(uids);
    }
}

void MainWindow::closeDocument()
{
    if (m_busy || m_document.pageCount() == 0)
    {
        return;
    }
    discardDocument();
    statusBar()->showMessage(tr("Document closed without saving."), 5000);
}

void MainWindow::discardDocument()
{
    m_view->discardTextEditing();
    m_anonymize->setChecked(false);
    m_objects->setChecked(false);
    m_pageClipboard.clear();
    m_renderer.clear();
    m_document.clear();
    m_view->setPage(0);
    m_currentPath.clear();
    m_currentRevision.clear();
    updateTitle();
    updateActions();
    updateStatus();
}

void MainWindow::showThumbnailMenu(const QPoint& globalPos)
{
    QMenu menu(this);
    menu.addAction(m_cutPages);
    menu.addAction(m_copyPages);
    menu.addAction(m_pastePages);
    menu.addSeparator();
    menu.addAction(m_rotateLeft);
    menu.addAction(m_rotateRight);
    menu.addAction(m_duplicate);
    menu.addSeparator();
    menu.addAction(m_insert);
    menu.addSeparator();
    menu.addAction(m_delete);
    menu.exec(globalPos);
}

// ---- window ----

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (m_busy || !maybeSave())
    {
        event->ignore();
        return;
    }
    event->accept();
}

static QStringList droppedPdfs(const QMimeData* data)
{
    QStringList paths;
    for (const QUrl& url : data->urls())
    {
        const QString path = url.toLocalFile();
        if (!path.isEmpty() && QFileInfo(path).suffix().compare(QLatin1String("pdf"), Qt::CaseInsensitive) == 0)
        {
            paths << path;
        }
    }
    return paths;
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event)
{
    if (!m_busy && !droppedPdfs(event->mimeData()).isEmpty())
    {
        event->acceptProposedAction();
    }
}

void MainWindow::dropEvent(QDropEvent* event)
{
    const QStringList paths = droppedPdfs(event->mimeData());
    if (paths.isEmpty() || m_busy)
    {
        return;
    }
    event->acceptProposedAction();
    if (m_document.pageCount() == 0)
    {
        openFile(paths.first());
        return;
    }
    QMessageBox box(QMessageBox::Question, tr("Drop PDF"), tr("What should happen with the file?"), QMessageBox::Cancel, this);
    QPushButton* insert = box.addButton(tr("Insert pages at the end"), QMessageBox::AcceptRole);
    QPushButton* open = box.addButton(tr("Open instead"), QMessageBox::ActionRole);
    box.setDefaultButton(insert);
    box.exec();
    if (box.clickedButton() == insert)
    {
        insertFiles(paths, m_document.pageCount());
    }
    else if (box.clickedButton() == open)
    {
        openFile(paths.first());
    }
}

/// All license texts: where the source is, the notices, then every license file (required by the LGPL-3.0 and the
/// other licenses; shown on request from the About dialog).
static void showLicenses(QWidget* parent)
{
    QStringList parts;
    auto read = [](const QString& path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
    };
    parts << QStringLiteral("```\n%1\n```").arg(read(QStringLiteral(":/pdf-ninja/licenses/SOURCE.txt")));
    parts << read(QStringLiteral(":/pdf-ninja/THIRD_PARTY_NOTICES.md"));
    QDirIterator licenses(QStringLiteral(":/pdf-ninja/licenses"), QDir::Files, QDirIterator::Subdirectories);
    QStringList texts;
    while (licenses.hasNext())
    {
        const QString path = licenses.next();
        const QString name = path.mid(QStringLiteral(":/pdf-ninja/licenses/").size());
        if (name != QLatin1String("SOURCE.txt"))
        {
            texts << QStringLiteral("## %1\n\n```\n%2\n```").arg(name, read(path));
        }
    }
    texts.sort();
    parts << texts;

    QDialog dialog(parent);
    dialog.setWindowTitle(QObject::tr("Licenses"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* browser = new QTextBrowser(&dialog);
    browser->setOpenLinks(false); // no network access, no external programs
    browser->setMarkdown(parts.join(QStringLiteral("\n\n---\n\n")));
    layout->addWidget(browser);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.resize(760, 620);
    dialog.exec();
}

void MainWindow::showAbout()
{
    std::unique_ptr<QDialog> dialog(createAboutDialog());
    dialog->exec();
}

QDialog* MainWindow::createAboutDialog()
{
    auto* dialogPointer = new QDialog(this);
    QDialog& dialog = *dialogPointer;
    dialog.setWindowTitle(tr("About PDF Ninja"));
    auto* layout = new QVBoxLayout(&dialog);
    layout->setSpacing(10);

#ifdef PDF_NINJA_HAS_BRANDING
    const QPixmap hero(QStringLiteral(":/pdf-ninja/branding/pdf-ninja-hero.png"));
    if (!hero.isNull())
    {
        // The picture is drawn at half its pixel size, sharp on displays with 200 % scaling.
        const qreal ratio = std::max<qreal>(1.0, dialog.devicePixelRatioF());
        const int width = 543;
        QPixmap scaled = hero.scaledToWidth(int(width * ratio), Qt::SmoothTransformation);
        scaled.setDevicePixelRatio(ratio);
        auto* picture = new QLabel(&dialog);
        picture->setPixmap(scaled);
        picture->setAlignment(Qt::AlignCenter);
        layout->addWidget(picture);
    }
#endif

    auto* text = new QLabel(&dialog);
    text->setTextFormat(Qt::RichText);
    text->setWordWrap(true);
#ifdef PDF_NINJA_HAS_BRANDING
    const QString heading; // the picture shows the name
#else
    const QString heading = QStringLiteral("<h2>PDF Ninja</h2>");
#endif
    text->setText(heading + tr("<p><b>Version %1</b></p>"
                     "<p>Arrange the pages of PDF files and permanently redact areas. Works offline.</p>"
                     "<p>© 2026 tAUREON · MIT License<br>"
                     "Contains Qt %2 (© The Qt Company Ltd. and other contributors, LGPL-3.0) and PDF4QT %3 "
                     "(MIT). License texts and source code: <i>Licenses …</i></p>")
                      .arg(QStringLiteral(PDF_NINJA_VERSION), QString::fromLatin1(qVersion()),
                           QStringLiteral(PDF_NINJA_PDF4QT_VERSION)));
    text->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(text);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    QPushButton* licenses = buttons->addButton(tr("Licenses …"), QDialogButtonBox::ActionRole);
    connect(licenses, &QPushButton::clicked, dialogPointer, [dialogPointer] { showLicenses(dialogPointer); });
    connect(buttons, &QDialogButtonBox::rejected, dialogPointer, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.setFixedWidth(583);
    return dialogPointer;
}

} // namespace pdfninja
