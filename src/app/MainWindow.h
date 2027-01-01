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
    bool waitForSaves(); // False when a save failed or was cancelled
    static QString untitledAutosavePath();
    // Offers the autosave of an unsaved scene; `only`: that file and no other.
    bool recoverUntitledAutosave(bool prompt = true, const QString &only = {});
    bool maybeSave(); // Asks to save unsaved changes; false = cancelled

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
    void updateRecentMenu();
    void updateMenuStates(QMenu *menu);
public:
    Q_INVOKABLE void autosave();
    // Stops an autosave that is still being written.
    void leaveCanvasOnly();
    void finishAutosave();

private:
    bool startSave(const QString &path, bool numbered);
    void saveFinished(const ProjectSaver::Result &result);
    void clearOwnedAutosave();
    QString claimUntitledAutosave();
    QString m_untitledAutosave; // This window's autosave of an unsaved scene
    std::unique_ptr<QLockFile> m_untitledLock;
    ProjectSaver *m_saver = nullptr;
    quint64 m_documentNumber = 0; // Which document a running save belongs to
    quint64 m_autosaved = 0; // Document::editSerial() of the last autosave
    QMenu *menuFor(const QString &path);

    Document *m_doc;
    QStackedWidget *m_stack = nullptr; // The editor, or the start screen
    StartScreen *m_start = nullptr;
    bool m_layoutUnseen = false; // The editor has not been looked at yet
    bool m_wantsStudio = false; // "Everything" was chosen on the start screen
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
