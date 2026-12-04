// PDF Ninja - main window
// SPDX-License-Identifier: MIT
#pragma once

#include "documentmodel.h"
#include "renderservice.h"

#include <QMainWindow>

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
    bool save(bool askForName, bool searchable = false);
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
