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

namespace wp {

class CanvasFrame;
class CanvasInteraction;
class CanvasView;
class CommandPalette;
class Document;
class PageManager;
class PlaybackController;
struct ScenePreset;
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
    bool saveAsPath(const QString &path); // Binds the document to path only if saving succeeds
    static QString untitledAutosavePath();
    bool recoverUntitledAutosave(bool prompt = true); // Offers the autosave of an unsaved scene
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
    void setupPanels();
    void setupMenus();
    void setupMessages();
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
