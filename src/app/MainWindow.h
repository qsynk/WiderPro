#pragma once

#include "panels/PanelRegistry.h"

#include <QFuture>
#include <QHash>
#include <QLockFile>
#include <QMainWindow>
#include <QPointer>
#include <QTimer>

#include <atomic>
#include <memory>

class QLabel;
class QMenu;
class QToolBar;
class QDockWidget;

namespace wp {

class CanvasBar;
class CanvasInteraction;
class CanvasView;
class ColourChips;
class CommandPalette;
class Document;
class PageManager;
class PlaybackController;
struct ScenePreset;
class ToolManager;
class ToolOptionsBar;
class ToolSliders;
class PanelStrip;
class TopBar;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    Document *document() const { return m_doc; }
    CanvasView *canvas() const { return m_canvas; }
    ToolManager *tools() const { return m_tools; }
    PlaybackController *playback() const { return m_playback; }
    PageManager *pages() const { return m_pages; }
    TopBar *topBar() const { return m_topBar; }
    ToolOptionsBar *optionsBar() const { return m_optionsBar; }
    CanvasInteraction *interaction() const { return m_interaction; }
    AppContext context() const;

    // File handling
    void newScene();
    void newSceneFromPreset(const ScenePreset &preset);
    bool openFile(const QString &path);
    void openDialog();
    bool save();
    bool saveAs();
    bool saveIncremental();
    bool saveAsPath(const QString &path); // Binds the document to path only if saving succeeds
    static QString untitledAutosavePath();
    bool recoverUntitledAutosave(bool prompt = true); // Offers the autosave of an unsaved scene
    bool maybeSave(); // Asks to save unsaved changes; false = cancelled

    // Pages and layout
    void switchPage(const QString &id);
    void savePageLayout();
    void resetPage();
    void rebuildToolbar();
    QDockWidget *panelDock(const QString &id) const { return m_docks.value(id); }
    void showPanel(const QString &id);

    // Shell
    void showCommandPalette();
    void showWelcome();
    void showCutInfo();
    void swapColours();
    void updateAllMenuStates(); // Refreshes enabled/checked state of every menu command

    void showStatus(const QString &message, int timeoutMs = 3000);

protected:
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void setupCanvas();
    void setupTopBar();
    void setupDocks();
    void setupMenus();
    void setupStatusBar();
    void updateTitle();
    void updateCutChip();
    void updateRecentMenu();
    void updateMenuStates(QMenu *menu);
public:
    void autosave();
    // Waits for an autosave that is still being written (or stops it).
    void leaveCanvasOnly();
    void finishAutosave(bool cancel = false);

private:
    bool writeProject(const QString &path, bool numbered);
    void clearOwnedAutosave();
    QString claimUntitledAutosave();
    QString m_untitledAutosave; // This window's autosave of an unsaved scene
    std::unique_ptr<QLockFile> m_untitledLock;
    QFuture<void> m_autosave;
    std::atomic<bool> m_cancelAutosave { false };
    QMenu *menuFor(const QString &path);

    Document *m_doc;
    CanvasView *m_canvas = nullptr;
    CanvasBar *m_canvasBar = nullptr;
    ToolOptionsBar *m_optionsBar = nullptr;
    TopBar *m_topBar = nullptr;
    PageManager *m_pages = nullptr;
    CanvasInteraction *m_interaction = nullptr;
    CommandPalette *m_palette = nullptr;
    ColourChips *m_chips = nullptr;
    ToolManager *m_tools = nullptr;
    PlaybackController *m_playback = nullptr;
    QToolBar *m_toolBar = nullptr;
    ToolSliders *m_toolSliders = nullptr;
    PanelStrip *m_rightStrip = nullptr;
    PanelStrip *m_leftStrip = nullptr;
    QHash<QString, QDockWidget *> m_docks;
    QHash<QString, QMenu *> m_menus;
    QMenu *m_recentMenu = nullptr;
    QLabel *m_posLabel = nullptr;
    QLabel *m_frameLabel = nullptr;
    QTimer m_autosaveTimer;
    QByteArray m_defaultState;
};

} // namespace wp
