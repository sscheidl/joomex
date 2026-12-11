// PDF Ninja - main window
// SPDX-License-Identifier: MIT
#include "mainwindow.h"

#include "exporter.h"
#include "pageview.h"
#include "pdfengine.h"
#include "safefile.h"
#include "thumbnails.h"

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
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QRadioButton>
#include <QSplitter>
#include <QStatusBar>
#include <QTextBrowser>
#include <QToolBar>
#include <QToolButton>
#include <QHBoxLayout>
#include <QStyleHints>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <atomic>
#include <memory>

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
    connect(m_view, &PageView::toolDeactivated, this, [this] { m_anonymize->setChecked(false); });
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
    auto make = [this](const QString& text, QIcon::ThemeIcon icon, const QKeySequence& shortcut, auto slot) -> QAction*
    {
        QAction* action = new QAction(QIcon::fromTheme(icon), text, this);
        if (!shortcut.isEmpty())
        {
            action->setShortcut(shortcut);
        }
        action->setToolTip(shortcut.isEmpty() ? text : QStringLiteral("%1 (%2)").arg(QString(text).remove(QLatin1Char('&')), shortcut.toString(QKeySequence::NativeText)));
        connect(action, &QAction::triggered, this, slot);
        return action;
    };

    m_open = make(tr("&Open …"), QIcon::ThemeIcon::DocumentOpen, QKeySequence::Open, [this] { openWithDialog(); });
    m_insert = make(tr("&Insert pages from PDF …"), QIcon::ThemeIcon::ListAdd, QKeySequence(), [this] { insertWithDialog(); });
    m_saveAction = make(tr("&Save"), QIcon::ThemeIcon::DocumentSave, QKeySequence::Save, [this] { save(false); });
    m_saveAs = make(tr("Save &as …"), QIcon::ThemeIcon::DocumentSaveAs, QKeySequence(tr("Ctrl+Shift+S")), [this] { save(true); });
    m_saveSearchable = make(tr("Save as searchable PDF …"), QIcon::ThemeIcon::DocumentSaveAs, QKeySequence(),
                            [this] { save(true, true); });
    m_quit = make(tr("E&xit"), QIcon::ThemeIcon::ApplicationExit, QKeySequence::Quit, [this] { close(); });
    m_undo = make(tr("&Undo"), QIcon::ThemeIcon::EditUndo, QKeySequence::Undo, [this] { m_document.undo(); });
    m_redo = make(tr("&Redo"), QIcon::ThemeIcon::EditRedo, QKeySequence(tr("Ctrl+Y")), [this] { m_document.redo(); });
    m_redo->setShortcuts({ QKeySequence(tr("Ctrl+Y")), QKeySequence::Redo });

    m_anonymize = new QAction(QIcon::fromTheme(QIcon::ThemeIcon::EditSelectAll), tr("&Redact"), this);
    m_anonymize->setCheckable(true);
    m_anonymize->setToolTip(tr("Redact: draw white rectangles. Esc ends the tool."));
    m_anonymize->setStatusTip(tr("Drag with the left mouse button over the areas to remove."));
    connect(m_anonymize, &QAction::toggled, this, &MainWindow::setToolActive);

    m_removeMask = make(tr("Remove selected redaction"), QIcon::ThemeIcon::EditDelete, QKeySequence(), [this] { m_view->deleteSelectedMask(); });
    m_rotateLeft = make(tr("Rotate pages &left"), QIcon::ThemeIcon::ObjectRotateLeft, QKeySequence(tr("Ctrl+L")), [this] { rotateSelection(-1); });
    m_rotateRight = make(tr("Rotate pages r&ight"), QIcon::ThemeIcon::ObjectRotateRight, QKeySequence(tr("Ctrl+R")), [this] { rotateSelection(1); });
    m_duplicate = make(tr("&Duplicate pages"), QIcon::ThemeIcon::EditCopy, QKeySequence(tr("Ctrl+D")), [this] { duplicateSelection(); });
    m_delete = make(tr("De&lete pages …"), QIcon::ThemeIcon::EditDelete, QKeySequence(), [this] { deleteSelection(); });

    m_zoomIn = make(tr("Zoom &in"), QIcon::ThemeIcon::ZoomIn, QKeySequence::ZoomIn, [this] { m_view->zoomIn(); });
    m_zoomOut = make(tr("Zoom &out"), QIcon::ThemeIcon::ZoomOut, QKeySequence::ZoomOut, [this] { m_view->zoomOut(); });
    m_zoom100 = make(tr("&100 %"), QIcon::ThemeIcon::ZoomFitBest, QKeySequence(tr("Ctrl+0")), [this] { m_view->setZoom(1.0); });
    m_fitWidth = make(tr("Fit &width"), QIcon::ThemeIcon::ZoomFitBest, QKeySequence(tr("Ctrl+2")), [this] { m_view->setZoomMode(PageView::ZoomMode::FitWidth); });
    m_fitPage = make(tr("Fit &page"), QIcon::ThemeIcon::ZoomFitBest, QKeySequence(tr("Ctrl+1")), [this] { m_view->setZoomMode(PageView::ZoomMode::FitPage); });
    m_about = make(tr("&About PDF Ninja"), QIcon::ThemeIcon::HelpAbout, QKeySequence(), [this] { showAbout(); });
}

void MainWindow::createMenusAndToolBar()
{
    QMenu* file = menuBar()->addMenu(tr("&File"));
    file->addAction(m_open);
    file->addAction(m_insert);
    file->addSeparator();
    file->addAction(m_saveAction);
    file->addAction(m_saveAs);
    file->addAction(m_saveSearchable);
    file->addSeparator();
    file->addAction(m_quit);

    QMenu* edit = menuBar()->addMenu(tr("&Edit"));
    edit->addAction(m_undo);
    edit->addAction(m_redo);
    edit->addSeparator();
    edit->addAction(m_anonymize);
    edit->addAction(m_removeMask);
    edit->addSeparator();
    edit->addAction(m_rotateLeft);
    edit->addAction(m_rotateRight);
    edit->addAction(m_duplicate);
    edit->addAction(m_delete);

    QMenu* view = menuBar()->addMenu(tr("&View"));
    view->addAction(m_zoomIn);
    view->addAction(m_zoomOut);
    view->addAction(m_zoom100);
    view->addAction(m_fitWidth);
    view->addAction(m_fitPage);

    QMenu* help = menuBar()->addMenu(tr("&Help"));
    help->addAction(m_about);

    QToolBar* bar = addToolBar(tr("Tools"));
    bar->setObjectName(QStringLiteral("toolbar"));
    bar->setMovable(false);
    bar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    bar->addWidget(createBrand(bar));
    bar->addSeparator();
    bar->addAction(m_open);
    bar->addAction(m_saveAs);
    bar->addSeparator();
    bar->addAction(m_undo);
    bar->addAction(m_redo);
    bar->addSeparator();
    bar->addAction(m_anonymize);
    if (QWidget* w = bar->widgetForAction(m_anonymize))
    {
        // The active redaction tool is marked with the accent color.
        const QColor accent = accentColor();
        w->setStyleSheet(QStringLiteral("QToolButton:checked { border: 1px solid %1; border-radius: 4px; "
                                        "background: rgba(%2, %3, %4, 40); }")
                             .arg(accent.name()).arg(accent.red()).arg(accent.green()).arg(accent.blue()));
    }
    bar->addSeparator();
    bar->addAction(m_zoomOut);
    if (QWidget* w = bar->widgetForAction(m_zoomOut))
    {
        if (auto* button = qobject_cast<QToolButton*>(w))
            button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    }
    m_zoomButton = new QToolButton(bar);
    m_zoomButton->setText(QStringLiteral("100 %"));
    m_zoomButton->setToolTip(tr("Zoom"));
    m_zoomButton->setAccessibleName(tr("Zoom"));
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
    if (QWidget* w = bar->widgetForAction(m_zoomIn))
    {
        if (auto* button = qobject_cast<QToolButton*>(w))
            button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    }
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
    m_undo->setEnabled(m_document.canUndo() && !m_busy);
    m_redo->setEnabled(m_document.canRedo() && !m_busy);
    // Short texts in menu and tool bar; the step that would be undone is shown in the tooltip.
    m_undo->setToolTip(m_document.canUndo() ? tr("Undo: %1 (Ctrl+Z)").arg(m_document.undoText()) : tr("Undo (Ctrl+Z)"));
    m_redo->setToolTip(m_document.canRedo() ? tr("Redo: %1 (Ctrl+Y)").arg(m_document.redoText()) : tr("Redo (Ctrl+Y)"));
    m_anonymize->setEnabled(hasDocument && !m_busy);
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
}

void MainWindow::updateTitle()
{
    const QString name = m_currentPath.isEmpty() ? QString() : QFileInfo(m_currentPath).fileName();
    setWindowTitle(name.isEmpty() ? QStringLiteral("PDF Ninja[*]") : QStringLiteral("PDF Ninja – %1[*]").arg(name));
    setWindowModified(m_document.isModified());
}

void MainWindow::setToolActive(bool active)
{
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

bool MainWindow::loadIntoDocument(const QString& path, bool replace, int insertRow, std::vector<PageUid>* inserted)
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
        QMessageBox::critical(this, tr("Cannot open file"),
                              tr("\"%1\" could not be opened.\n\n%2").arg(fileName, result.errorMessage));
        return false;
    }
    const bool encrypted = result.source.encrypted;
    const SourceId id = m_document.addSource(std::move(result.source));
    if (replace)
    {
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
    m_sessionOutput.clear();
    rememberOriginal(m_currentPath);
    m_anonymize->setChecked(false);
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
    // Every file the user opened or inserted stays protected for the whole session, also after a save replaced
    // the document by the saved file and after its pages were deleted (review finding A1-C3).
    if (!m_originals.contains(path))
    {
        m_originals << path;
    }
}

QString MainWindow::suggestedName() const
{
    const QFileInfo info(m_currentPath);
    QString base = info.completeBaseName();
    const QString suffix = m_document.maskCount() ? QStringLiteral("_redacted") : QStringLiteral("_edited");
    if (!base.endsWith(suffix))
    {
        base += suffix;
    }
    return info.dir().filePath(base + QStringLiteral(".pdf"));
}

bool MainWindow::maybeSave()
{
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

bool MainWindow::askOcrSettings()
{
    if (!m_testHooks.saveTarget.isEmpty())
    {
        m_ocrSettings = m_testHooks.ocrSettings.value_or(OcrSettings());
        return true;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Save as searchable PDF"));
    auto* layout = new QVBoxLayout(&dialog);
    const auto addText = [&](const QString& text, int indent)
    {
        auto* label = new QLabel(text, &dialog);
        label->setWordWrap(true);
        label->setContentsMargins(indent, 0, 0, 0);
        layout->addWidget(label);
        return label;
    };
    addText(tr("PDF Ninja adds an invisible text layer to the scanned pages. Recognition runs on this computer; "
               "nothing is sent anywhere."), 0);
    layout->addSpacing(8);
    auto* standard = new QRadioButton(tr("&Standard"), &dialog);
    auto* science = new QRadioButton(tr("Science && &Technology"), &dialog);
    const int indent = standard->sizeHint().height() + 4;
    layout->addWidget(standard);
    addText(tr("Printed German and English text. Fastest. The recognizer of PDF Ninja 1.1."), indent);
    layout->addSpacing(6);
    layout->addWidget(science);
    addText(tr("German and English text with chemical formulas, ionic charges, reaction and equilibrium arrows, Greek "
               "letters, operators and units, for example H₂SO₄, SO₄²⁻, Fe³⁺, →, ⇌, Δ, ≤, 10⁻² mol/L. Takes longer. "
               "Characters are written as recognized on the page; nothing is corrected or completed. Structural "
               "formulas and diagrams are not recognized."), indent);
    auto* group = new QButtonGroup(&dialog);
    group->addButton(standard);
    group->addButton(science);
    (m_ocrSettings.profile == OcrProfile::Science ? science : standard)->setChecked(true);
    layout->addSpacing(10);
    auto* replace = new QCheckBox(tr("&Recognize again pages that PDF Ninja already made searchable"), &dialog);
    replace->setChecked(m_ocrSettings.replaceOwnLayers);
    layout->addWidget(replace);
    addText(tr("Replaces the text layer PDF Ninja added earlier, for example to apply another profile to a file saved "
               "as searchable before. Without this, such pages keep their text layer."), indent);
    layout->addSpacing(6);
    addText(tr("Check the recognized text before passing the file on."), 0);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Continue …"));
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.setMinimumWidth(520);
    if (dialog.exec() != QDialog::Accepted)
    {
        return false;
    }
    m_ocrSettings.profile = science->isChecked() ? OcrProfile::Science : OcrProfile::Standard;
    m_ocrSettings.replaceOwnLayers = replace->isChecked();
    return true;
}

bool MainWindow::save(bool askForName, bool searchable, const QList<int>& ocrForcePages)
{
    m_lastExports.clear();
    m_lastOffered.clear();
    if (searchable && (m_document.pageCount() == 0 || m_busy || !askOcrSettings()))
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
                            .arg(lines.join(QLatin1Char('\n')), QFileInfo(m_sessionOutput).fileName()),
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
    const ExportJob job = ExportJob::fromModel(m_document);
    const ExportAnalysis analysis = analyzeExport(job);
    if (!analysis.blocking.isEmpty())
    {
        QMessageBox::warning(this, tr("Cannot save"), analysis.blocking.join(QStringLiteral("\n\n")));
        return false;
    }

    // Target: the first save always asks for a new name; afterwards Ctrl+S writes the file saved in this session.
    QString target;
    bool replacingOwnOutput = false;
    if (!askForName && !m_sessionOutput.isEmpty())
    {
        target = m_sessionOutput;
        replacingOwnOutput = true;
    }
    else
    {
        QString suggested = suggestedName();
        if (searchable)
        {
            suggested.chop(4); // the suffix added by suggestedName()
            suggested += QStringLiteral("_searchable.pdf");
        }
        target = !m_testHooks.saveTarget.isEmpty()
                     ? m_testHooks.saveTarget
                     : QFileDialog::getSaveFileName(this, searchable ? tr("Save as searchable PDF") : tr("Save as"),
                                                    suggested, tr("PDF files (*.pdf)"));
        if (target.isEmpty())
        {
            return false;
        }
        if (QFileInfo(target).suffix().compare(QLatin1String("pdf"), Qt::CaseInsensitive) != 0)
        {
            // The dialog only confirmed the name without the suffix (review finding A1-H1).
            target += QStringLiteral(".pdf");
            if (QFileInfo::exists(target) &&
                QMessageBox::question(this, tr("Replace file?"),
                                      tr("\"%1\" already exists. Replace it?").arg(QFileInfo(target).fileName()),
                                      QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            {
                return false;
            }
        }
        const QString absolute = QFileInfo(target).absoluteFilePath();
        replacingOwnOutput = !m_sessionOutput.isEmpty() && isSameFile(m_sessionOutput, absolute);
        QStringList protectedFiles = m_originals;
        for (const auto& [id, source] : m_document.sources())
        {
            if (!replacingOwnOutput)
            {
                protectedFiles << source.filePath;
            }
        }
        for (const QString& original : protectedFiles)
        {
            if (isSameFile(original, absolute))
            {
                QMessageBox::warning(this, tr("Original is kept"),
                                     tr("\"%1\" is an opened original file and is never overwritten. "
                                        "Please choose another name.").arg(QFileInfo(absolute).fileName()));
                return false;
            }
        }
    }
    // State of the target as the user confirmed it (dialog or question above, or Ctrl+S on the session's output).
    const bool targetExisted = QFileInfo::exists(target);
    const QString targetIdentity = targetExisted ? fileIdentity(target) : QString();

    // No information dialog before saving (owner's decision of 2026-12-03): only problems that block saving are
    // reported (above) and errors after it. Graphics shared with unmasked pages are accepted: what is visible on those
    // pages stays as shown in the view.
    ExportOptions options;
    options.searchable = searchable;
    options.ocrForcePages = ocrForcePages;
    options.ocr = m_ocrSettings;
    // The second save for pages left out because of their own text keeps the layers written by the first one.
    options.ocr.replaceOwnLayers = m_ocrSettings.replaceOwnLayers && ocrForcePages.isEmpty();
    options.acceptSharedResources = true;
    // Only the target the user confirmed may be replaced: it existed then and is still the same file (checked
    // again right before the move); a file that appears later is not overwritten.
    options.allowOverwrite = targetExisted;
    options.confirmedTargetIdentity = targetIdentity;
    options.protectedPaths = m_originals;
    if (replacingOwnOutput)
    {
        options.replaceableOutput = m_sessionOutput;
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
    if (!loadIntoDocument(target, true, 0, nullptr))
    {
        m_document.markSaved();
        updateTitle();
        return true;
    }
    m_currentPath = QFileInfo(target).absoluteFilePath();
    m_sessionOutput = m_currentPath;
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
                                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer == QMessageBox::Yes)
    {
        m_document.deletePages(uids);
    }
}

void MainWindow::showThumbnailMenu(const QPoint& globalPos)
{
    QMenu menu(this);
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
