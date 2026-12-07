#pragma once

#include "panels/PanelRegistry.h"

#include <QHash>
#include <QMainWindow>
#include <QPointer>
#include <QTimer>

class QLabel;
class QMenu;
class QToolBar;
class QDockWidget;

namespace wp {

class CanvasBar;
class CanvasView;
class Document;
class PlaybackController;
class ToolManager;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    Document *document() const { return m_doc; }
    CanvasView *canvas() const { return m_canvas; }
    ToolManager *tools() const { return m_tools; }
    PlaybackController *playback() const { return m_playback; }
    AppContext context() const;

    // File handling
    void newScene();
    bool openFile(const QString &path);
    void openDialog();
    bool save();
    bool saveAs();
    bool maybeSave(); // Asks to save unsaved changes; false = cancelled

    // Layout
    void applyWorkspace(const QString &name); // "default", "drawing", "animation"
    void saveWorkspace();
    void resetLayout();
    void rebuildToolbar();
    QDockWidget *panelDock(const QString &id) const { return m_docks.value(id); }
    void showPanel(const QString &id);

    void showStatus(const QString &message, int timeoutMs = 3000);

protected:
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void setupCanvas();
    void setupDocks();
    void setupMenus();
    void setupStatusBar();
    void updateTitle();
    void updateRecentMenu();
    void updateMenuStates(QMenu *menu);
    void autosave();
    QMenu *menuFor(const QString &path);

    Document *m_doc;
    CanvasView *m_canvas = nullptr;
    CanvasBar *m_canvasBar = nullptr;
    ToolManager *m_tools = nullptr;
    PlaybackController *m_playback = nullptr;
    QToolBar *m_toolBar = nullptr;
    QHash<QString, QDockWidget *> m_docks;
    QHash<QString, QMenu *> m_menus;
    QMenu *m_recentMenu = nullptr;
    QLabel *m_posLabel = nullptr;
    QLabel *m_frameLabel = nullptr;
    QTimer m_autosaveTimer;
    QString m_workspace = QStringLiteral("default");
    QByteArray m_defaultState;
};

} // namespace wp
