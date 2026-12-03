// PDF Ninja - main window
// SPDX-License-Identifier: MIT
#include "mainwindow.h"

#include "exporter.h"
#include "pageview.h"
#include "pdfengine.h"
#include "safefile.h"
#include "thumbnails.h"

#include <QApplication>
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
#include <QSplitter>
#include <QStatusBar>
#include <QTextBrowser>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <atomic>
#include <memory>

namespace pdfninja
{

/// German singular/plural without a loaded translation file; \p many contains %1.
static QString plural(int n, const QString& one, const QString& many)
{
    return n == 1 ? one : many.arg(n);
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

    m_open = make(tr("Ö&ffnen …"), QIcon::ThemeIcon::DocumentOpen, QKeySequence::Open, [this] { openWithDialog(); });
    m_insert = make(tr("Seiten aus PDF &einfügen …"), QIcon::ThemeIcon::ListAdd, QKeySequence(), [this] { insertWithDialog(); });
    m_saveAction = make(tr("&Speichern"), QIcon::ThemeIcon::DocumentSave, QKeySequence::Save, [this] { save(false); });
    m_saveAs = make(tr("Speichern &unter …"), QIcon::ThemeIcon::DocumentSaveAs, QKeySequence(tr("Ctrl+Shift+S")), [this] { save(true); });
    m_quit = make(tr("&Beenden"), QIcon::ThemeIcon::ApplicationExit, QKeySequence::Quit, [this] { close(); });
    m_undo = make(tr("&Rückgängig"), QIcon::ThemeIcon::EditUndo, QKeySequence::Undo, [this] { m_document.undo(); });
    m_redo = make(tr("&Wiederholen"), QIcon::ThemeIcon::EditRedo, QKeySequence(tr("Ctrl+Y")), [this] { m_document.redo(); });
    m_redo->setShortcuts({ QKeySequence(tr("Ctrl+Y")), QKeySequence::Redo });

    m_anonymize = new QAction(QIcon::fromTheme(QIcon::ThemeIcon::EditSelectAll), tr("&Anonymisieren"), this);
    m_anonymize->setCheckable(true);
    m_anonymize->setToolTip(tr("Anonymisieren: weiße Rechtecke aufziehen. Esc beendet das Werkzeug."));
    m_anonymize->setStatusTip(tr("Ziehen Sie mit der linken Maustaste Rechtecke über die Stellen, die entfernt werden sollen."));
    connect(m_anonymize, &QAction::toggled, this, &MainWindow::setToolActive);

    m_removeMask = make(tr("Ausgewählte Anonymisierung entfernen"), QIcon::ThemeIcon::EditDelete, QKeySequence(), [this] { m_view->deleteSelectedMask(); });
    m_rotateLeft = make(tr("Seiten &links drehen"), QIcon::ThemeIcon::ObjectRotateLeft, QKeySequence(tr("Ctrl+L")), [this] { rotateSelection(-1); });
    m_rotateRight = make(tr("Seiten &rechts drehen"), QIcon::ThemeIcon::ObjectRotateRight, QKeySequence(tr("Ctrl+R")), [this] { rotateSelection(1); });
    m_duplicate = make(tr("Seiten &duplizieren"), QIcon::ThemeIcon::EditCopy, QKeySequence(tr("Ctrl+D")), [this] { duplicateSelection(); });
    m_delete = make(tr("Seiten l&öschen …"), QIcon::ThemeIcon::EditDelete, QKeySequence(), [this] { deleteSelection(); });

    m_zoomIn = make(tr("Ver&größern"), QIcon::ThemeIcon::ZoomIn, QKeySequence::ZoomIn, [this] { m_view->zoomIn(); });
    m_zoomOut = make(tr("Ver&kleinern"), QIcon::ThemeIcon::ZoomOut, QKeySequence::ZoomOut, [this] { m_view->zoomOut(); });
    m_zoom100 = make(tr("&100 %"), QIcon::ThemeIcon::ZoomFitBest, QKeySequence(tr("Ctrl+0")), [this] { m_view->setZoom(1.0); });
    m_fitWidth = make(tr("An &Breite anpassen"), QIcon::ThemeIcon::ZoomFitBest, QKeySequence(tr("Ctrl+2")), [this] { m_view->setZoomMode(PageView::ZoomMode::FitWidth); });
    m_fitPage = make(tr("Ganze &Seite"), QIcon::ThemeIcon::ZoomFitBest, QKeySequence(tr("Ctrl+1")), [this] { m_view->setZoomMode(PageView::ZoomMode::FitPage); });
    m_about = make(tr("&Über PDF Ninja und Lizenzen …"), QIcon::ThemeIcon::HelpAbout, QKeySequence(), [this] { showAbout(); });
}

void MainWindow::createMenusAndToolBar()
{
    QMenu* file = menuBar()->addMenu(tr("&Datei"));
    file->addAction(m_open);
    file->addAction(m_insert);
    file->addSeparator();
    file->addAction(m_saveAction);
    file->addAction(m_saveAs);
    file->addSeparator();
    file->addAction(m_quit);

    QMenu* edit = menuBar()->addMenu(tr("&Bearbeiten"));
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

    QMenu* view = menuBar()->addMenu(tr("&Ansicht"));
    view->addAction(m_zoomIn);
    view->addAction(m_zoomOut);
    view->addAction(m_zoom100);
    view->addAction(m_fitWidth);
    view->addAction(m_fitPage);

    QMenu* help = menuBar()->addMenu(tr("&Hilfe"));
    help->addAction(m_about);

    QToolBar* bar = addToolBar(tr("Werkzeuge"));
    bar->setObjectName(QStringLiteral("toolbar"));
    bar->setMovable(false);
    bar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    bar->addAction(m_open);
    bar->addAction(m_saveAs);
    bar->addSeparator();
    bar->addAction(m_undo);
    bar->addAction(m_redo);
    bar->addSeparator();
    bar->addAction(m_anonymize);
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
    m_open->setEnabled(!m_busy);
    m_undo->setEnabled(m_document.canUndo() && !m_busy);
    m_redo->setEnabled(m_document.canRedo() && !m_busy);
    // Short texts in menu and tool bar; the step that would be undone is shown in the tooltip.
    m_undo->setToolTip(m_document.canUndo() ? tr("Rückgängig: %1 (Strg+Z)").arg(m_document.undoText()) : tr("Rückgängig (Strg+Z)"));
    m_redo->setToolTip(m_document.canRedo() ? tr("Wiederholen: %1 (Strg+Y)").arg(m_document.redoText()) : tr("Wiederholen (Strg+Y)"));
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
    m_statusPage->setText(count ? tr("Seite %1 von %2").arg(row + 1).arg(count) : QString());
    const int masks = m_document.maskCount();
    if (!count)
    {
        m_statusMasks->clear();
    }
    else if (masks)
    {
        m_statusMasks->setText(plural(masks, tr("1 Anonymisierung vorgemerkt – erst nach dem Speichern dauerhaft entfernt"),
                                        tr("%1 Anonymisierungen vorgemerkt – erst nach dem Speichern dauerhaft entfernt")));
    }
    else
    {
        m_statusMasks->setText(tr("Keine Anonymisierungen vorgemerkt"));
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
        statusBar()->showMessage(tr("Rechteck aufziehen: linke Maustaste gedrückt halten. Esc beendet das Werkzeug."), 6000);
    }
}

// ---- files ----

static QString askPassword(QWidget* parent, const QString& fileName, QString* password)
{
    bool ok = false;
    *password = QInputDialog::getText(parent, QObject::tr("Passwort erforderlich"),
                                      QObject::tr("„%1“ ist geschützt. Passwort:").arg(fileName), QLineEdit::Password,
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
        QMessageBox::critical(this, tr("Datei kann nicht geöffnet werden"),
                              tr("„%1“ konnte nicht geöffnet werden.\n\n%2").arg(fileName, result.errorMessage));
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
        QMessageBox::information(this, tr("Verschlüsselte Datei"),
                                 tr("„%1“ ist verschlüsselt. Sie können die Seiten ansehen und bearbeiten; das Speichern "
                                    "verschlüsselter Dateien ist in dieser Version nicht möglich.").arg(fileName));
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
    const QString path = QFileDialog::getOpenFileName(this, tr("PDF öffnen"), start, tr("PDF-Dateien (*.pdf)"));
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
            row += int(inserted.size());
            all.insert(all.end(), inserted.begin(), inserted.end());
        }
    }
    if (!all.empty())
    {
        m_thumbnails->selectUids(all, all.front());
        statusBar()->showMessage(plural(int(all.size()), tr("1 Seite eingefügt."), tr("%1 Seiten eingefügt.")), 5000);
    }
}

void MainWindow::insertWithDialog()
{
    const QString start = m_currentPath.isEmpty() ? QString() : QFileInfo(m_currentPath).absolutePath();
    const QStringList paths = QFileDialog::getOpenFileNames(this, tr("Seiten aus PDF einfügen"), start, tr("PDF-Dateien (*.pdf)"));
    if (!paths.isEmpty())
    {
        insertFiles(paths, m_thumbnails->insertionRowAfterSelection());
    }
}

QString MainWindow::suggestedName() const
{
    const QFileInfo info(m_currentPath);
    QString base = info.completeBaseName();
    const QString suffix = m_document.maskCount() ? QStringLiteral("_anonymisiert") : QStringLiteral("_bearbeitet");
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
    const auto answer = QMessageBox::warning(this, tr("Ungespeicherte Änderungen"),
                                             tr("Das Dokument hat ungespeicherte Änderungen. Speichern?"),
                                             QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Save)
    {
        return save(false);
    }
    return answer == QMessageBox::Discard;
}

bool MainWindow::save(bool askForName)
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
        QMessageBox::warning(this, tr("Speichern nicht möglich"), analysis.blocking.join(QStringLiteral("\n\n")));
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
        target = QFileDialog::getSaveFileName(this, tr("Speichern unter"), suggestedName(), tr("PDF-Dateien (*.pdf)"));
        if (target.isEmpty())
        {
            return false;
        }
        if (QFileInfo(target).suffix().compare(QLatin1String("pdf"), Qt::CaseInsensitive) != 0)
        {
            target += QStringLiteral(".pdf");
        }
        const QString absolute = QFileInfo(target).absoluteFilePath();
        replacingOwnOutput = !m_sessionOutput.isEmpty() && isSameFile(m_sessionOutput, absolute);
        for (const auto& [id, source] : m_document.sources())
        {
            if (!replacingOwnOutput && isSameFile(source.filePath, absolute))
            {
                QMessageBox::warning(this, tr("Original bleibt erhalten"),
                                     tr("„%1“ ist eine geöffnete Originaldatei und wird nicht überschrieben. "
                                        "Bitte wählen Sie einen anderen Namen.").arg(QFileInfo(absolute).fileName()));
                return false;
            }
        }
    }

    // One short information before an anonymizing export (and the explicit confirmation of shared content).
    QStringList info;
    if (job.anonymizing())
    {
        const int pages = int(std::count_if(job.pages.begin(), job.pages.end(), [](const auto& p) { return !p.masks.empty(); }));
        info << plural(pages,
                       tr("1 Seite mit Anonymisierungen wird als Bild neu erzeugt (mindestens 300 dpi). Auf dieser Seite "
                          "sind die markierten Stellen danach dauerhaft entfernt; Text lässt sich dort nicht mehr markieren "
                          "oder durchsuchen, Links und Formularfelder gehen dort verloren."),
                       tr("%1 Seiten mit Anonymisierungen werden als Bild neu erzeugt (mindestens 300 dpi). Auf diesen "
                          "Seiten sind die markierten Stellen danach dauerhaft entfernt; Text lässt sich dort nicht mehr "
                          "markieren oder durchsuchen, Links und Formularfelder gehen dort verloren."));
        info << tr("Alle anderen Seiten behalten ihren Inhalt. Dokumentinformationen, Lesezeichen, Anhänge und "
                   "Metadaten werden entfernt.");
        info << tr("Prüfen Sie bitte selbst, ob weitere personenbezogene Angaben enthalten sind – auf anderen Seiten, "
                   "im Dateinamen oder außerhalb der markierten Bereiche.");
    }
    info << analysis.notes;
    for (const QString& confirmation : analysis.confirmations)
    {
        info << QStringLiteral("⚠ ") + confirmation;
    }
    if (!info.isEmpty())
    {
        QMessageBox box(QMessageBox::Information, tr("Speichern"), info.join(QStringLiteral("\n\n")), QMessageBox::Cancel, this);
        QPushButton* ok = box.addButton(analysis.confirmations.isEmpty() ? tr("Speichern") : tr("Trotzdem speichern"),
                                        QMessageBox::AcceptRole);
        box.setDefaultButton(ok);
        box.exec();
        if (box.clickedButton() != ok)
        {
            return false;
        }
    }

    ExportOptions options;
    options.acceptSharedResources = !analysis.confirmations.isEmpty();
    options.allowOverwrite = QFileInfo::exists(target);   // the save dialog has asked already
    options.allowReplacingSource = replacingOwnOutput;

    auto cancel = std::make_shared<std::atomic_bool>(false);
    QProgressDialog progress(tr("Speichern …"), tr("Abbrechen"), 0, 0, this);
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
    progress.close();
    m_busy = false;
    updateActions();

    if (!result.ok)
    {
        if (!result.cancelled)
        {
            QMessageBox::critical(this, tr("Speichern fehlgeschlagen"),
                                  tr("Die Datei wurde nicht gespeichert. Original und Arbeitsstand sind unverändert.\n\n%1").arg(result.error));
        }
        else
        {
            statusBar()->showMessage(tr("Speichern abgebrochen – nichts wurde geschrieben."), 6000);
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
    if (row < m_document.pageCount())
    {
        m_thumbnails->setCurrentUid(m_document.pages()[size_t(row)].uid);
    }
    updateTitle();
    updateActions();
    updateStatus();

    QString message = tr("Gespeichert: %1").arg(QFileInfo(target).fileName());
    if (result.statistics.rasterizedPages)
    {
        message += plural(result.statistics.rasterizedPages, tr(" – 1 Seite anonymisiert."), tr(" – %1 Seiten anonymisiert."));
    }
    statusBar()->showMessage(message, 10000);
    if (!result.warnings.isEmpty())
    {
        QMessageBox::warning(this, tr("Gespeichert – bitte prüfen"),
                             tr("Die Datei wurde gespeichert. Beim Darstellen wurden Probleme gemeldet; prüfen Sie die "
                                "betroffenen Seiten in der neuen Datei:\n\n%1").arg(result.warnings.mid(0, 12).join(QLatin1Char('\n'))));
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
        QMessageBox::information(this, tr("Seiten löschen"), tr("Die letzte Seite eines Dokuments kann nicht gelöscht werden."));
        return;
    }
    const auto answer = QMessageBox::question(this, tr("Seiten löschen"),
                                              plural(int(uids.size()), tr("Die ausgewählte Seite löschen? (Rückgängig mit Strg+Z)"),
                                                     tr("%1 ausgewählte Seiten löschen? (Rückgängig mit Strg+Z)")),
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
    QMessageBox box(QMessageBox::Question, tr("PDF ablegen"), tr("Was soll mit der Datei geschehen?"), QMessageBox::Cancel, this);
    QPushButton* insert = box.addButton(tr("Seiten am Ende einfügen"), QMessageBox::AcceptRole);
    QPushButton* open = box.addButton(tr("Stattdessen öffnen"), QMessageBox::ActionRole);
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

void MainWindow::showAbout()
{
    QString text = tr("# PDF Ninja %1\n\n"
                      "Seiten von PDF-Dateien ordnen und Stellen dauerhaft weiß überdecken (anonymisieren). "
                      "Arbeitet vollständig offline.\n\n"
                      "**Interne Testversion – nicht freigegeben.** Vor dem Einsatz mit echten personenbezogenen Daten "
                      "sind ein Test auf dem Schulrechner und eine unabhängige Prüfung nötig.\n\n"
                      "PDF-Engine: PDF4QT %2 (Commit %3), Qt %4.\n\n"
                      "PDF Ninja steht unter der MIT-Lizenz. Das Programm enthält Qt (© The Qt Company Ltd. und "
                      "weitere Beitragende), fest eingebunden und genutzt unter der GNU Lesser General Public License "
                      "Version 3 (Texte LGPL-3.0 und GPL-3.0 unten). Sie dürfen Qt verändern und PDF Ninja damit neu "
                      "erstellen; der vollständige Quellcode (PDF Ninja, PDF4QT, Qt) liegt jeder weitergegebenen "
                      "Programmdatei bei, siehe SOURCE.txt unten.\n\n---\n\n")
                       .arg(QStringLiteral(PDF_NINJA_VERSION), QStringLiteral(PDF_NINJA_PDF4QT_VERSION),
                            QStringLiteral(PDF_NINJA_PDF4QT_COMMIT).left(12), QString::fromLatin1(qVersion()));
    QFile notices(QStringLiteral(":/pdf-ninja/THIRD_PARTY_NOTICES.md"));
    if (notices.open(QIODevice::ReadOnly))
    {
        text += QString::fromUtf8(notices.readAll());
    }
    QDirIterator licenses(QStringLiteral(":/pdf-ninja/licenses"), QDir::Files, QDirIterator::Subdirectories);
    QStringList texts;
    while (licenses.hasNext())
    {
        const QString path = licenses.next();
        QFile file(path);
        if (file.open(QIODevice::ReadOnly))
        {
            texts << QStringLiteral("\n\n---\n\n## %1\n\n```\n%2\n```").arg(path.mid(QStringLiteral(":/pdf-ninja/licenses/").size()),
                                                                          QString::fromUtf8(file.readAll()));
        }
    }
    texts.sort();
    text += texts.join(QString());

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Über PDF Ninja"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* browser = new QTextBrowser(&dialog);
    browser->setOpenLinks(false); // no network access, no external programs
    browser->setMarkdown(text);
    layout->addWidget(browser);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.resize(760, 620);
    dialog.exec();
}

} // namespace pdfninja
