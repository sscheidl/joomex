// PDF Ninja - main window
// SPDX-License-Identifier: MIT
#pragma once

#include "documentmodel.h"
#include "exporter.h"
#include "renderservice.h"

#include <QMainWindow>

#include <optional>

class QAction;
class QLabel;
class QToolButton;

class QDialog;

namespace pdfninja
{

class PageView;
class ThumbnailView;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    /// Opens a file (asks to save unsaved changes first). Returns true when the file is shown.
    bool openFile(const QString& path);

    DocumentModel* document() { return &m_document; }
    PageView* pageView() const { return m_view; }

    /// The About dialog (name, version, license note, button for the license texts); the caller owns it.
    QDialog* createAboutDialog();

    /// For the smoke test and the interface tests, which cannot answer dialogs: a fixed target instead of the file
    /// dialog, and the answer to the question about scan pages that OCR left out. Empty or unset: ask the user.
    struct TestHooks
    {
        QString saveTarget;
        std::optional<bool> recognizeSkippedPages;
        /// With saveTarget: the answer of the question for the recognition profile (default: Standard, keep layers).
        std::optional<OcrSettings> ocrSettings;
    };
    void setTestHooks(const TestHooks& hooks) { m_testHooks = hooks; }
    /// The same as the menu commands Save as (\p askForName) and Save as searchable PDF (\p searchable).
    bool saveDocument(bool askForName, bool searchable) { return save(askForName, searchable); }
    /// Results of the exports started by the last save command, in order (a second one when skipped scan pages were
    /// recognized afterwards), and the pages the question about skipped pages listed.
    const QList<ExportResult>& lastExportResults() const { return m_lastExports; }
    const QList<OcrSkippedPage>& lastOfferedOcrPages() const { return m_lastOffered; }

protected:
    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    void createActions();
    void createMenusAndToolBar();
    void updateActions();
    void updateStatus();
    void updateTitle();

    bool maybeSave();
    bool loadIntoDocument(const QString& path, bool replace, int insertRow, std::vector<PageUid>* inserted);
    void openWithDialog();
    void insertWithDialog();
    void insertFiles(const QStringList& paths, int row);
    bool save(bool askForName, bool searchable = false, const QList<int>& ocrForcePages = {});
    bool exportOnce(bool askForName, bool searchable, const QList<int>& ocrForcePages, bool* reloaded);
    void offerSkippedOcrPages(const QList<OcrSkippedPage>& skipped);
    bool askOcrSettings();
    void rotateSelection(int quarters);
    void duplicateSelection();
    void deleteSelection();
    void showThumbnailMenu(const QPoint& globalPos);
    void showAbout();
    void setToolActive(bool active);
    QString suggestedName() const;
    void rememberOriginal(const QString& path);

    DocumentModel m_document;
    RenderService m_renderer;
    ThumbnailView* m_thumbnails = nullptr;
    PageView* m_view = nullptr;
    QLabel* m_statusPage = nullptr;
    QLabel* m_statusMasks = nullptr;
    QToolButton* m_zoomButton = nullptr;

    QString m_currentPath;      ///< file shown (opened or last saved)
    QString m_sessionOutput;    ///< file written by PDF Ninja in this session (may be saved over)
    QStringList m_originals;    ///< every file opened or inserted in this session; never overwritten
    bool m_busy = false;
    TestHooks m_testHooks;
    OcrSettings m_ocrSettings; ///< profile chosen for the last searchable save of this session (not stored on disk)
    QList<ExportResult> m_lastExports;
    QList<OcrSkippedPage> m_lastOffered;

    QAction* m_open = nullptr;
    QAction* m_insert = nullptr;
    QAction* m_saveAction = nullptr;
    QAction* m_saveAs = nullptr;
    QAction* m_saveSearchable = nullptr;
    QAction* m_quit = nullptr;
    QAction* m_undo = nullptr;
    QAction* m_redo = nullptr;
    QAction* m_anonymize = nullptr;
    QAction* m_removeMask = nullptr;
    QAction* m_rotateLeft = nullptr;
    QAction* m_rotateRight = nullptr;
    QAction* m_duplicate = nullptr;
    QAction* m_delete = nullptr;
    QAction* m_zoomIn = nullptr;
    QAction* m_zoomOut = nullptr;
    QAction* m_zoom100 = nullptr;
    QAction* m_fitWidth = nullptr;
    QAction* m_fitPage = nullptr;
    QAction* m_about = nullptr;
};

} // namespace pdfninja
