#include "app/MainWindow.h"
#include "io/clip/ClipProgress.h"
#include "io/clip/ClipScene.h"

#include "app/ActionManager.h"
#include "app/CommandRegistry.h"
#include "app/PlaybackController.h"
#include "app/Preferences.h"
#include "app/shell/CanvasOnlyMode.h"
#include "app/Theme.h"
#include "app/cspui/PanelStrip.h"
#include "app/cspui/ToolSliders.h"
#include "app/shell/CanvasInteraction.h"
#include "app/shell/CommandPalette.h"
#include "app/shell/CutInfoDialog.h"
#include "app/shell/DockTitleBar.h"
#include "app/shell/PageManager.h"
#include "app/shell/RadialMenu.h"
#include "app/shell/RailWidgets.h"
#include "app/shell/ToolOptionsBar.h"
#include "app/shell/TopBar.h"
#include "app/welcome/ScenePresets.h"
#include "app/welcome/WelcomeDialog.h"
#include "canvas/CanvasBar.h"
#include "widgets/ClipBox.h"
#include "canvas/CanvasView.h"
#include "render/gpu/Presentation.h"
#include "core/Document.h"
#include "io/package/Package.h"
#include "io/ProjectIO.h"
#include "io/ProjectProgress.h"
#include "io/FileObjects.h"
#include "tools/ToolManager.h"
#include "tools/inkpaint/FillOps.h"
#include "version.h"

#include <memory>

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QScreen>
#include <QStandardPaths>
#include <QStatusBar>
#include <QThread>
#include <QThreadPool>
#include <QTemporaryFile>
#include <QToolBar>
#include <QToolButton>
#include <QUndoStack>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

namespace wp {

namespace {

    const char *const kMenuOrder[] = { "File", "Edit", "View", "Drawing", "Animation", "Timeline",
        "Layer", "Selection", "Scene", "Window", "Help" };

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
            { "Selection", QT_TRANSLATE_NOOP("wp::MainWindow", "Selection") },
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
    connect(m_playback, &PlaybackController::layerFrameOverride, m_canvas,
        &CanvasView::setFrameOverride);
    m_tools = new ToolManager(m_doc, m_canvas, this);
    m_canvas->setToolManager(m_tools);
    m_toolSliders->setToolManager(m_tools);
    m_tools->createActions(this);
    m_tools->loadSettings();
    if (!m_tools->currentTool() && !m_tools->tools().isEmpty())
        m_tools->setCurrentTool(m_tools->tools().first());

    {
        // Tool options bar above the canvas; canvas gestures (radial menu, quick resize).
        m_optionsBar = new ToolOptionsBar(m_tools, centralWidget());
        static_cast<QVBoxLayout *>(centralWidget()->layout())->insertWidget(0, m_optionsBar);
        connect(m_optionsBar, &ToolOptionsBar::toolPropertiesRequested, this,
            [this]() { showPanel(QStringLiteral("toolproperties")); });
        m_interaction = new CanvasInteraction(m_canvas, m_tools, &prefs->settings(), this);
    }

    rebuildToolbar();
    setupDocks();
    setupTopBar();
    setupMenus();
    setupStatusBar();

    connect(m_doc, &Document::modifiedChanged, this, &MainWindow::updateTitle);
    connect(m_doc, &Document::filePathChanged, this, &MainWindow::updateTitle);
    connect(m_doc, &Document::documentReset, this, &MainWindow::updateTitle);
    // A running autosave belongs to the scene that was just closed.
    connect(m_doc, &Document::documentReset, this, [this] { finishAutosave(true); });
    connect(m_doc, &Document::sceneSettingsChanged, this, &MainWindow::updateTitle);
    // The undo stack is cleared on every new/opened scene: apply the preferred limit then.
    connect(m_doc, &Document::documentReset, this, [this]() {
        if (m_doc->undoStack()->count() == 0)
            m_doc->undoStack()->setUndoLimit(Preferences::instance()->undoLimit());
    });
    connect(m_tools, &ToolManager::message, this, &MainWindow::showStatus);
    // "New drawings overwrite following cells" is a preference, applied to every scene.
    auto applyOverwrite = [this]() {
        ViewOptions v = m_doc->viewOptions();
        const bool want = Preferences::instance()->overwriteCells();
        if (v.overwriteCells != want) {
            v.overwriteCells = want;
            m_doc->setViewOptions(v);
        }
    };
    applyOverwrite();
    connect(m_doc, &Document::documentReset, this, applyOverwrite);
    auto applyHoldFlip = [this]() {
        m_canvas->setHoldFlipKey(QKeySequence(Preferences::instance()->flipHoldKey()));
    };
    applyHoldFlip();
    m_canvas->setHoldFlipSettings([this]() {
        FlipSettings s;
        s.fps = m_doc->scene().fps;
        s.filter = m_playback->markFilter();
        const CellSelection &sel = m_doc->cellSelection();
        if (!sel.isEmpty() && sel.to > sel.from && sel.layers.contains(m_doc->currentLayerUid())) {
            s.source = FlipSettings::Source::Range;
            s.rangeFrom = sel.from;
            s.rangeTo = sel.to;
        }
        return s;
    });
    connect(prefs, &Preferences::changed, this, [this, applyOverwrite, applyHoldFlip](const QString &key) {
        if (key == QLatin1String("editing/overwriteCells"))
            applyOverwrite();
        if (key == QLatin1String("editing/flipHoldKey"))
            applyHoldFlip();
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
    // Clip Studio style icon strips at the window edges (outside the docks).
    m_rightStrip = new PanelStrip(
        this, Qt::RightDockWidgetArea, &m_docks, &prefs->settings(), this);
    addToolBar(Qt::RightToolBarArea, m_rightStrip);
    m_leftStrip = new PanelStrip(this, Qt::LeftDockWidgetArea, &m_docks, &prefs->settings(), this);
    if (m_leftStrip->hasPanels())
        addToolBar(Qt::LeftToolBarArea, m_leftStrip);
    else {
        delete m_leftStrip;
        m_leftStrip = nullptr;
    }
    m_defaultState = saveState();
    const QByteArray geometry = prefs->value("window/geometry").toByteArray();
    if (!geometry.isEmpty())
        restoreGeometry(geometry);
    m_pages = new PageManager(this, &m_docks, &prefs->settings(), this);
    m_pages->setBaseState(m_defaultState);
    m_topBar->setPages(m_pages->pages());
    connect(m_pages, &PageManager::pageChanged, m_topBar, &TopBar::setCurrentPage);
    m_pages->activate(PageManager::storedCurrentPage(prefs->settings()));
    m_rightStrip->restoreCollapsed();
    if (m_leftStrip)
        m_leftStrip->restoreCollapsed();
    updateTitle();
    updateCutChip();
    m_canvas->setFocus();

    // Start screen when no scene was given on the command line.
    QTimer::singleShot(0, this, [this]() {
        if (property("mcpStartup").toBool() || QGuiApplication::platformName() == QLatin1String("offscreen"))
            return;
        if (!Preferences::instance()->value("welcome/showOnStartup", true).toBool())
            return;
        if (!m_doc->filePath().isEmpty() || m_doc->isModified())
            return;
        showWelcome();
    });
}

MainWindow::~MainWindow()
{
    finishAutosave(true);
}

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
    // Brush size / opacity sliders (bound to the tool manager once it exists)
    // sit between the tool rail and the canvas.
    auto *row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    m_toolSliders = new ToolSliders(nullptr, central);
    row->addWidget(m_toolSliders);
    const auto options = gpu::Options::load();
    const auto devices = options.enabled && !gpu::supportedApis().isEmpty() ? gpu::detect() : gpu::Hardware();
    if (auto *surface = gpu::Presentation::create(central, devices, options)) {
        surface->attach(m_canvas);
        row->addWidget(surface, 1);
    } else {
        row->addWidget(m_canvas, 1);
    }
    v->addLayout(row, 1);
    // Clipped when narrow, so it never widens the canvas column.
    v->addWidget(new ClipBox(m_canvasBar, central));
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
    if (m_chips)
        m_chips->deleteLater();
    m_chips = nullptr;
    m_toolBar->clear();
    const int iconSize = int(22 * Preferences::instance()->uiScale());
    m_toolBar->setIconSize(QSize(iconSize, iconSize));
    const bool flat = Preferences::instance()->flatToolbar();
    constexpr int kRailButton = 36;

    Tool::Category lastCategory = Tool::Category(-1);
    FlyoutToolButton *groupButton = nullptr;
    QMenu *groupMenu = nullptr;
    QVector<FlyoutToolButton *> groups;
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
            if (auto *b = qobject_cast<QToolButton *>(m_toolBar->widgetForAction(a)))
                b->setFixedSize(kRailButton, kRailButton);
            continue;
        }
        // Flyout: one button per category showing the last used tool; hold
        // or right-click it to pick another tool of the category.
        if (!groupButton) {
            groupButton = new FlyoutToolButton(m_toolBar);
            groupButton->setPopupMode(QToolButton::DelayedPopup);
            groupButton->setAutoRaise(true);
            groupButton->setIconSize(m_toolBar->iconSize());
            groupButton->setFixedSize(kRailButton, kRailButton);
            groupMenu = new QMenu(groupButton);
            groupButton->setMenu(groupMenu);
            groupButton->setDefaultAction(a);
            groupButton->setContextMenuPolicy(Qt::CustomContextMenu);
            FlyoutToolButton *gb = groupButton;
            connect(groupButton, &QToolButton::customContextMenuRequested, groupButton,
                [gb]() { gb->showMenu(); });
            m_toolBar->addWidget(groupButton);
            groups << groupButton;
            // Tools chosen elsewhere (radial menu, command palette, shortcuts)
            // show up on their flyout button too.
            QMenu *menu = groupMenu;
            connect(m_tools, &ToolManager::currentToolChanged, gb, [this, gb, menu](Tool *tool) {
                if (!tool)
                    return;
                QAction *act = m_tools->actionFor(tool->id());
                if (act && menu->actions().contains(act) && gb->defaultAction() != act)
                    gb->setDefaultAction(act);
            });
        }
        groupMenu->addAction(a);
        QToolButton *button = groupButton;
        connect(a, &QAction::triggered, button, [button, a]() {
            if (button->defaultAction() != a)
                button->setDefaultAction(a);
        });
        if (a->isChecked())
            button->setDefaultAction(a);
    }
    for (FlyoutToolButton *g : groups) {
        const bool more = g->menu() && g->menu()->actions().size() > 1;
        g->setHasFlyout(more);
        if (more)
            g->setToolTip(g->defaultAction()->toolTip() + tr("\nHold for more tools"));
    }

    // Foreground / background colour chips at the bottom of the rail.
    auto *spacer = new QWidget(m_toolBar);
    spacer->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    m_toolBar->addWidget(spacer);
    m_chips = new ColourChips(m_doc, m_toolBar);
    connect(m_chips, &ColourChips::clicked, this,
        [this]() { showPanel(QStringLiteral("colour")); });
    m_toolBar->addWidget(m_chips);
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
        dock->setTitleBarWidget(new DockTitleBar(dock));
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
        menu = m_topBar->menuBar()->addMenu(menuTitle(path));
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
    QMenu *radial = window->addMenu(tr("Radial Menu"));
    for (int i = 0; i < RadialSlots::kCount; ++i)
        radial->addAction(tr("Assign Current Tool to Slot %1").arg(i + 1), this,
            [this, i]() { m_interaction->assignCurrentToolToSlot(i); });
    radial->addSeparator();
    radial->addAction(tr("Reset Radial Menu"), this, [this]() { m_interaction->resetRadialSlots(); });

    if (QAction *palette = ActionManager::instance()->action(QStringLiteral("shell.palette"))) {
        auto updateHint = [this, palette]() {
            m_topBar->setPaletteHint(palette->shortcut().toString(QKeySequence::NativeText));
        };
        connect(ActionManager::instance(), &ActionManager::shortcutsChanged, this, updateHint);
        updateHint();
    }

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

void MainWindow::setupTopBar()
{
    m_topBar = new TopBar(this);
    setMenuWidget(m_topBar);
    connect(m_topBar, &TopBar::pageRequested, this, &MainWindow::switchPage);
    connect(m_topBar, &TopBar::paletteRequested, this, &MainWindow::showCommandPalette);
    connect(m_topBar, &TopBar::cutInfoRequested, this, &MainWindow::showCutInfo);
    connect(m_topBar, &TopBar::settingsRequested, this, []() {
        if (QAction *a = ActionManager::instance()->action(QStringLiteral("edit.preferences")))
            a->trigger();
    });
    QUndoStack *stack = m_doc->undoStack();
    connect(m_topBar, &TopBar::undoRequested, stack, &QUndoStack::undo);
    connect(m_topBar, &TopBar::redoRequested, stack, &QUndoStack::redo);
    auto refreshUndo = [this, stack]() {
        m_topBar->setUndoState(
            stack->canUndo(), stack->undoText(), stack->canRedo(), stack->redoText());
    };
    connect(stack, &QUndoStack::indexChanged, this, refreshUndo);
    connect(stack, &QUndoStack::canUndoChanged, this, refreshUndo);
    connect(stack, &QUndoStack::canRedoChanged, this, refreshUndo);
    connect(stack, &QUndoStack::undoTextChanged, this, refreshUndo);
    connect(stack, &QUndoStack::redoTextChanged, this, refreshUndo);
    refreshUndo();

    connect(m_doc, &Document::cutInfoChanged, this, &MainWindow::updateCutChip);
    connect(m_doc, &Document::documentReset, this, &MainWindow::updateCutChip);
    connect(m_doc, &Document::filePathChanged, this, &MainWindow::updateCutChip);
}

void MainWindow::updateCutChip()
{
    if (!m_topBar)
        return;
    const QString path = m_doc->filePath();
    QString name = path.isEmpty() ? m_doc->scene().name : QFileInfo(path).completeBaseName();
    if (name.isEmpty())
        name = tr("Untitled");
    m_topBar->setCutText(name, CutInfoDialog::chipText(m_doc->scene().cut));
}

void MainWindow::showCutInfo()
{
    CutInfoDialog dlg(m_doc, this);
    dlg.exec();
}

void MainWindow::swapColours()
{
    if (m_chips && !m_chips->swap())
        showStatus(tr("No background colour yet: pick another colour first"), 2500);
}

void MainWindow::updateAllMenuStates()
{
    for (QMenu *menu : std::as_const(m_menus))
        updateMenuStates(menu);
}

void MainWindow::showWelcome()
{
    WelcomeDialog dlg(this);
    dlg.exec();
    switch (dlg.action()) {
    case WelcomeDialog::Action::NewScene:
        newSceneFromPreset(dlg.preset());
        break;
    case WelcomeDialog::Action::OpenFile:
        if (maybeSave())
            openFile(dlg.path());
        break;
    case WelcomeDialog::Action::OpenDialog:
        openDialog();
        break;
    case WelcomeDialog::Action::None:
        break;
    }
    m_canvas->setFocus();
}

void MainWindow::showCommandPalette()
{
    updateAllMenuStates();
    ActionManager *am = ActionManager::instance();
    auto cleaned = [](QString text) {
        text.replace(QLatin1String("&&"), QLatin1String("\x01"));
        text.remove(QLatin1Char('&'));
        text.replace(QLatin1Char('\x01'), QLatin1Char('&'));
        return text;
    };
    QVector<PaletteEntry> entries;
    for (const ActionManager::Info &info : am->all()) {
        QAction *a = info.action;
        // Tools and pages get their own entries below.
        if (!a || info.id.startsWith(QLatin1String("tool."))
            || info.id.startsWith(QLatin1String("shell.page.")))
            continue;
        PaletteEntry e;
        e.key = QStringLiteral("action:") + info.id;
        e.title = cleaned(a->text());
        if (e.title.isEmpty())
            continue;
        e.category = info.category;
        e.shortcut = a->shortcut().toString(QKeySequence::NativeText);
        e.kind = PaletteEntry::Kind::Action;
        e.enabled = a->isEnabled();
        e.icon = a->icon();
        entries.push_back(e);
    }
    for (Tool *t : m_tools->tools()) {
        PaletteEntry e;
        e.key = QStringLiteral("tool:") + t->id();
        e.title = t->name();
        e.category = tr("Tools");
        if (QAction *a = m_tools->actionFor(t->id()))
            e.shortcut = a->shortcut().toString(QKeySequence::NativeText);
        e.kind = PaletteEntry::Kind::Tool;
        e.icon = icon(t->iconName());
        entries.push_back(e);
    }
    for (auto it = m_docks.cbegin(); it != m_docks.cend(); ++it) {
        PaletteEntry e;
        e.key = QStringLiteral("panel:") + it.key();
        e.title = tr("Show %1").arg(it.value()->windowTitle());
        e.category = tr("Panels");
        e.kind = PaletteEntry::Kind::Panel;
        entries.push_back(e);
    }
    for (const PageDef &page : m_pages->pages()) {
        PaletteEntry e;
        e.key = QStringLiteral("page:") + page.id;
        e.title = tr("Go to %1 page").arg(page.title);
        e.category = tr("Pages");
        if (QAction *a = am->action(QStringLiteral("shell.page.") + page.id))
            e.shortcut = a->shortcut().toString(QKeySequence::NativeText);
        e.kind = PaletteEntry::Kind::Page;
        entries.push_back(e);
    }

    if (!m_palette) {
        m_palette = new CommandPalette(this);
        connect(m_palette, &CommandPalette::entryActivated, this, [this](const PaletteEntry &e) {
            Preferences *prefs = Preferences::instance();
            prefs->setValue("shell/recentCommands",
                pushRecentKey(prefs->value("shell/recentCommands").toStringList(), e.key));
            const QString id = e.key.section(QLatin1Char(':'), 1);
            switch (e.kind) {
            case PaletteEntry::Kind::Action:
                if (QAction *a = ActionManager::instance()->action(id); a && a->isEnabled())
                    a->trigger();
                break;
            case PaletteEntry::Kind::Tool:
                m_tools->setCurrentTool(id);
                break;
            case PaletteEntry::Kind::Panel:
                showPanel(id);
                break;
            case PaletteEntry::Kind::Page:
                switchPage(id);
                break;
            }
        });
    }
    m_palette->setEntries(
        entries, Preferences::instance()->value("shell/recentCommands").toStringList());
    m_palette->popup(this);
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
    const auto &scene = m_doc->scene();
    const auto timeline = scene.otherTimelines.empty() ? QString()
        : QStringLiteral("  /  ") + scene.timelineName;
    setWindowTitle(QStringLiteral("%1%2%3 — WiderPro").arg(name, m_doc->isModified() ? "*" : "", timeline));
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

void MainWindow::newSceneFromPreset(const ScenePreset &preset)
{
    if (!maybeSave())
        return;
    auto scene = Scene::createDefault();
    scene->width = preset.width;
    scene->height = preset.height;
    scene->fps = preset.fps;
    scene->setFrameCount(preset.frameCount());
    m_playback->stop();
    m_doc->resetScene(std::move(scene));
    m_canvas->resetView();
    showStatus(tr("New scene: %1").arg(preset.name));
}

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
    if (path.endsWith(QStringLiteral(".wpkg"), Qt::CaseInsensitive)) {
        // A package bundles a scene with its assets; it opens untitled so
        // Save asks where to put the .wpro.
        QApplication::setOverrideCursor(Qt::WaitCursor);
        std::unique_ptr<Scene> scene = io::loadPackage(path, &error);
        QApplication::restoreOverrideCursor();
        if (!scene) {
            QMessageBox::warning(this, tr("Open Package"),
                tr("Could not open %1.\n%2").arg(QFileInfo(path).fileName(), error));
            return false;
        }
        m_playback->stop();
        m_doc->resetScene(std::move(scene));
        Preferences::instance()->addRecentFile(path);
        Preferences::instance()->setLastDirectory(QFileInfo(path).absolutePath());
        showStatus(tr("Opened package %1").arg(QFileInfo(path).fileName()));
        return true;
    }
    if (path.endsWith(QStringLiteral(".clip"), Qt::CaseInsensitive)) {
        // A Clip Studio document opens as a new, untitled scene.
        io::ClipImportReport report;
        io::clip::ClipDocument clipDoc;
        std::unique_ptr<Scene> scene;
        if (io::readClipFileWithProgress(this, path, &clipDoc, &error))
            scene = io::sceneFromClipDocument(clipDoc, path, &report, &error);
        if (!scene) {
            QMessageBox::warning(this, tr("Open Clip Studio Document"),
                tr("Could not open %1.\n%2").arg(QFileInfo(path).fileName(), error));
            return false;
        }
        m_playback->stop();
        m_doc->resetScene(std::move(scene));
        Preferences::instance()->setLastDirectory(QFileInfo(path).absolutePath());
        showStatus(tr("Opened %1 (%2 layers, %3 notes)")
                       .arg(QFileInfo(path).fileName())
                       .arg(report.layers)
                       .arg(report.warnings.size()));
        return true;
    }
    finishAutosave(true); // It may be writing the autosave of this same file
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
    std::unique_ptr<Scene> scene = io::loadSceneWithProgress(this, source, &error);
    if (!scene) {
        if (!error.isEmpty()) // Empty: the user cancelled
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
    // On a worker: a slow or offline drive can block a file check for a long time.
    auto linked = std::make_shared<io::LinkedFiles>();
    auto *check = QThread::create(
        [linked, sources = io::linkedFileSources(m_doc->scene()), path] {
            *linked = io::checkLinkedFiles(sources, path);
        });
    connect(check, &QThread::finished, check, &QObject::deleteLater);
    connect(check, &QThread::finished, this, [this, linked, path] {
        if (m_doc->filePath() != path)
            return; // Another scene was opened meanwhile.
        if (!linked->unchecked.isEmpty())
            showStatus(tr("%n linked file(s) on the network were not checked", "",
                           int(linked->unchecked.size())),
                6000);
        if (linked->missing.isEmpty())
            return;
        auto *warning = new QMessageBox(QMessageBox::Warning, tr("Missing Linked Files"),
            tr("%1 linked file(s) could not be found. The saved artwork is still available. "
               "Use Layer > File Object > Relink File Object to choose a new source.")
                .arg(linked->missing.size()),
            QMessageBox::Ok, this);
        warning->setAttribute(Qt::WA_DeleteOnClose);
        warning->setDetailedText(linked->missing.join(QLatin1Char('\n')));
        warning->open();
    });
    check->start();
    return true;
}

void MainWindow::openDialog()
{
    if (!maybeSave())
        return;
    const QString path = QFileDialog::getOpenFileName(this, tr("Open Scene"),
        Preferences::instance()->lastDirectory(),
        tr("WiderPro Scenes (*.%1 *.wpkg *.clip);;Clip Studio Documents (*.clip);;All Files (*)").arg(io::kProjectExtension));
    if (!path.isEmpty())
        openFile(path);
}

bool MainWindow::save()
{
    if (m_doc->filePath().isEmpty())
        return saveAs();
    return writeProject(m_doc->filePath(), false);
}

bool MainWindow::saveIncremental()
{
    if (m_doc->filePath().isEmpty())
        return saveAs();
    return writeProject(io::nextSavePath(m_doc->filePath()), true);
}

void MainWindow::clearOwnedAutosave()
{
    finishAutosave(true);
    if (m_untitledAutosave.isEmpty())
        return;
    QFile::remove(m_untitledAutosave);
    m_untitledAutosave.clear();
    m_untitledLock.reset();
}

bool MainWindow::writeProject(const QString &path, bool numbered)
{
    finishAutosave(true); // It must not write after this save removed its file
    const QFileInfo info(path);
    const auto oldName = m_doc->scene().name;
    m_doc->scene().name = info.completeBaseName();
    const quint64 savedState = m_doc->editSerial();
    QString error;
    bool saved = false;
    if (numbered) {
        // Publish the complete file with a non-replacing rename. If another
        // instance created the same number meanwhile, its file stays intact.
        QString tmp;
        {
            // Destroy the temporary handle before QSaveFile replaces it on Windows.
            QTemporaryFile staging(info.absolutePath() + QStringLiteral("/.widerpro-XXXXXX"));
            if (staging.open()) {
                tmp = staging.fileName();
                staging.setAutoRemove(false);
            } else {
                error = staging.errorString();
            }
        }
        if (!tmp.isEmpty()) {
            if (io::saveSceneWithProgress(this, m_doc->scene(), tmp, &error)) {
                QFile completed(tmp);
                saved = completed.rename(path);
                if (!saved)
                    error = completed.errorString();
            }
            if (!saved)
                QFile::remove(tmp);
        }
    } else {
        saved = io::saveSceneWithProgress(this, m_doc->scene(), path, &error);
    }
    if (!saved) {
        m_doc->scene().name = oldName;
        if (!error.isEmpty()) // Empty: the user cancelled
            QMessageBox::warning(
                this, tr("Save Scene"), tr("Could not save the scene.\n%1").arg(error));
        return false;
    }
    m_doc->setFilePath(path);
    // A script can edit the scene behind the progress dialog.
    if (m_doc->editSerial() == savedState)
        m_doc->markSaved();
    QFile::remove(path + QStringLiteral(".autosave"));
    clearOwnedAutosave();
    Preferences::instance()->addRecentFile(path);
    Preferences::instance()->setLastDirectory(info.absolutePath());
    std::shared_ptr<Scene> shown = m_doc->scene().snapshotForFrame(m_doc->currentFrame());
    fillops::detachScenePaths(*shown);
    QThreadPool::globalInstance()->start([shown, frame = m_doc->currentFrame(), path] {
        WelcomeDialog::saveThumbnail(*shown, frame, path);
    });
    showStatus(tr("Saved %1").arg(info.fileName()));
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
    return saveAsPath(path);
}

bool MainWindow::saveAsPath(const QString &path)
{
    return !path.isEmpty() && writeProject(path, false);
}

QString MainWindow::untitledAutosavePath()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(dir).filePath(QStringLiteral("Untitled.%1.autosave").arg(io::kProjectExtension));
}

// Every window autosaves unsaved scenes to a file of its own. A file left by a
// crash, or used by another running copy, is never overwritten.
QString MainWindow::claimUntitledAutosave()
{
    if (!m_untitledAutosave.isEmpty())
        return m_untitledAutosave;
    const QFileInfo base(untitledAutosavePath());
    QDir().mkpath(base.absolutePath());
    for (int n = 1; n < 1000; ++n) {
        const QString path = n == 1
            ? base.filePath()
            : base.dir().filePath(QStringLiteral("Untitled-%1.%2.autosave").arg(n).arg(io::kProjectExtension));
        auto lock = std::make_unique<QLockFile>(path + QStringLiteral(".lock"));
        lock->setStaleLockTime(0); // Only a program that ended loses its lock
        if (QFileInfo::exists(path) || !lock->tryLock(0) || QFileInfo::exists(path))
            continue;
        m_untitledAutosave = path;
        m_untitledLock = std::move(lock);
        break;
    }
    return m_untitledAutosave;
}

bool MainWindow::recoverUntitledAutosave(bool prompt)
{
    const QDir dir = QFileInfo(untitledAutosavePath()).dir();
    const auto files = dir.entryInfoList(
        { QStringLiteral("Untitled*.%1.autosave").arg(io::kProjectExtension) }, QDir::Files,
        QDir::Time);
    for (const QFileInfo &file : files) {
        const QString backup = file.filePath();
        auto lock = std::make_unique<QLockFile>(backup + QStringLiteral(".lock"));
        lock->setStaleLockTime(0);
        if (!lock->tryLock(0))
            continue; // Another running copy is using it
        if (prompt
            && QMessageBox::question(this, tr("Recover Autosave"),
                   tr("An autosaved copy of an unsaved scene from %1 was found. Open it?")
                       .arg(QLocale().toString(file.lastModified(), QLocale::ShortFormat)))
                != QMessageBox::Yes) {
            QFile::remove(backup);
            continue;
        }
        QString error;
        std::unique_ptr<Scene> scene = io::loadSceneWithProgress(this, backup, &error);
        if (!scene) {
            if (!error.isEmpty())
                QMessageBox::warning(
                    this, tr("Open Scene"), tr("Could not open the autosave.\n%1").arg(error));
            continue;
        }
        clearOwnedAutosave();
        m_playback->stop();
        m_doc->resetScene(std::move(scene));
        m_untitledAutosave = backup;
        m_untitledLock = std::move(lock);
        m_doc->undoStack()->resetClean(); // Recovered content is unsaved
        return true;
    }
    return false;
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

// Runs in the background from a copy that shares the artwork. Drawing goes on.
void MainWindow::autosave()
{
    if (!m_doc->isModified() || m_autosave.isRunning())
        return;
    const QString path = m_doc->filePath().isEmpty() ? claimUntitledAutosave()
                                                     : m_doc->filePath() + QStringLiteral(".autosave");
    if (path.isEmpty())
        return;
    m_cancelAutosave = false;
    const std::shared_ptr<const Scene> copy = m_doc->scene().snapshot();
    m_autosave = QtConcurrent::run([this, copy, path] {
        QString error;
        const bool ok = io::saveScene(
            *copy, path, &error, [this](double) { return !m_cancelAutosave; });
        if (!m_cancelAutosave)
            QMetaObject::invokeMethod(
                this,
                [this, ok, error] {
                    showStatus(ok ? tr("Autosaved") : tr("Autosave failed. %1").arg(error),
                        ok ? 1500 : 8000);
                },
                Qt::QueuedConnection);
    });
}

void MainWindow::finishAutosave(bool cancel)
{
    if (cancel)
        m_cancelAutosave = true;
    m_autosave.waitForFinished();
}

// ---------------------------------------------------------------------------
// Pages

// Layouts are saved and applied with every panel in place, never with the
// panels hidden by canvas-only mode.
void MainWindow::leaveCanvasOnly()
{
    CanvasOnlyController::forWindow(this, m_canvas)->setCanvasOnly(false);
}

void MainWindow::switchPage(const QString &id)
{
    leaveCanvasOnly();
    m_pages->switchTo(id);
    m_canvas->setFocus();
}

void MainWindow::savePageLayout()
{
    leaveCanvasOnly();
    m_pages->saveCurrent();
    showStatus(tr("Page layout saved"));
}

void MainWindow::resetPage()
{
    leaveCanvasOnly();
    m_pages->resetPage(m_pages->currentPage());
    showStatus(tr("Page reset"));
}

void MainWindow::showPanel(const QString &id)
{
    if (QDockWidget *d = m_docks.value(id)) {
        d->show();
        d->raise();
        if (d->isFloating())
            d->activateWindow();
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
    leaveCanvasOnly();
    clearOwnedAutosave();
    m_tools->saveSettings();
    Preferences *prefs = Preferences::instance();
    prefs->setValue("window/geometry", saveGeometry());
    m_pages->saveCurrent();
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
        if (path.endsWith(QStringLiteral(".") + io::kProjectExtension, Qt::CaseInsensitive)
            || path.endsWith(QStringLiteral(".wpkg"), Qt::CaseInsensitive)
            || path.endsWith(QStringLiteral(".clip"), Qt::CaseInsensitive)) {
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
