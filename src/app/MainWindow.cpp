#include "app/MainWindow.h"

#include "app/ActionManager.h"
#include "app/CommandRegistry.h"
#include "app/PlaybackController.h"
#include "app/Preferences.h"
#include "app/Theme.h"
#include "canvas/CanvasBar.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "tools/ToolManager.h"
#include "version.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QScreen>
#include <QStandardPaths>
#include <QStatusBar>
#include <QToolBar>
#include <QToolButton>
#include <QUndoStack>
#include <QVBoxLayout>

namespace wp {

namespace {

    const char *const kMenuOrder[] = { "File", "Edit", "View", "Drawing", "Animation", "Timeline",
        "Layer", "Scene", "Window", "Help" };

    QString menuTitle(const QString &name)
    {
        // No "&" mnemonics: Alt+letter shortcuts select tools (Alt+S Select, Alt+E Eraser...).
        static const QHash<QString, const char *> titles {
            { "File", QT_TRANSLATE_NOOP("wp::MainWindow", "File") },
            { "Edit", QT_TRANSLATE_NOOP("wp::MainWindow", "Edit") },
            { "View", QT_TRANSLATE_NOOP("wp::MainWindow", "View") },
            { "Drawing", QT_TRANSLATE_NOOP("wp::MainWindow", "Drawing") },
            { "Animation", QT_TRANSLATE_NOOP("wp::MainWindow", "Animation") },
            { "Timeline", QT_TRANSLATE_NOOP("wp::MainWindow", "Timeline") },
            { "Layer", QT_TRANSLATE_NOOP("wp::MainWindow", "Layer") },
            { "Scene", QT_TRANSLATE_NOOP("wp::MainWindow", "Scene") },
            { "Window", QT_TRANSLATE_NOOP("wp::MainWindow", "Window") },
            { "Help", QT_TRANSLATE_NOOP("wp::MainWindow", "Help") },
        };
        auto it = titles.constFind(name);
        return it == titles.cend() ? name
                                   : QCoreApplication::translate("wp::MainWindow", it.value());
    }

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , m_doc(new Document(this))
{
    setObjectName(QStringLiteral("mainWindow"));
    setAcceptDrops(true);
    setDockNestingEnabled(true);
    setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
    setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);
    setDockOptions(QMainWindow::AnimatedDocks | QMainWindow::AllowNestedDocks
        | QMainWindow::AllowTabbedDocks | QMainWindow::GroupedDragging);

    Preferences *prefs = Preferences::instance();
    m_doc->undoStack()->setUndoLimit(prefs->undoLimit());
    {
        // New scenes use the preferred defaults.
        auto scene = Scene::createDefault();
        scene->width = prefs->defaultWidth();
        scene->height = prefs->defaultHeight();
        scene->fps = prefs->defaultFps();
        scene->setFrameCount(prefs->defaultFrameCount());
        m_doc->resetScene(std::move(scene));
        OnionSkinSettings onion = m_doc->onionSkin();
        onion.previousColor = prefs->onionPreviousColor();
        onion.nextColor = prefs->onionNextColor();
        m_doc->setOnionSkin(onion);
    }

    m_playback = new PlaybackController(m_doc, this);
    setupCanvas();
    m_tools = new ToolManager(m_doc, m_canvas, this);
    m_canvas->setToolManager(m_tools);
    m_tools->createActions(this);
    m_tools->loadSettings();
    if (!m_tools->currentTool() && !m_tools->tools().isEmpty())
        m_tools->setCurrentTool(m_tools->tools().first());

    rebuildToolbar();
    setupDocks();
    setupMenus();
    setupStatusBar();

    connect(m_doc, &Document::modifiedChanged, this, &MainWindow::updateTitle);
    connect(m_doc, &Document::filePathChanged, this, &MainWindow::updateTitle);
    connect(m_doc, &Document::documentReset, this, &MainWindow::updateTitle);
    connect(m_tools, &ToolManager::message, this, &MainWindow::showStatus);
    connect(prefs, &Preferences::changed, this, [this](const QString &key) {
        if (key == QLatin1String("appearance/flatToolbar")
            || key == QLatin1String("appearance/uiScale"))
            rebuildToolbar();
        if (key == QLatin1String("editing/autosaveMinutes")) {
            const int minutes = Preferences::instance()->autosaveMinutes();
            if (minutes > 0)
                m_autosaveTimer.start(minutes * 60 * 1000);
            else
                m_autosaveTimer.stop();
        }
        if (key == QLatin1String("editing/undoLimit") && m_doc->undoStack()->count() == 0)
            m_doc->undoStack()->setUndoLimit(Preferences::instance()->undoLimit());
    });

    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this]() {
        // Re-fetch every icon in the new theme colours.
        for (Tool *t : m_tools->tools())
            if (QAction *a = m_tools->actionFor(t->id()))
                a->setIcon(icon(t->iconName()));
        for (const CommandInfo &cmd : CommandRegistry::commands())
            if (!cmd.icon.isEmpty())
                if (QAction *a = ActionManager::instance()->action(cmd.id))
                    a->setIcon(icon(cmd.icon));
        rebuildToolbar();
        m_canvas->invalidate();
    });

    connect(&m_autosaveTimer, &QTimer::timeout, this, &MainWindow::autosave);
    if (prefs->autosaveMinutes() > 0)
        m_autosaveTimer.start(prefs->autosaveMinutes() * 60 * 1000);

    {
        const QRect avail = screen() ? screen()->availableGeometry() : QRect(0, 0, 1440, 900);
        resize(std::min(1440, int(avail.width() * 0.92)), std::min(900, int(avail.height() * 0.9)));
    }
    m_defaultState = saveState();
    const QByteArray geometry = prefs->value("window/geometry").toByteArray();
    if (!geometry.isEmpty())
        restoreGeometry(geometry);
    m_workspace = prefs->value("window/workspace", "default").toString();
    const QByteArray state = prefs->value("window/state/" + m_workspace).toByteArray();
    if (!state.isEmpty())
        restoreState(state);
    updateTitle();
    m_canvas->setFocus();
}

MainWindow::~MainWindow() = default;

AppContext MainWindow::context() const
{
    AppContext ctx;
    ctx.doc = m_doc;
    ctx.tools = m_tools;
    ctx.canvas = m_canvas;
    ctx.playback = m_playback;
    ctx.window = const_cast<MainWindow *>(this);
    return ctx;
}

void MainWindow::setupCanvas()
{
    auto *central = new QWidget(this);
    auto *v = new QVBoxLayout(central);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    m_canvas = new CanvasView(m_doc, central);
    m_canvasBar = new CanvasBar(m_doc, m_canvas, central);
    v->addWidget(m_canvas, 1);
    v->addWidget(m_canvasBar);
    setCentralWidget(central);
}

void MainWindow::rebuildToolbar()
{
    if (!m_toolBar) {
        m_toolBar = new QToolBar(tr("Tools"), this);
        m_toolBar->setObjectName(QStringLiteral("toolsToolbar"));
        m_toolBar->setMovable(false);
        m_toolBar->setFloatable(false);
        addToolBar(Qt::LeftToolBarArea, m_toolBar);
    }
    m_toolBar->clear();
    const int iconSize = int(22 * Preferences::instance()->uiScale());
    m_toolBar->setIconSize(QSize(iconSize, iconSize));
    const bool flat = Preferences::instance()->flatToolbar();

    Tool::Category lastCategory = Tool::Category(-1);
    QToolButton *groupButton = nullptr;
    QMenu *groupMenu = nullptr;
    for (Tool *t : m_tools->tools()) {
        QAction *a = m_tools->actionFor(t->id());
        if (!a)
            continue;
        if (t->category() != lastCategory) {
            if (lastCategory != Tool::Category(-1))
                m_toolBar->addSeparator();
            lastCategory = t->category();
            groupButton = nullptr;
            groupMenu = nullptr;
        }
        if (flat) {
            m_toolBar->addAction(a);
            continue;
        }
        // Flyout: one button per category showing the last used tool; hold
        // or right-click it to pick another tool of the category.
        if (!groupButton) {
            groupButton = new QToolButton(m_toolBar);
            groupButton->setPopupMode(QToolButton::DelayedPopup);
            groupButton->setAutoRaise(true);
            groupButton->setIconSize(m_toolBar->iconSize());
            groupMenu = new QMenu(groupButton);
            groupButton->setMenu(groupMenu);
            groupButton->setDefaultAction(a);
            groupButton->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(groupButton, &QToolButton::customContextMenuRequested, groupButton,
                [groupButton]() { groupButton->showMenu(); });
            m_toolBar->addWidget(groupButton);
        }
        groupMenu->addAction(a);
        QToolButton *button = groupButton;
        connect(a, &QAction::triggered, button, [button, a]() {
            if (button->defaultAction() != a)
                button->setDefaultAction(a);
        });
        if (a->isChecked())
            button->setDefaultAction(a);
        if (groupMenu->actions().size() > 1) {
            // Small corner triangle hints that the button holds more tools.
            button->setToolTip(button->defaultAction()->toolTip() + tr("\nHold for more tools"));
        }
    }
}

void MainWindow::setupDocks()
{
    const AppContext ctx = context();
    QHash<QString, QDockWidget *> firstInGroup;
    for (const PanelInfo &info : PanelRegistry::panels()) {
        if (!info.create)
            continue;
        auto *dock = new QDockWidget(QCoreApplication::translate("wp::Panels", info.title), this);
        dock->setObjectName(QStringLiteral("dock_") + info.id);
        dock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable
            | QDockWidget::DockWidgetClosable);
        QWidget *content = info.create(ctx, dock);
        if (!content) {
            delete dock;
            continue;
        }
        dock->setWidget(content);
        if (!info.tabGroup.isEmpty() && firstInGroup.contains(info.tabGroup)) {
            tabifyDockWidget(firstInGroup.value(info.tabGroup), dock);
        } else {
            addDockWidget(info.area, dock);
            if (!info.tabGroup.isEmpty())
                firstInGroup.insert(info.tabGroup, dock);
        }
        dock->setVisible(info.visibleByDefault);
        m_docks.insert(info.id, dock);
    }
    // Raise the first panel of each tab group.
    for (QDockWidget *d : firstInGroup)
        d->raise();
    // Comfortable default sizes: panels at the side wide enough for option
    // forms, timeline tall enough for a few layers.
    for (QDockWidget *d : m_docks)
        if (dockWidgetArea(d) == Qt::RightDockWidgetArea
            || dockWidgetArea(d) == Qt::LeftDockWidgetArea)
            d->setMinimumWidth(240);
    QList<QDockWidget *> side, bottom;
    for (QDockWidget *d : firstInGroup) {
        const Qt::DockWidgetArea area = dockWidgetArea(d);
        if (area == Qt::RightDockWidgetArea)
            side << d;
        else if (area == Qt::BottomDockWidgetArea)
            bottom << d;
    }
    if (!side.isEmpty())
        resizeDocks(side, QList<int>(side.size(), 320), Qt::Horizontal);
    if (!bottom.isEmpty())
        resizeDocks(bottom, QList<int>(bottom.size(), 250), Qt::Vertical);
}

QMenu *MainWindow::menuFor(const QString &path)
{
    if (QMenu *m = m_menus.value(path))
        return m;
    const int slash = path.lastIndexOf(QLatin1Char('/'));
    QMenu *menu = nullptr;
    if (slash < 0) {
        menu = menuBar()->addMenu(menuTitle(path));
    } else {
        QMenu *parent = menuFor(path.left(slash));
        menu = parent->addMenu(
            QCoreApplication::translate("wp::Commands", path.mid(slash + 1).toUtf8().constData()));
    }
    menu->setObjectName(QStringLiteral("menu_") + path);
    connect(menu, &QMenu::aboutToShow, this, [this, menu]() { updateMenuStates(menu); });
    m_menus.insert(path, menu);
    return menu;
}

void MainWindow::setupMenus()
{
    for (const char *name : kMenuOrder)
        menuFor(QString::fromLatin1(name));

    const AppContext ctx = context();
    QHash<QString, int> lastGroup;
    for (const CommandInfo &cmd : CommandRegistry::commands()) {
        QMenu *menu = menuFor(cmd.menu);
        const int group = cmd.order / 100;
        if (lastGroup.contains(cmd.menu) && lastGroup.value(cmd.menu) != group)
            menu->addSeparator();
        lastGroup.insert(cmd.menu, group);

        const QString category = cmd.menu.section(QLatin1Char('/'), 0, 0);
        QAction *a = ActionManager::instance()->add(cmd.id,
            QCoreApplication::translate("wp::Commands", cmd.text), cmd.shortcut.resolve(),
            QCoreApplication::translate("wp::MainWindow", category.toUtf8().constData()), this);
        if (!cmd.icon.isEmpty())
            a->setIcon(icon(cmd.icon));
        if (cmd.checked)
            a->setCheckable(true);
        a->setProperty("wpCommand", cmd.id);
        auto run = cmd.run;
        auto checked = cmd.checked;
        connect(a, &QAction::triggered, this, [this, run, checked, a]() {
            if (run)
                run(context());
            if (checked)
                a->setChecked(checked(context()));
        });
        menu->addAction(a);
        addAction(a); // Shortcuts work even when the menu bar is hidden
        if (cmd.id == QLatin1String("file.open")) {
            m_recentMenu = menu->addMenu(tr("Open &Recent"));
            connect(m_recentMenu, &QMenu::aboutToShow, this, &MainWindow::updateRecentMenu);
        }
        Q_UNUSED(ctx);
    }

    // Tools menu entries (under Drawing > Tools) for discoverability.
    QMenu *toolsMenu = menuFor(QStringLiteral("Drawing/Tools"));
    Tool::Category last = Tool::Category(-1);
    for (Tool *t : m_tools->tools()) {
        if (t->category() != last && last != Tool::Category(-1))
            toolsMenu->addSeparator();
        last = t->category();
        if (QAction *a = m_tools->actionFor(t->id())) {
            toolsMenu->addAction(a);
            addAction(a);
        }
    }

    // Window menu: panels and workspaces.
    QMenu *window = menuFor(QStringLiteral("Window"));
    window->addSeparator();
    QStringList ids = m_docks.keys();
    std::sort(ids.begin(), ids.end(), [this](const QString &a, const QString &b) {
        return m_docks[a]->windowTitle() < m_docks[b]->windowTitle();
    });
    for (const QString &id : ids) {
        QAction *toggle = m_docks[id]->toggleViewAction();
        toggle->setObjectName(QStringLiteral("panel.") + id);
        window->addAction(toggle);
    }
    window->addSeparator();
    QMenu *workspaces = window->addMenu(tr("&Workspace"));
    auto *group = new QActionGroup(workspaces);
    const QList<QPair<QString, QString>> spaces { { "default", tr("Default") },
        { "drawing", tr("Drawing") }, { "animation", tr("Animation") } };
    for (const auto &ws : spaces) {
        QAction *a = workspaces->addAction(ws.second);
        a->setCheckable(true);
        a->setChecked(ws.first == m_workspace);
        group->addAction(a);
        const QString name = ws.first;
        connect(a, &QAction::triggered, this, [this, name]() { applyWorkspace(name); });
    }
    workspaces->addSeparator();
    workspaces->addAction(tr("Save Workspace"), this, &MainWindow::saveWorkspace);
    workspaces->addAction(tr("Reset Workspace"), this, &MainWindow::resetLayout);

    QAction *flat = window->addAction(tr("Flat Tools Toolbar"));
    flat->setCheckable(true);
    flat->setChecked(Preferences::instance()->flatToolbar());
    connect(flat, &QAction::toggled, this,
        [](bool on) { Preferences::instance()->setFlatToolbar(on); });
}

void MainWindow::updateMenuStates(QMenu *menu)
{
    const AppContext ctx = context();
    const QVector<CommandInfo> cmds = CommandRegistry::commands();
    for (QAction *a : menu->actions()) {
        const QString id = a->property("wpCommand").toString();
        if (id.isEmpty())
            continue;
        for (const CommandInfo &cmd : cmds) {
            if (cmd.id != id)
                continue;
            if (cmd.enabled)
                a->setEnabled(cmd.enabled(ctx));
            if (cmd.checked) {
                QSignalBlocker b(a);
                a->setChecked(cmd.checked(ctx));
            }
            break;
        }
    }
}

void MainWindow::setupStatusBar()
{
    m_frameLabel = new QLabel(this);
    m_frameLabel->setProperty("dim", true);
    m_posLabel = new QLabel(this);
    m_posLabel->setProperty("dim", true);
    m_posLabel->setMinimumWidth(140);
    statusBar()->addPermanentWidget(m_frameLabel);
    statusBar()->addPermanentWidget(m_posLabel);
    statusBar()->setSizeGripEnabled(false);
    auto updateFrame = [this]() {
        m_frameLabel->setText(tr("Frame %1 / %2  ·  %3 fps")
                                  .arg(m_doc->currentFrame() + 1)
                                  .arg(m_doc->scene().frameCount)
                                  .arg(m_doc->scene().fps));
    };
    connect(m_doc, &Document::currentFrameChanged, this, updateFrame);
    connect(m_doc, &Document::sceneSettingsChanged, this, updateFrame);
    connect(m_doc, &Document::documentReset, this, updateFrame);
    updateFrame();
    connect(m_canvas, &CanvasView::hoverPositionChanged, this, [this](const QPointF &p) {
        m_posLabel->setText(
            QStringLiteral("X %1  Y %2").arg(p.x(), 0, 'f', 1).arg(-p.y(), 0, 'f', 1));
    });
    connect(m_tools, &ToolManager::currentToolChanged, this, [this](Tool *t) {
        if (t && !t->description().isEmpty())
            showStatus(t->name() + QStringLiteral(" — ") + t->description(), 4000);
    });
}

void MainWindow::showStatus(const QString &message, int timeoutMs)
{
    statusBar()->showMessage(message, timeoutMs);
}

void MainWindow::updateTitle()
{
    const QString path = m_doc->filePath();
    const QString name = path.isEmpty() ? tr("Untitled") : QFileInfo(path).completeBaseName();
    setWindowTitle(QStringLiteral("%1%2 — WiderPro").arg(name, m_doc->isModified() ? "*" : ""));
}

void MainWindow::updateRecentMenu()
{
    m_recentMenu->clear();
    const QStringList files = Preferences::instance()->recentFiles();
    for (const QString &f : files) {
        QAction *a = m_recentMenu->addAction(QFileInfo(f).fileName());
        a->setToolTip(f);
        a->setStatusTip(f);
        connect(a, &QAction::triggered, this, [this, f]() {
            if (maybeSave())
                openFile(f);
        });
    }
    if (files.isEmpty())
        m_recentMenu->addAction(tr("No recent files"))->setEnabled(false);
    m_recentMenu->addSeparator();
    m_recentMenu->addAction(
        tr("Clear Recent Files"), this, []() { Preferences::instance()->clearRecentFiles(); });
}

// ---------------------------------------------------------------------------
// Files

void MainWindow::newScene()
{
    if (!maybeSave())
        return;
    Preferences *prefs = Preferences::instance();
    auto scene = Scene::createDefault();
    scene->width = prefs->defaultWidth();
    scene->height = prefs->defaultHeight();
    scene->fps = prefs->defaultFps();
    scene->setFrameCount(prefs->defaultFrameCount());
    m_doc->resetScene(std::move(scene));
    showStatus(tr("New scene"));
}

bool MainWindow::openFile(const QString &path)
{
    QString error;
    // Offer the autosave if it is newer than the file.
    QString source = path;
    const QString backup = path + QStringLiteral(".autosave");
    if (QFileInfo::exists(backup)
        && QFileInfo(backup).lastModified() > QFileInfo(path).lastModified()) {
        const auto answer = QMessageBox::question(this, tr("Recover Autosave"),
            tr("An autosaved version of this scene is newer than the saved file. Open the autosave "
               "instead?"));
        if (answer == QMessageBox::Yes)
            source = backup;
    }
    std::unique_ptr<Scene> scene = io::loadScene(source, &error);
    if (!scene) {
        QMessageBox::warning(this, tr("Open Scene"),
            tr("Could not open %1.\n%2").arg(QFileInfo(path).fileName(), error));
        return false;
    }
    m_playback->stop();
    m_doc->resetScene(std::move(scene), path);
    if (source != path)
        m_doc->undoStack()->resetClean(); // Recovered content is unsaved
    Preferences::instance()->addRecentFile(path);
    Preferences::instance()->setLastDirectory(QFileInfo(path).absolutePath());
    showStatus(tr("Opened %1").arg(QFileInfo(path).fileName()));
    return true;
}

void MainWindow::openDialog()
{
    if (!maybeSave())
        return;
    const QString path = QFileDialog::getOpenFileName(this, tr("Open Scene"),
        Preferences::instance()->lastDirectory(),
        tr("WiderPro Scenes (*.%1);;All Files (*)").arg(io::kProjectExtension));
    if (!path.isEmpty())
        openFile(path);
}

bool MainWindow::save()
{
    if (m_doc->filePath().isEmpty())
        return saveAs();
    QString error;
    m_doc->scene().name = QFileInfo(m_doc->filePath()).completeBaseName();
    if (!io::saveScene(m_doc->scene(), m_doc->filePath(), &error)) {
        QMessageBox::warning(
            this, tr("Save Scene"), tr("Could not save the scene.\n%1").arg(error));
        return false;
    }
    m_doc->markSaved();
    QFile::remove(m_doc->filePath() + QStringLiteral(".autosave"));
    Preferences::instance()->addRecentFile(m_doc->filePath());
    showStatus(tr("Saved %1").arg(QFileInfo(m_doc->filePath()).fileName()));
    return true;
}

bool MainWindow::saveAs()
{
    QString suggested = m_doc->filePath();
    if (suggested.isEmpty())
        suggested
            = QDir(Preferences::instance()->lastDirectory())
                  .filePath(m_doc->scene().name + QStringLiteral(".") + io::kProjectExtension);
    QString path = QFileDialog::getSaveFileName(this, tr("Save Scene As"), suggested,
        tr("WiderPro Scenes (*.%1)").arg(io::kProjectExtension));
    if (path.isEmpty())
        return false;
    if (QFileInfo(path).suffix().isEmpty())
        path += QStringLiteral(".") + io::kProjectExtension;
    m_doc->setFilePath(path);
    Preferences::instance()->setLastDirectory(QFileInfo(path).absolutePath());
    return save();
}

bool MainWindow::maybeSave()
{
    if (!m_doc->isModified())
        return true;
    const auto answer = QMessageBox::warning(this, tr("Unsaved Changes"),
        tr("Save changes to this scene before closing it?"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Save)
        return save();
    return answer == QMessageBox::Discard;
}

void MainWindow::autosave()
{
    if (!m_doc->isModified())
        return;
    QString path = m_doc->filePath();
    if (path.isEmpty()) {
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        QDir().mkpath(dir);
        path = QDir(dir).filePath(QStringLiteral("Untitled.%1").arg(io::kProjectExtension));
    }
    QString error;
    if (io::saveScene(m_doc->scene(), path + QStringLiteral(".autosave"), &error))
        showStatus(tr("Autosaved"), 1500);
}

// ---------------------------------------------------------------------------
// Workspaces

void MainWindow::saveWorkspace()
{
    Preferences::instance()->setValue("window/state/" + m_workspace, saveState());
    showStatus(tr("Workspace saved"));
}

void MainWindow::applyWorkspace(const QString &name)
{
    saveWorkspace();
    m_workspace = name;
    Preferences::instance()->setValue("window/workspace", name);
    const QByteArray state = Preferences::instance()->value("window/state/" + name).toByteArray();
    if (!state.isEmpty()) {
        restoreState(state);
        return;
    }
    // Built-in presets.
    restoreState(m_defaultState);
    auto show = [this](const QString &id, bool on) {
        if (QDockWidget *d = m_docks.value(id))
            d->setVisible(on);
    };
    if (name == QLatin1String("drawing")) {
        show("timeline", false);
        show("xsheet", false);
        show("functions", false);
        show("reference", true);
        show("onionskin", true);
    } else if (name == QLatin1String("animation")) {
        show("timeline", true);
        show("xsheet", true);
        show("functions", true);
        show("substitutions", true);
    }
}

void MainWindow::resetLayout()
{
    Preferences::instance()->settings().remove("window/state/" + m_workspace);
    restoreState(m_defaultState);
    applyWorkspace(m_workspace);
}

void MainWindow::showPanel(const QString &id)
{
    if (QDockWidget *d = m_docks.value(id)) {
        d->show();
        d->raise();
    }
}

// ---------------------------------------------------------------------------
// Events

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (!maybeSave()) {
        event->ignore();
        return;
    }
    m_playback->stop();
    m_tools->saveSettings();
    Preferences *prefs = Preferences::instance();
    prefs->setValue("window/geometry", saveGeometry());
    prefs->setValue("window/state/" + m_workspace, saveState());
    prefs->settings().sync();
    event->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls())
        event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    for (const QUrl &url : event->mimeData()->urls()) {
        const QString path = url.toLocalFile();
        if (path.endsWith(QStringLiteral(".") + io::kProjectExtension, Qt::CaseInsensitive)) {
            if (maybeSave())
                openFile(path);
            return;
        }
    }
    // Other files (images...) are handled by the import command if present.
    if (QAction *import = ActionManager::instance()->action(QStringLiteral("file.importDropped"))) {
        import->setData(event->mimeData()->urls().isEmpty()
                ? QString()
                : event->mimeData()->urls().first().toLocalFile());
        import->trigger();
    }
}

} // namespace wp
