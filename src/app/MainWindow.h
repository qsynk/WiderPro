#pragma once

#include "panels/PanelRegistry.h"

#include "app/ProjectSaver.h"
#include <QHash>
#include <QLockFile>
#include <QMainWindow>
#include <QPointer>
#include <QTimer>

#include <atomic>
#include <memory>

class QLabel;
class QMenu;
class QStackedWidget;

namespace wp {

class CanvasFrame;
class CanvasInteraction;
class CanvasView;
class CommandPalette;
class Document;
class PageManager;
class PlaybackController;
class ProjectTabs;
struct OpenProject;
struct ScenePreset;
class StartScreen;
class ToolManager;
class PanelHost;
class QuickBar;
class ToolStrip;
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
    ProjectTabs *tabs() const { return m_tabs; }
    TopBar *topBar() const { return m_topBar; }
    QuickBar *quickBar() const { return m_quickBar; }
    ToolStrip *toolStrip() const { return m_strip; }
    CanvasFrame *canvasFrame() const { return m_frame; }
    PanelHost *panels() const { return m_panels; }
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
    // save(), saveAs() and saveIncremental() write in the background and return
    // at once; true means the save is under way. saveAsPath() waits for it. The
    // document is bound to the path only if saving succeeds.
    bool saveAsPath(const QString &path);
    // As Save As, for a connected app: projectSaved() tells how it went.
    void saveQuietly(const QString &path) { startSave(path, false, true); }
    bool waitForSaves(); // False when a save failed or was cancelled
    static QString untitledAutosavePath();
    // Offers the autosave of an unsaved scene; `only`: that file and no other.
    bool recoverUntitledAutosave(bool prompt = true, const QString &only = {});
    // Asks to save unsaved changes of the project in front; false = cancelled.
    // Only for closing it: what is made or opened gets a tab of its own.
    bool maybeSave();
    // A project that was made or read, in front. `kept`: see ProjectTabs::open().
    void showProject(std::unique_ptr<Scene> scene, const QString &path = {}, bool kept = false);
    std::unique_ptr<Scene> emptyScene() const; // As the preferences say
    void forgetAutosave(OpenProject &project);
    void saveAsideSoon(); // Autosaves what was put aside unsaved
    void wantWorkspace(const QString &id) { m_wanted = id; }

    // Pages and layout
    void switchPage(const QString &id);
    void savePageLayout();
    void resetPage();
    void showPanel(const QString &id);
    // Everything but the canvas: menus, bars and panels.
    void setChromeVisible(bool visible);

    // Shell
    void showCommandPalette();
    // The start screen fills the window; the editor is not seen meanwhile.
    // `canGoBack`: there is a project to return to.
    void showStart(bool canGoBack = true);
    void leaveStart();
    bool isStartShown() const;
    StartScreen *startScreen() const { return m_start; }
    void showCutInfo();
    void swapColours();
    void updateAllMenuStates(); // Refreshes enabled/checked state of every menu command

    void showStatus(const QString &message, int timeoutMs = 3000);

protected:
    void closeEvent(QCloseEvent *event) override;

signals:
    void projectSaved(const QString &path, bool ok, const QString &error);

private:
    void setupCanvas();
    void setupTopBar();
    void setupPanels();
    void setupMenus();
    void setupMessages();
    void followInterface();
    void openFromStart(const QString &path);
    void takeDroppedOnStart(const QStringList &files);
    void saveThumbnailLater(int frame, const QString &path);
    void updateTitle();
    void updateCutChip();
    void takeLayersTo(int tab, const QByteArray &uids);
    void updateRecentMenu();
    void updateMenuStates(QMenu *menu);
public:
    Q_INVOKABLE void autosave();
    // Stops an autosave that is still being written.
    void leaveCanvasOnly();
    void finishAutosave();

private:
    bool startSave(const QString &path, bool numbered, bool quiet = false);
    void saveFinished(const ProjectSaver::Result &result);
    QString claimUntitledAutosave(OpenProject &project);
    ProjectSaver *m_saver = nullptr;
    ProjectTabs *m_tabs = nullptr;
    QTimer m_asideTimer;
    QMenu *menuFor(const QString &path);

    Document *m_doc;
    QStackedWidget *m_stack = nullptr; // The editor, or the start screen
    StartScreen *m_start = nullptr;
    bool m_layoutUnseen = false; // The editor has not been looked at yet
    QString m_wanted; // The workspace the project that comes next asks for
    CanvasView *m_canvas = nullptr;
    CanvasFrame *m_frame = nullptr;
    QuickBar *m_quickBar = nullptr;
    ToolStrip *m_strip = nullptr;
    PanelHost *m_panels = nullptr;
    TopBar *m_topBar = nullptr;
    PageManager *m_pages = nullptr;
    CanvasInteraction *m_interaction = nullptr;
    CommandPalette *m_palette = nullptr;
    ToolManager *m_tools = nullptr;
    PlaybackController *m_playback = nullptr;
    QHash<QString, QMenu *> m_menus;
    QMenu *m_recentMenu = nullptr;
    QTimer m_autosaveTimer;
};

} // namespace wp
