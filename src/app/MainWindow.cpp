#include "app/MainWindow.h"
#include "app/MenuFit.h"
#include "app/SessionState.h"
#include "app/shell/Roles.h"
#include "app/shell/PlaybackMeter.h"
#include "io/clip/ClipProgress.h"
#include "io/clip/ClipScene.h"

#include "app/ActionManager.h"
#include "app/CommandRegistry.h"
#include "app/DropTarget.h"
#include "app/PlaybackController.h"
#include "app/Preferences.h"
#include "app/shell/BarCustomiser.h"
#include "app/shell/CanvasOnlyMode.h"
#include "app/Theme.h"
#include "app/shell/CanvasInteraction.h"
#include "app/prefs/PreferencesDialog.h"
#include "app/shell/CommandPalette.h"
#include "app/shell/PaletteSources.h"
#include "core/BrushLibrary.h"
#include "panels/brushes/BrushListModel.h"
#include "app/shell/CutInfoDialog.h"
#include "app/shell/CanvasFrame.h"
#include "app/shell/PageManager.h"
#include "app/shell/PanelHost.h"
#include "app/shell/QuickBar.h"
#include "app/shell/RadialMenu.h"
#include "app/shell/ToolStrip.h"
#include "app/shell/TopBar.h"
#include "app/tabs/LayerClipboard.h"
#include "app/tabs/ProjectTabs.h"
#include "app/tabs/TabStrip.h"
#include "app/welcome/ScenePresets.h"
#include "app/welcome/RecentList.h"
#include "app/welcome/StartScreen.h"
#include "io/import/ImageImport.h"
#include "canvas/CanvasView.h"
#include "widgets/kit/Kit.h"
#include "render/PixelKeeper.h"
#include "render/gpu/Presentation.h"
#include "core/Document.h"
#include "core/DrawingDelta.h"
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
#include <QStatusBar>
#include <QScreen>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QThread>
#include <QThreadPool>
#include <QTemporaryFile>
#include <QToolButton>
#include <QUndoStack>
#include <QHBoxLayout>
#include <QImageReader>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace wp {

namespace {

    const char *const kMenuOrder[] = { "File", "Edit", "View", "Insert", "Drawing", "Animation", "Timeline",
        "Layer", "Selection", "Scene", "Window", "Help" };

    QString menuTitle(const QString &name)
    {
        // No "&" mnemonics: Alt+letter shortcuts select tools (Alt+S Select, Alt+E Eraser...).
        static const QHash<QString, const char *> titles {
            { "File", QT_TRANSLATE_NOOP("wp::MainWindow", "File") },
            { "Edit", QT_TRANSLATE_NOOP("wp::MainWindow", "Edit") },
            { "View", QT_TRANSLATE_NOOP("wp::MainWindow", "View") },
            { "Insert", QT_TRANSLATE_NOOP("wp::MainWindow", "Insert") },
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

    Preferences *prefs = Preferences::instance();
    m_doc->undoStack()->setUndoLimit(prefs->undoLimit());
    DrawingDelta::setMemoryLimit(qint64(prefs->undoMemoryMb()) * 1024 * 1024);
    DrawingHistory::setLimit(
        qint64(prefs->value("history/drawingMb", DrawingHistory::kDefaultMegabytes).toInt()) * 1024 * 1024);
    {
        m_doc->resetScene(emptyScene());
        OnionSkinSettings onion = m_doc->onionSkin();
        onion.previousColor = prefs->onionPreviousColor();
        onion.nextColor = prefs->onionNextColor();
        m_doc->setOnionSkin(onion);
    }

    m_playback = new PlaybackController(m_doc, this);
    // Packs the pictures of far drawings, and of the projects in other tabs.
    (new PixelKeeper(m_doc, this))->setOthers([this] {
        QVector<ProjectSession *> others;
        for (int i = 0; m_tabs && i < m_tabs->count(); ++i)
            if (ProjectSession *aside = m_tabs->at(i)->session.get())
                others.append(aside);
        return others;
    });
    m_canvas = new CanvasView(m_doc);
    connect(m_playback, &PlaybackController::layerFrameOverride, m_canvas,
        &CanvasView::setFrameOverride);
    connect(m_playback, &PlaybackController::playingChanged, m_canvas, [this](bool playing) {
        m_canvas->setPlaying(playing, m_playback->firstPlayed(), m_playback->lastPlayed());
    });
    m_tools = new ToolManager(m_doc, m_canvas, this);
    m_canvas->setToolManager(m_tools);
    m_tabs = new ProjectTabs(this);
    m_tools->createActions(this);
    m_tools->loadSettings();
    if (!m_tools->currentTool() && !m_tools->tools().isEmpty())
        m_tools->setCurrentTool(m_tools->tools().first());
    setupCanvas();
    // Canvas gestures: radial menu, quick resize.
    m_interaction = new CanvasInteraction(m_canvas, m_tools, &prefs->settings(), this);
    setupPanels();
    setupTopBar();
    setupMenus();
    new DropTarget(context(), [this](const QString &path) {
        openFile(path);
    });
    setupMessages();

    connect(m_doc, &Document::modifiedChanged, this, &MainWindow::updateTitle);
    connect(m_doc, &Document::filePathChanged, this, &MainWindow::updateTitle);
    connect(m_doc, &Document::documentReset, this, &MainWindow::updateTitle);
    // A running autosave belongs to the scene that was just closed.
    m_saver = new ProjectSaver(this);
    connect(m_saver, &ProjectSaver::finished, this, &MainWindow::saveFinished);
    // Whatever replaced the project, it is shown.
    connect(m_doc, &Document::projectReplaced, this, &MainWindow::leaveStart);
    m_asideTimer.setSingleShot(true);
    m_asideTimer.setInterval(400);
    connect(&m_asideTimer, &QTimer::timeout, this, &MainWindow::autosave);
    connect(m_tabs, &ProjectTabs::changed, this, &MainWindow::updateTitle);
    connect(m_tabs, &ProjectTabs::changed, this, &MainWindow::updateCutChip);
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
        if (key == QLatin1String("editing/autosaveMinutes")) {
            const int minutes = Preferences::instance()->autosaveMinutes();
            if (minutes > 0)
                m_autosaveTimer.start(minutes * 60 * 1000);
            else
                m_autosaveTimer.stop();
        }
        if (key == QLatin1String("editing/undoMemoryMb"))
            DrawingDelta::setMemoryLimit(
                qint64(Preferences::instance()->undoMemoryMb()) * 1024 * 1024);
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
        m_canvas->invalidate();
    });

    connect(&m_autosaveTimer, &QTimer::timeout, this, &MainWindow::autosave);
    if (prefs->autosaveMinutes() > 0)
        m_autosaveTimer.start(prefs->autosaveMinutes() * 60 * 1000);

    {
        const QRect avail = screen() ? screen()->availableGeometry() : QRect(0, 0, 1440, 900);
        resize(std::min(1440, int(avail.width() * 0.92)), std::min(900, int(avail.height() * 0.9)));
    }
    const QByteArray geometry = prefs->value("window/geometry").toByteArray();
    if (!geometry.isEmpty())
        restoreGeometry(geometry);
    m_pages = new PageManager(m_panels, &prefs->settings(), this);
    m_topBar->setPages(m_pages->pages());
    m_topBar->setPageManager(m_pages);
    connect(m_pages, &PageManager::pageChanged, m_topBar, &TopBar::setCurrentPage);
    m_pages->activate(m_pages->pageFor(m_doc->scene().kind));
    // A project that is made or opened, or whose kind is changed, gets the
    // interface of its kind.
    connect(m_doc, &Document::projectKindChanged, this, [this]() {
        leaveCanvasOnly();
        m_pages->showKind(m_doc->scene().kind, !std::exchange(m_layoutUnseen, false),
            std::exchange(m_wanted, QString()));
        followInterface();
    });
    connect(m_pages, &PageManager::pageChanged, this, &MainWindow::followInterface);
    followInterface();
    updateTitle();
    updateCutChip();
    m_canvas->setFocus();

    // Start screen when no scene was given on the command line.
    QTimer::singleShot(0, this, [this]() {
        if (property("mcpStartup").toBool() || QGuiApplication::platformName() == QLatin1String("offscreen"))
            return;
        if (!m_doc->filePath().isEmpty() || m_doc->isModified())
            return;
        if (atStart() == AtStart::Screen)
            showStart(false);
        else if (atStart() == AtStart::LastFile && m_tabs->hasLast()) {
            m_tabs->restoreLast();
        } else if (atStart() == AtStart::LastFile) {
            const QStringList recent = Preferences::instance()->recentFiles();
            if (!recent.isEmpty() && QFileInfo::exists(recent.first()))
                openFile(recent.first());
        }
    });
}

MainWindow::~MainWindow()
{
    // Writes what is still waiting, while the window is whole.
    delete m_saver;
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

// The tool strip and quick bar show what fits the kind of project; each kind is
// arranged by itself, and the Studio workspace hides nothing.
void MainWindow::followInterface()
{
    struct Unfit {
        QStringList strip, bar;
    };
    const QString mirror = QStringLiteral("actions/mirror"), upright = QStringLiteral("cspui/reset-rotation"),
                  present = QStringLiteral("actions/play");
    const ProjectKind kind = m_doc->scene().kind;
    const bool studio = m_pages && m_pages->currentPage() == QLatin1String("studio");
    Unfit unfit;
    if (!studio) {
        switch (kind) {
        case ProjectKind::Illustration:
            unfit = { { "camera", "rig", "lines" }, { "panel:pages", "panel:onionskin", "panel:effects", present } };
            break;
        case ProjectKind::Animation:
            unfit = { { "text", "balloon", "panel", "ruler", "warp" },
                { "panel:pages", "panel:library", "panel:navigator", present } };
            break;
        case ProjectKind::Webtoon:
            unfit = { { "camera", "rig", "warp", "lines", "ruler" }, { "panel:onionskin", "panel:effects", mirror, upright, present } };
            break;
        case ProjectKind::Slides:
            unfit = { { "camera", "rig", "fill", "warp", "lines", "ruler", "panel" },
                { "panel:onionskin", "panel:effects", "panel:library", "panel:navigator", mirror, upright,
                    "brushOpacity" } };
            break;
        }
    }
    // Menus that would be empty go, and a few commands get the kind's words.
    for (auto it = m_menus.cbegin(); it != m_menus.cend(); ++it)
        if (!it.key().contains(QLatin1Char('/')))
            it.value()->menuAction()->setVisible(studio || menufit::anyFits(it.value(), kind));
    for (const CommandInfo &cmd : CommandRegistry::commands()) {
        QAction *a = ActionManager::instance()->action(cmd.id);
        if (!a || !menufit::words(cmd.id, ProjectKind::Illustration))
            continue;
        const char *other = studio ? nullptr : menufit::words(cmd.id, kind);
        a->setText(QCoreApplication::translate("wp::Commands", other ? other : cmd.text));
    }
    QString profile = studio ? QStringLiteral("studio") : projectKindId(kind);
    // A role's view arranges the tool strip for itself: only its tools.
    if (const QString page = m_pages ? m_pages->currentPage() : QString(); roles::isRole(page)) {
        profile = page;
        unfit.strip.clear();
        const QStringList wanted = roles::toolSlots(page);
        for (const ToolSlot &slot : m_strip->toolSlots())
            if (!wanted.contains(slot.id))
                unfit.strip << slot.id;
    }
    m_strip->customiser()->setProfile(profile, unfit.strip);
    m_quickBar->customiser()->setProfile(profile, unfit.bar);
}

void MainWindow::setupCanvas()
{
    // Tools at the left, the bar on top, and the canvas in what is left.
    auto *centre = new QWidget;
    auto *v = new QVBoxLayout(centre);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    m_quickBar = new QuickBar(m_doc, m_tools, m_canvas, centre);
    v->addWidget(m_quickBar);
    auto *row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    v->addLayout(row, 1);
    m_strip = new ToolStrip(m_doc, m_tools, centre);
    row->addWidget(m_strip);

    QWidget *surface = m_canvas;
    const auto options = gpu::Options::load();
    const auto devices = options.enabled && !gpu::supportedApis().isEmpty() ? gpu::detectForCanvas() : gpu::Hardware();
    if (auto *presentation = gpu::Presentation::create(centre, devices, options)) {
        presentation->attach(m_canvas);
        surface = presentation;
    }
    m_frame = new CanvasFrame(m_doc, m_canvas, surface, centre);
    new PlaybackMeter(m_doc, m_playback, m_frame);
    new ResumeState(m_doc, this);
    new WorkClock(m_doc, this);
    row->addWidget(m_frame, 1);
    m_panels = new PanelHost(context(), centre, this);
    m_stack = new QStackedWidget;
    m_stack->addWidget(m_panels);
    setCentralWidget(m_stack);
    connect(m_strip, &ToolStrip::colourRequested, this,
        [this]() { showPanel(QStringLiteral("colourwheel")); });
}

void MainWindow::setupPanels()
{
    for (const PanelInfo &info : PanelRegistry::panels())
        m_panels->add(info);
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
    connect(menu, &QMenu::aboutToShow, this, [this, menu]() {
        updateMenuStates(menu);
        menufit::prune(menu, m_doc->scene().kind,
            m_pages && m_pages->currentPage() == QLatin1String("studio"));
    });
    connect(menu, &QMenu::aboutToHide, this, [menu]() { menufit::restore(menu); });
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
            a->setProperty("wpCommand", QStringLiteral("tool.") + t->id()); // For MenuFit
            toolsMenu->addAction(a);
            addAction(a);
        }
    }

    // Submenus are made after the commands, so Quit goes back below them.
    if (QAction *quit = ActionManager::instance()->action(QStringLiteral("file.quit"))) {
        QMenu *file = menuFor(QStringLiteral("File"));
        file->removeAction(quit);
        file->addSeparator();
        file->addAction(quit);
    }

    // Window menu: panels and workspaces.
    QMenu *window = menuFor(QStringLiteral("Window"));
    window->addSeparator();
    QStringList ids = m_panels->ids();
    std::sort(ids.begin(), ids.end(), [this](const QString &a, const QString &b) {
        return QString::localeAwareCompare(m_panels->title(a), m_panels->title(b)) < 0;
    });
    for (const QString &id : std::as_const(ids))
        window->addAction(m_panels->toggleAction(id));
    window->addSeparator();
    QMenu *radial = window->addMenu(tr("Radial Menu"));
    for (int i = 0; i < RadialSlots::kCount; ++i)
        radial->addAction(tr("Assign Current Tool to Slot %1").arg(i + 1), this,
            [this, i]() { m_interaction->assignCurrentToolToSlot(i); });
    radial->addSeparator();
    radial->addAction(tr("Reset Radial Menu"), this, [this]() { m_interaction->resetRadialSlots(); });

    // The bar above the canvas: the panels that are not open by default, then
    // search, files, settings and full screen.
    for (const char *id : { "pages", "layers", "onionskin", "library", "effects", "navigator" })
        if (QAction *a = m_panels->toggleAction(QString::fromLatin1(id)))
            m_quickBar->addAction(a, QStringLiteral("panel:") + QString::fromLatin1(id));
    m_quickBar->addGap();
    auto command = [this](const char *id, const QString &iconName, const QString &tip) {
        auto *b = m_quickBar->addButton(iconName, tip);
        connect(b, &QToolButton::clicked, this, [id]() {
            if (QAction *a = ActionManager::instance()->action(QString::fromLatin1(id)))
                a->trigger();
        });
        auto hint = [b, id, tip]() {
            const QAction *a = ActionManager::instance()->action(QString::fromLatin1(id));
            const QString keys = a ? a->shortcut().toString(QKeySequence::NativeText) : QString();
            b->setToolTip(keys.isEmpty() ? tip : QStringLiteral("%1  (%2)").arg(tip, keys));
        };
        connect(ActionManager::instance(), &ActionManager::shortcutsChanged, b, hint);
        hint();
        b->setProperty("wpCommand", QString::fromLatin1(id));
        return b;
    };
    // What ends the work: showing the slides, writing the file.
    command("slides.present", QStringLiteral("actions/play"), tr("Present"));
    command("file.export", QStringLiteral("actions/export"), tr("Export"));
    m_quickBar->addGap();
    command("shell.palette", QStringLiteral("actions/search"), tr("Search commands, tools and panels"));
    auto *file = m_quickBar->addButton(QStringLiteral("actions/new"), tr("File"));
    connect(file, &QToolButton::clicked, this, [this, file]() {
        QMenu *menu = menuFor(QStringLiteral("File"));
        menu->popup(file->mapToGlobal(QPoint(0, file->height() + 2)));
    });
    command("edit.preferences", QStringLiteral("actions/settings"), tr("Preferences"));
    command("view.canvasOnly", QStringLiteral("shell/fullscreen"), tr("Hide everything but the canvas"));
    m_quickBar->finishSetup();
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
    // There is no status bar. Commands that report to one are heard anyway.
    auto *unseen = new QStatusBar(this);
    unseen->hide();
    setStatusBar(unseen);
    connect(unseen, &QStatusBar::messageChanged, this, [this](const QString &message) {
        if (m_frame && !message.isEmpty())
            m_frame->showMessage(message, 4000);
    });
    connect(m_topBar, &TopBar::homeRequested, this, [this]() { showStart(); });
    m_topBar->tabs()->setTabs(m_tabs);
    connect(m_topBar->tabs(), &TabStrip::layersDropped, this, &MainWindow::takeLayersTo);
    connect(m_topBar, &TopBar::pageRequested, this, &MainWindow::switchPage);
    connect(m_topBar, &TopBar::pageSaveRequested, this, &MainWindow::savePageLayout);
    connect(m_topBar, &TopBar::pageResetRequested, this, &MainWindow::resetPage);
    connect(m_topBar, &TopBar::cutInfoRequested, this, &MainWindow::showCutInfo);
    connect(m_doc, &Document::cutInfoChanged, this, &MainWindow::updateCutChip);
    connect(m_doc, &Document::documentReset, this, &MainWindow::updateCutChip);
    connect(m_doc, &Document::filePathChanged, this, &MainWindow::updateCutChip);
    connect(m_doc, &Document::modifiedChanged, this, &MainWindow::updateCutChip);
}

void MainWindow::updateCutChip()
{
    if (!m_topBar)
        return;
    m_topBar->setCut(CutInfoDialog::chipText(m_doc->scene().cut));
}

// Layers dragged from the Layers panel onto another project's tab.
void MainWindow::takeLayersTo(int tab, const QByteArray &uids)
{
    QVector<Uid> layers;
    for (const QByteArray &uid : uids.split(','))
        if (const Uid id = uid.toULongLong(); m_doc->layer(id))
            layers << id;
    const QByteArray taken = layerclipboard::copy(*m_doc, layers);
    if (taken.isEmpty() || !m_tabs->activate(tab))
        return;
    QString why;
    if (const auto made = layerclipboard::paste(*m_doc, taken, &why); !made.isEmpty())
        showStatus(tr("Copied %n layer(s)", "", int(made.size())));
    else
        showStatus(why);
}

void MainWindow::showCutInfo()
{
    CutInfoDialog dlg(m_doc, this);
    dlg.exec();
}

void MainWindow::swapColours()
{
    m_doc->swapColors();
}

void MainWindow::updateAllMenuStates()
{
    for (QMenu *menu : std::as_const(m_menus))
        updateMenuStates(menu);
}

bool MainWindow::isStartShown() const
{
    return m_start && m_stack->currentWidget() == m_start;
}

void MainWindow::showStart(bool canGoBack)
{
    if (isStartShown())
        return;
    leaveCanvasOnly();
    m_playback->stop();
    // Made when first needed.
    if (!m_start) {
        m_start = new StartScreen;
        m_stack->addWidget(m_start);
        connect(m_start, &StartScreen::createRequested, this, &MainWindow::newSceneFromPreset);
        connect(m_start, &StartScreen::openRequested, this, &MainWindow::openFromStart);
        connect(m_start, &StartScreen::recoverRequested, this, [this](const QString &autosave) {
            recoverUntitledAutosave(false, autosave);
        });
        connect(m_start, &StartScreen::browseRequested, this, &MainWindow::openDialog);
        connect(m_start, &StartScreen::backRequested, this, &MainWindow::leaveStart);
        connect(m_start, &StartScreen::filesDropped, this, &MainWindow::takeDroppedOnStart);
        connect(m_start, &StartScreen::settingsRequested, this, [] {
            if (QAction *a = ActionManager::instance()->action(QStringLiteral("edit.preferences")))
                a->trigger();
        });
    }
    // While the panels are still in place. At the start nobody has seen them:
    // the layout that follows is made for the window as it is then.
    if (m_pages && m_panels->isVisible())
        m_pages->saveCurrent();
    else if (!canGoBack)
        m_layoutUnseen = true;
    m_panels->setPanelsHidden(true); // Floating ones too
    // The hidden editor must not keep the window larger than this screen needs.
    m_panels->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    m_stack->setCurrentWidget(m_start);
    m_topBar->hide();
    m_start->arrive(canGoBack);
    m_start->setFocus();
    updateTitle();
}

void MainWindow::leaveStart()
{
    if (!isStartShown())
        return;
    m_panels->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    m_stack->setCurrentWidget(m_panels);
    m_panels->setGeometry(m_stack->rect());
    m_topBar->show();
    m_panels->setPanelsHidden(false);
    m_canvas->setFocus();
    updateTitle();
}

void MainWindow::openFromStart(const QString &path)
{
    // The open project stays as it is.
    if (!m_doc->filePath().isEmpty() && QFileInfo(path) == QFileInfo(m_doc->filePath())) {
        leaveStart();
        return;
    }
    openFile(path);
}

void MainWindow::takeDroppedOnStart(const QStringList &files)
{
    QStringList pictures;
    for (const QString &file : files) {
        const QString suffix = QFileInfo(file).suffix().toLower();
        if (suffix == QLatin1String("wpro") || suffix == QLatin1String("wpkg") || suffix == QLatin1String("clip")) {
            openFromStart(file);
            return;
        }
        if (io::isSupportedImageFile(file))
            pictures << file;
    }
    if (pictures.isEmpty()) {
        QMessageBox::information(this, tr("Open"), tr("Drop a project or a picture here."));
        return;
    }
    // A picture starts an illustration of its size.
    const QSize size = QImageReader(pictures.first()).size();
    ScenePreset preset = scenePresets(ProjectKind::Illustration).first();
    if (size.isValid()) {
        preset.width = std::clamp(size.width(), 16, 16384);
        preset.height = std::clamp(size.height(), 16, 16384);
    }
    preset.name = QFileInfo(pictures.first()).completeBaseName();
    newSceneFromPreset(preset);
    if (!isStartShown()) // Not cancelled
        DropTarget::placeFiles(context(), pictures, DropTarget::Several::Layers);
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
    for (const QString &id : m_panels->ids()) {
        PaletteEntry e;
        e.key = QStringLiteral("panel:") + id;
        e.title = tr("Show %1").arg(m_panels->title(id));
        e.icon = icon(panelIconName(id));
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

    addPaletteExtras(entries, &m_doc->scene());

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
            case PaletteEntry::Kind::Setting: {
                PreferencesDialog dlg(this);
                dlg.showSetting(id);
                dlg.exec();
                break;
            }
            case PaletteEntry::Kind::Brush:
                if (const BrushPreset *p = BrushLibrary::instance()->preset(id)) {
                    const QString toolId = BrushListModel::toolIdForGroup(p->group);
                    BrushListModel::rememberUse(id);
                    BrushLibrary::instance()->setCurrentPresetId(toolId, id);
                    m_tools->setCurrentTool(toolId);
                }
                break;
            case PaletteEntry::Kind::Layer:
                m_doc->setCurrentLayer(id.toULongLong());
                break;
            case PaletteEntry::Kind::File:
                openFile(id);
                break;
            }
        });
    }
    m_palette->setEntries(
        entries, Preferences::instance()->value("shell/recentCommands").toStringList());
    m_palette->popup(this);
}

void MainWindow::setupMessages()
{
    // The name of a tool chosen by its key, where the eyes are already.
    connect(m_tools, &ToolManager::currentToolChanged, this, [this](Tool *t) {
        if (t && isVisible())
            showStatus(t->name(), 1200);
    });
}

void MainWindow::showStatus(const QString &message, int timeoutMs)
{
    m_frame->showMessage(message, timeoutMs);
}

void MainWindow::updateTitle()
{
    const QString path = m_doc->filePath();
    const QString name = path.isEmpty() ? tr("Untitled") : QFileInfo(path).completeBaseName();
    const auto &scene = m_doc->scene();
    const auto timeline = m_doc->pages().size() < 2 && !scene.symbol ? QString()
        : QStringLiteral("  /  ") + scene.timelineName;
    if (isStartShown())
        setWindowTitle(QStringLiteral("WiderPro"));
    else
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

void MainWindow::showProject(std::unique_ptr<Scene> scene, const QString &path, bool kept)
{
    m_tabs->open(std::move(scene), path, kept);
}

std::unique_ptr<Scene> MainWindow::emptyScene() const
{
    const Preferences *prefs = Preferences::instance();
    auto scene = Scene::createDefault();
    scene->width = prefs->defaultWidth();
    scene->height = prefs->defaultHeight();
    scene->fps = prefs->defaultFps();
    scene->setFrameCount(prefs->defaultFrameCount());
    return scene;
}

void MainWindow::newSceneFromPreset(const ScenePreset &preset)
{
    auto scene = Scene::createDefault();
    scene->width = preset.width;
    scene->height = preset.height;
    scene->fps = preset.fps;
    scene->setFrameCount(preset.frameCount());
    if (preset.vector)
        for (Layer *layer : scene->drawingLayers())
            layer->artMode.fill(ArtMode::Vector);
    scene->kind = preset.kind;
    m_wanted = preset.everything ? QStringLiteral("studio") : QString();
    // The first page is named as the pages that follow it.
    if (preset.kind == ProjectKind::Webtoon)
        scene->timelineName = Document::tr("Part %1").arg(1);
    else if (preset.kind == ProjectKind::Slides)
        scene->timelineName = Document::tr("Slide %1").arg(1);
    showProject(std::move(scene));
    m_canvas->resetView();
    showStatus(tr("New project: %1").arg(preset.name));
}

void MainWindow::newScene()
{
    showProject(emptyScene());
    showStatus(tr("New scene"));
}

bool MainWindow::openFile(const QString &path)
{
    // Open already: that one comes to the front, as it is.
    if (const int tab = m_tabs->indexOf(path); tab >= 0)
        return m_tabs->activate(tab);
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
        showProject(std::move(scene), {}, true);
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
        showProject(std::move(scene), {}, true);
        Preferences::instance()->setLastDirectory(QFileInfo(path).absolutePath());
        showStatus(tr("Opened %1 (%2 layers, %3 notes)")
                       .arg(QFileInfo(path).fileName())
                       .arg(report.layers)
                       .arg(report.warnings.size()));
        return true;
    }
    if (!waitForSaves())
        return false;
    finishAutosave(); // It may be writing the autosave of this same file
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
    auto cache = std::make_shared<io::SaveCache>();
    QStringList missing;
    std::unique_ptr<Scene> scene
        = io::loadSceneWithProgress(this, source, &error, cache.get(), &missing);
    if (!scene) {
        if (!error.isEmpty()) // Empty: the user cancelled
            QMessageBox::warning(this, tr("Open Scene"),
                tr("Could not open %1.\n%2").arg(QFileInfo(path).fileName(), error));
        return false;
    }
    showProject(std::move(scene), path);
    m_tabs->front().cache = cache;
    if (source != path || !missing.isEmpty())
        m_doc->undoStack()->resetClean(); // Recovered content is unsaved
    if (!missing.isEmpty()) {
        // Saving would write the project without them: keep the file as it was.
        const QString kept = source + QStringLiteral(".damaged");
        QFile::remove(kept);
        const bool copied = QFile::copy(source, kept);
        auto *warning = new QMessageBox(QMessageBox::Warning, tr("Damaged File"),
            tr("Part of this file is damaged. Everything else was opened; %n drawing(s) are "
               "empty.",
                "", int(missing.size()))
                + (copied ? QStringLiteral("\n\n")
                           + tr("A copy of the damaged file was kept as %1.")
                                 .arg(QFileInfo(kept).fileName())
                          : QString()),
            QMessageBox::Ok, this);
        warning->setAttribute(Qt::WA_DeleteOnClose);
        warning->setDetailedText(missing.join(QLatin1Char('\n')));
        warning->open();
    }
    Preferences::instance()->addRecentFile(path);
    Preferences::instance()->setLastDirectory(QFileInfo(path).absolutePath());
    showStatus(tr("Opened %1").arg(QFileInfo(path).fileName()));
    // A picture for the start screen, if there is none of this state yet.
    const QFileInfo shownAs(recent::thumbnailPath(path));
    if (!shownAs.exists() || shownAs.lastModified() < QFileInfo(path).lastModified())
        saveThumbnailLater(m_doc->currentFrame(), path);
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
    const QString path = QFileDialog::getOpenFileName(this, tr("Open Scene"),
        Preferences::instance()->lastDirectory(),
        tr("WiderPro Scenes (*.%1 *.wpkg *.clip);;Clip Studio Documents (*.clip);;All Files (*)").arg(io::kProjectExtension));
    if (!path.isEmpty())
        openFile(path);
}

bool MainWindow::save()
{
    const QString pending = m_saver->pendingPath(m_tabs->front().number);
    const QString path = pending.isEmpty() ? m_doc->filePath() : pending;
    if (path.isEmpty())
        return saveAs();
    return startSave(path, false);
}

bool MainWindow::saveIncremental()
{
    // Numbered after the one that is still being written.
    const QString pending = m_saver->pendingPath(m_tabs->front().number);
    const QString path = pending.isEmpty() ? m_doc->filePath() : pending;
    if (path.isEmpty())
        return saveAs();
    return startSave(io::nextSavePath(path), true);
}

void MainWindow::forgetAutosave(OpenProject &project)
{
    finishAutosave();
    if (project.untitled.isEmpty())
        return;
    QFile::remove(project.untitled);
    project.untitled.clear();
    project.untitledLock.reset();
}

bool MainWindow::startSave(const QString &path, bool numbered, bool quiet)
{
    std::shared_ptr<Scene> copy = m_doc->scene().snapshot();
    copy->name = QFileInfo(path).completeBaseName();
    ProjectSaver::Request request;
    request.path = path;
    request.scene = std::move(copy);
    request.serial = m_doc->editSerial();
    request.document = m_tabs->front().number;
    request.cache = m_tabs->front().cache;
    request.numbered = numbered;
    request.quiet = quiet;
    showStatus(tr("Saving..."));
    m_saver->save(std::move(request));
    return true;
}

bool MainWindow::waitForSaves()
{
    return m_saver->wait(this);
}

void MainWindow::saveFinished(const ProjectSaver::Result &result)
{
    const ProjectSaver::Request &request = result.request;
    // It may be in front, put aside, or closed by now.
    OpenProject *project = m_tabs->find(request.document);
    const bool current = project == &m_tabs->front();
    // Nothing was done since; being put aside and coming back is nothing.
    const quint64 now = !project ? 0 : current ? m_doc->editSerial() : project->asideSerial;
    const bool same = project
        && (request.serial == now
            || (current && request.serial == project->asideSerial && now == project->backSerial));
    if (request.autosave) {
        if (result.ok) {
            if (project)
                project->autosaved = same ? now : request.serial;
            // One at a time: the next that waits.
            m_asideTimer.start();
            showStatus(tr("Autosaved"), 1500);
        } else if (!result.cancelled) {
            showStatus(tr("Autosave failed. %1").arg(result.error), 8000);
        }
        return;
    }
    const QFileInfo info(request.path);
    if (!result.ok) {
        if (result.cancelled) {
            showStatus(tr("Save cancelled"));
        } else {
            showStatus(tr("Not saved"));
            if (!request.quiet)
                QMessageBox::warning(this, tr("Save Scene"),
                    tr("Could not save %1.\n%2").arg(info.fileName(), result.error));
        }
        emit projectSaved(request.path, false, result.error);
        return;
    }
    QFile::remove(request.path + QStringLiteral(".autosave"));
    Preferences::instance()->addRecentFile(request.path);
    Preferences::instance()->setLastDirectory(info.absolutePath());
    const int at = project && project->session ? project->session->frame : m_doc->currentFrame();
    const int frame = std::clamp(at, 0, request.scene->frameCount - 1);
    std::shared_ptr<Scene> shown = request.scene->snapshotForFrame(frame);
    fillops::detachScenePaths(*shown);
    QThreadPool::globalInstance()->start([shown, frame, path = request.path] {
        recent::saveThumbnail(*shown, frame, path);
    });
    showStatus(tr("Saved %1").arg(info.fileName()));
    if (!project) {
        emit projectSaved(request.path, true, {});
        return;
    }
    forgetAutosave(*project);
    ProjectSession *aside = project->session.get();
    (aside ? *aside->scene : m_doc->scene()).name = request.scene->name;
    if (aside)
        aside->path = request.path;
    else
        m_doc->setFilePath(request.path);
    // Only the state that was written counts as saved.
    QUndoStack *undo = aside ? aside->undo.get() : m_doc->undoStack();
    if (same)
        undo->setClean();
    else
        undo->resetClean();
    emit m_tabs->changed();
    emit projectSaved(request.path, true, {});
}

void MainWindow::saveThumbnailLater(int frame, const QString &path)
{
    frame = std::clamp(frame, 0, m_doc->scene().frameCount - 1);
    std::shared_ptr<Scene> shown = m_doc->scene().snapshotForFrame(frame);
    fillops::detachScenePaths(*shown);
    QThreadPool::globalInstance()->start([shown, frame, path] { recent::saveThumbnail(*shown, frame, path); });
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
    return startSave(path, false);
}

bool MainWindow::saveAsPath(const QString &path)
{
    return !path.isEmpty() && startSave(path, false) && waitForSaves();
}

QString MainWindow::untitledAutosavePath()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(dir).filePath(QStringLiteral("Untitled.%1.autosave").arg(io::kProjectExtension));
}

// Every window autosaves unsaved scenes to a file of its own. A file left by a
// crash, or used by another running copy, is never overwritten.
QString MainWindow::claimUntitledAutosave(OpenProject &project)
{
    if (!project.untitled.isEmpty())
        return project.untitled;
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
        project.untitled = path;
        project.untitledLock = std::move(lock);
        break;
    }
    return project.untitled;
}

bool MainWindow::recoverUntitledAutosave(bool prompt, const QString &only)
{
    const QDir dir = QFileInfo(untitledAutosavePath()).dir();
    const auto files = dir.entryInfoList(
        { QStringLiteral("Untitled*.%1.autosave").arg(io::kProjectExtension) }, QDir::Files,
        QDir::Time);
    for (const QFileInfo &file : files) {
        const QString backup = file.filePath();
        if (!only.isEmpty() && QFileInfo(only) != file)
            continue;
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
        auto cache = std::make_shared<io::SaveCache>();
        QStringList missing;
        std::unique_ptr<Scene> scene
            = io::loadSceneWithProgress(this, backup, &error, cache.get(), &missing);
        if (!scene) {
            if (!error.isEmpty())
                QMessageBox::warning(
                    this, tr("Open Scene"), tr("Could not open the autosave.\n%1").arg(error));
            continue;
        }
        showProject(std::move(scene));
        OpenProject &project = m_tabs->front();
        forgetAutosave(project); // Of what made room for it
        project.cache = cache;
        project.untitled = backup;
        project.untitledLock = std::move(lock);
        m_doc->undoStack()->resetClean(); // Recovered content is unsaved
        return true;
    }
    return false;
}

bool MainWindow::maybeSave()
{
    // A save that is under way decides whether anything is unsaved.
    if (!waitForSaves())
        return false;
    if (!m_doc->isModified())
        return true;
    const auto answer = QMessageBox::warning(this, tr("Unsaved Changes"),
        tr("Save changes to this scene before closing it?"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Save)
        return save() && waitForSaves();
    return answer == QMessageBox::Discard;
}

// Runs in the background from a copy that shares the artwork. Drawing goes on.
// One project at a time: the one in front when its time has come, those that
// were put aside unsaved soon after.
void MainWindow::autosave()
{
    if (Preferences::instance()->autosaveMinutes() <= 0 && sender() == &m_asideTimer)
        return;
    if (m_saver->isBusy())
        return;
    for (int k = 0; k < m_tabs->count(); ++k) {
        const int i = (m_tabs->current() + k) % m_tabs->count();
        OpenProject &project = *m_tabs->at(i);
        const bool front = k == 0;
        if (front && sender() == &m_asideTimer)
            continue;
        const quint64 serial = front ? m_doc->editSerial() : project.asideSerial;
        if (!m_tabs->isModified(i) || project.autosaved == serial)
            continue;
        const QString file = m_tabs->path(i);
        const QString path = file.isEmpty() ? claimUntitledAutosave(project) : file + QStringLiteral(".autosave");
        if (path.isEmpty())
            continue;
        ProjectSaver::Request request;
        request.path = path;
        request.scene = (front ? m_doc->scene() : *project.session->scene).snapshot();
        request.serial = serial;
        request.document = project.number;
        request.cache = project.cache;
        m_saver->autosave(std::move(request));
        return;
    }
}

void MainWindow::saveAsideSoon()
{
    m_asideTimer.start();
}

void MainWindow::finishAutosave()
{
    m_saver->stopAutosave();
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
    leaveCanvasOnly();
    m_panels->open(id);
}

void MainWindow::setChromeVisible(bool visible)
{
    m_topBar->setVisible(visible);
    m_quickBar->setVisible(visible);
    m_strip->setVisible(visible);
    m_frame->pill()->setVisible(visible);
    m_panels->setPanelsHidden(!visible);
}

// ---------------------------------------------------------------------------
// Events

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (!m_tabs->mayCloseAll()) {
        event->ignore();
        return;
    }
    m_playback->stop();
    leaveCanvasOnly();
    for (int i = 0; i < m_tabs->count(); ++i)
        forgetAutosave(*m_tabs->at(i));
    m_tools->saveSettings();
    Preferences *prefs = Preferences::instance();
    prefs->setValue("window/geometry", saveGeometry());
    if (!isStartShown())
        m_pages->saveCurrent();
    prefs->settings().sync();
    event->accept();
}

} // namespace wp
