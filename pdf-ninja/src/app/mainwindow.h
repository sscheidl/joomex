// PDF Ninja - main window
// SPDX-License-Identifier: MIT
#pragma once

#include "documentmodel.h"
#include "exporter.h"
#include "renderservice.h"

#include <QMainWindow>
#include <QSet>

#include <functional>
#include <optional>

class QAction;
class QLabel;
class QMenu;
class QToolBar;
class QToolButton;

class QDialog;

namespace pdfninja
{

class PageView;
class ThumbnailView;

/// Page numbers typed by the user ("1-3, 5, 8-"; 1-based, "-" or "–" for ranges, one open end allowed) as zero-based
/// indices. Empty set for an empty or invalid entry (also a dash alone, or nothing between two commas) or a page
/// outside 1..\p pageCount.
QSet<int> parsePageList(const QString& text, int pageCount);

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    /// Opens a file (asks to save unsaved changes first). Returns true when the file is shown.
    bool openFile(const QString& path);
    /// File → Close: removes the document without saving and without a question; the window stays open.
    void closeDocument();

    DocumentModel* document() { return &m_document; }
    PageView* pageView() const { return m_view; }
    /// Starts the object tool and waits for the place of a new text.
    void insertText();
    /// Applies a line that is still open for editing. False: not possible; the user was told.
    bool finishTextEditing();

    /// The About dialog (name, version, license note, button for the license texts); the caller owns it.
    QDialog* createAboutDialog();

    /// Pages chosen for the text recognition of a searchable save: all, the page shown, or typed page numbers.
    enum class OcrScope
    {
        AllPages,
        CurrentPage,
        ChosenPages,
    };
    /// The dialog for a searchable save with \p scope preselected, not higher than the screen; accepting it changes
    /// ocrSettings(). The caller owns it.
    QDialog* createOcrDialog(OcrScope scope);

    /// For the smoke test and the interface tests, which cannot answer dialogs: a fixed target instead of the file
    /// dialog, and the answer to the question about scan pages that OCR left out. Empty or unset: ask the user.
    struct TestHooks
    {
        QString saveTarget;
        std::optional<bool> recognizeSkippedPages;
        /// With saveTarget: the answer of the question for the recognition profile (default: Standard, keep layers).
        std::optional<OcrSettings> ocrSettings;
        /// The saved file cannot be read back after a save, as if another program held it locked.
        bool failReloadAfterSave = false;
        /// With saveTarget: the answer of the question whether an existing file is replaced (default: yes).
        std::function<bool()> replaceFile;
    };
    void setTestHooks(const TestHooks& hooks) { m_testHooks = hooks; }
    /// The same as the menu commands Save (writes over the document's file), Save as (\p askForName) and Save as
    /// searchable PDF (\p searchable).
    bool saveDocument(bool askForName, bool searchable) { return save(askForName, searchable); }
    /// The recognition profile preselected for the next searchable save (Science & Technology unless changed).
    const OcrSettings& ocrSettings() const { return m_ocrSettings; }
    /// Context menu of the page list at \p globalPos.
    void showThumbnailMenu(const QPoint& globalPos);
    /// Copy, cut and paste of pages within the window (Ctrl+C, Ctrl+X, Ctrl+V).
    void copyPages();
    void cutPages();
    void pastePages();
    /// Results of the exports started by the last save command, in order (a second one when skipped scan pages were
    /// recognized afterwards), and the pages the question about skipped pages listed.
    const QList<ExportResult>& lastExportResults() const { return m_lastExports; }
    const QList<OcrSkippedPage>& lastOfferedOcrPages() const { return m_lastOffered; }

protected:
    void changeEvent(QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    void createActions();
    void createMenusAndToolBar();
    /// Sets every text of the window in the current language (also after a change of the language).
    void retranslate();
    void startOcr(OcrScope scope);
    void updateActions();
    void updateStatus();
    void updateTitle();

    bool maybeSave();
    /// \p error: when given, a file that cannot be opened is reported there instead of in a message box.
    bool loadIntoDocument(const QString& path, bool replace, int insertRow, std::vector<PageUid>* inserted,
                          QString* error = nullptr);
    /// Removes the document from the window: pages, history, clipboard, rendered pages, name.
    void discardDocument();
    void openWithDialog();
    void insertWithDialog();
    void insertFiles(const QStringList& paths, int row);
    bool save(bool askForName, bool searchable = false, const QList<int>& ocrForcePages = {});
    bool exportOnce(bool askForName, bool searchable, const QList<int>& ocrForcePages, bool* reloaded);
    void offerSkippedOcrPages(const QList<OcrSkippedPage>& skipped);
    bool askOcrSettings(OcrScope scope);
    void rotateSelection(int quarters);
    void duplicateSelection();
    void deleteSelection();
    void showAbout();
    void setToolActive(bool active);
    void setObjectToolActive(bool active);
    void addNewText(const AddedText& place);
    QString suggestedName() const;
    void rememberOriginal(const QString& path);

    DocumentModel m_document;
    RenderService m_renderer;
    ThumbnailView* m_thumbnails = nullptr;
    PageView* m_view = nullptr;
    QLabel* m_statusPage = nullptr;
    QLabel* m_statusMasks = nullptr;
    QToolButton* m_zoomButton = nullptr;

    QString m_currentPath;      ///< file shown (opened or last saved); Save writes over it
    /// contentRevision() of the bytes the document shown was read from (on opening, and again after every save).
    /// Save replaces the file only while it still holds these bytes (review of 2027-01-01, A1-H1).
    QString m_currentRevision;
    QStringList m_originals;    ///< every file opened or inserted in this session; not overwritten unless current
    bool m_busy = false;
    TestHooks m_testHooks;
    /// Profile chosen for the last searchable save of this session (not stored on disk). Science & Technology by
    /// default: the program is used for chemistry tests; the page choice is asked for every save.
    OcrSettings m_ocrSettings{ OcrProfile::Science, false, std::nullopt };
    OcrScope m_ocrScope = OcrScope::AllPages; ///< preselected in the dialog of the next searchable save
    std::vector<PageEntry> m_pageClipboard;   ///< copied pages (with their masks); valid while their sources are loaded
    QList<ExportResult> m_lastExports;
    QList<OcrSkippedPage> m_lastOffered;

    QAction* m_open = nullptr;
    QAction* m_insert = nullptr;
    QAction* m_saveAction = nullptr;
    QAction* m_saveAs = nullptr;
    QAction* m_saveSearchable = nullptr;
    QAction* m_closeDocument = nullptr;
    QAction* m_quit = nullptr;
    QAction* m_undo = nullptr;
    QAction* m_redo = nullptr;
    QAction* m_anonymize = nullptr;
    QAction* m_objects = nullptr;
    QAction* m_insertText = nullptr;
    AddedText m_lastText;          ///< the look of the last new text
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
    QAction* m_cutPages = nullptr;
    QAction* m_copyPages = nullptr;
    QAction* m_pastePages = nullptr;
    QAction* m_selectAll = nullptr;
    QAction* m_ocrAll = nullptr;
    QAction* m_ocrCurrent = nullptr;
    QAction* m_ocrChosen = nullptr;
    QAction* m_english = nullptr;
    QAction* m_german = nullptr;
    QMenu* m_fileMenu = nullptr;
    QMenu* m_editMenu = nullptr;
    QMenu* m_viewMenu = nullptr;
    QMenu* m_helpMenu = nullptr;
    QMenu* m_ocrMenu = nullptr;
    QMenu* m_languageMenu = nullptr;
    QToolBar* m_toolBar = nullptr;
    QToolButton* m_ocrButton = nullptr;
    QToolButton* m_languageButton = nullptr;
};

} // namespace pdfninja
