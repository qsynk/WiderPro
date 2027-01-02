#include "panels/timeline/TimelinePanel.h"

#include "tools/camera/CameraSwitches.h"

#include "app/ActionManager.h"
#include "app/PlaybackController.h"
#include "app/sound/SoundPlayer.h"
#include "canvas/CanvasView.h"
#include "app/Preferences.h"
#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/Theme.h"
#include "core/Timesheet.h"
#include "panels/timeline/CelClipboard.h"
#include "panels/timeline/MultiFrame.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/Kit.h"

#include <utility>
#include <QScrollBar>
#include <QSplitter>
#include <QHBoxLayout>
#include <QMenu>
#include <QPainter>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

namespace wp {

namespace {

    class Bar : public QWidget {
    public:
        using QWidget::QWidget;

    protected:
        void paintEvent(QPaintEvent *) override
        {
            QPainter p(this);
            p.fillRect(rect(), Theme::colors().window);
        }
    };

    void trigger(const char *command)
    {
        if (QAction *a = ActionManager::instance()->action(QString::fromLatin1(command)))
            a->trigger();
    }

} // namespace

TimelinePanel::TimelinePanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_doc(ctx.doc)
    , m_playback(ctx.playback)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    m_view = new TimelineView(m_doc, m_playback, this);
    root->addWidget(new CameraSwitchTrack(m_doc, m_view, this));
    m_views = new QSplitter(Qt::Horizontal, this);
    m_views->setChildrenCollapsible(false);
    m_views->setHandleWidth(5);
    m_views->addWidget(m_view);
    m_canvas = ctx.canvas;
    root->addWidget(m_views, 1);
    m_bar = makeBar();
    root->addWidget(m_bar);
    if (ctx.canvas)
        connect(ctx.canvas, &CanvasView::cachedFramesChanged, m_view,
            [view = m_view, canvas = ctx.canvas]() { view->setReadyFrames(canvas->cachedFrames()); });

    if (m_playback) {
        connect(m_playback, &PlaybackController::playingChanged, this, &TimelinePanel::refreshPlaying);
        connect(m_playback, &PlaybackController::settingsChanged, this, &TimelinePanel::refresh);
    }
    if (m_doc) {
        connect(m_doc, &Document::documentReset, this, &TimelinePanel::refresh);
        connect(m_doc, &Document::currentFrameChanged, this, &TimelinePanel::refresh);
        connect(m_doc, &Document::sceneSettingsChanged, this, &TimelinePanel::refresh);
        connect(m_doc, &Document::viewOptionsChanged, this, &TimelinePanel::refresh);
    }
    if (m_doc) {
        connect(m_doc, &Document::cellSelectionChanged, this, &TimelinePanel::refreshCels);
        connect(m_doc, &Document::documentReset, this, &TimelinePanel::refreshCels);
        connect(m_doc, &Document::viewOptionsChanged, this, &TimelinePanel::refreshCels);
        connect(m_doc, &Document::currentLayerChanged, this, &TimelinePanel::refreshCels);
        connect(m_doc, &Document::layersChanged, this, &TimelinePanel::refreshCels);
        connect(cels::clipboardNotifier(), &cels::ClipboardNotifier::changed, this,
            &TimelinePanel::refreshCels);
    }
    refresh();
    refreshCels();
    refreshPlaying();

    if (m_doc) {
        auto fit = [this]() {
            if (m_autoHeight)
                QMetaObject::invokeMethod(this, &TimelinePanel::applyHeight, Qt::QueuedConnection);
        };
        connect(m_doc, &Document::layersChanged, this, fit);
        connect(m_doc, &Document::soundChanged, this, fit);
        connect(m_doc, &Document::documentReset, this, [this, fit]() {
            m_view->pushDrawingOptions();
            fit();
        });
    }
    Preferences *prefs = Preferences::instance();
    if (prefs->value("timeline/split", false).toBool())
        setSplit(true);
    m_autoHeight = prefs->value("timeline/autoHeight", false).toBool();
    m_maxRows = std::clamp(prefs->value("timeline/maxRows", 6).toInt(), 1, 30);
    m_openHeight = std::clamp(prefs->value("timeline/openHeight", 0).toInt(), 0, 4000);
    if (prefs->value("timeline/collapsed", false).toBool())
        setCollapsed(true);
    // Once the layout around the panel has its sizes.
    QTimer::singleShot(0, this, &TimelinePanel::applyHeight);
}

void TimelinePanel::refreshCels()
{
    const CellSelection sel = m_doc ? m_doc->cellSelection() : CellSelection {};
    const bool range = !sel.isEmpty() && (sel.to > sel.from || sel.layers.size() > 1);
    const bool multi = m_doc && multiframe::isOn(*m_doc);
    m_multiButtons->setVisible(multi);
    // Dimmed on a locked layer or one without drawings.
    m_multiButtons->setEnabled(multi && !multiframe::cells(*m_doc).isEmpty());
    m_celButtons->setVisible(range && !multi);
    m_drawingButtons->setVisible(!range && !multi);
    m_paste->setEnabled(!cels::clipboard().isEmpty());
}

void TimelinePanel::setSplit(bool on)
{
    if (on == isSplit() || !m_doc)
        return;
    Preferences *prefs = Preferences::instance();
    prefs->setValue(QStringLiteral("timeline/split"), on);
    if (m_split) {
        const QSignalBlocker block(m_split);
        m_split->setChecked(on);
    }
    if (!on) {
        prefs->setValue(QStringLiteral("timeline/splitWidth"), m_second->frameWidth());
        delete std::exchange(m_second, nullptr);
        m_view->setMinimumWidth(0);
        return;
    }
    m_second = new TimelineView(m_doc, m_playback, this);
    m_second->setSecond();
    m_second->setFrameWidth(prefs->value("timeline/splitWidth", m_view->frameWidth()).toInt());
    m_views->addWidget(m_second);
    m_second->show();
    m_view->setMinimumWidth(m_view->treeWidth() + kit::px(80));
    m_second->setMinimumWidth(kit::px(80));
    m_views->setStretchFactor(0, 3);
    m_views->setStretchFactor(1, 2);
    m_views->setSizes({ 3000, 2000 });
    // Rows stay side by side.
    connect(m_view->verticalBar(), &QScrollBar::valueChanged, m_second->verticalBar(), &QScrollBar::setValue);
    connect(m_second->verticalBar(), &QScrollBar::valueChanged, m_view->verticalBar(), &QScrollBar::setValue);
    connect(m_view, &TimelineView::rowHeightChanged, m_second, &TimelineView::setRowHeight);
    connect(m_second, &TimelineView::rowHeightChanged, m_view, &TimelineView::setRowHeight);
    connect(m_second, &TimelineView::frameWidthChanged, this,
        [](int w) { Preferences::instance()->setValue(QStringLiteral("timeline/splitWidth"), w); });
    if (m_canvas)
        connect(m_canvas, &CanvasView::cachedFramesChanged, m_second,
            [view = m_second, canvas = m_canvas]() { view->setReadyFrames(canvas->cachedFrames()); });
    // The far end: what the first view does not show.
    QTimer::singleShot(0, m_second, [this] {
        if (m_second && !m_second->property("wpPlaced").toBool())
            m_second->showFrom(m_view->firstShownFrame() + m_view->gridViewport().width() / m_view->frameWidth());
    });
}

kit::IconButton *TimelinePanel::button(const char *command, const QString &iconName, const QString &tip)
{
    auto *b = new kit::IconButton(iconName, tip, this);
    b->setExtent(28);
    if (!command)
        return b;
    connect(b, &QToolButton::clicked, this, [command]() { trigger(command); });
    auto hint = [b, command, tip]() {
        const QAction *a = ActionManager::instance()->action(QString::fromLatin1(command));
        const QString keys = a ? a->shortcut().toString(QKeySequence::NativeText) : QString();
        b->setToolTip(keys.isEmpty() ? tip : QStringLiteral("%1  (%2)").arg(tip, keys));
    };
    connect(ActionManager::instance(), &ActionManager::shortcutsChanged, b, hint);
    hint();
    return b;
}

QWidget *TimelinePanel::makeBar()
{
    auto *bar = new Bar(this);
    auto *h = new QHBoxLayout(bar);
    h->setContentsMargins(8, 2, 8, 2);
    h->setSpacing(kit::px(2));

    // Layers.
    auto *add = button(nullptr, QStringLiteral("actions/add"), tr("New Layer"));
    connect(add, &QToolButton::clicked, this, [this, add]() {
        QMenu menu(this);
        auto entry = [&menu](const QString &iconName, const QString &text, const char *command) {
            if (ActionManager::instance()->action(QString::fromLatin1(command)))
                menu.addAction(icon(iconName), text, [command]() { trigger(command); });
        };
        entry(QStringLiteral("actions/layer-drawing"), tr("Drawing Layer"), "layer.newDrawing");
        entry(QStringLiteral("actions/layer-group"), tr("Folder"), "layer.newGroup");
        entry(QStringLiteral("actions/layer-peg"), tr("Peg (moves the layers in it)"), "layer.newPeg");
        entry(QStringLiteral("layers/adjustment"), tr("Adjustment Layer"), "layer.newAdjustment");
        entry(QStringLiteral("layers/generator"), tr("Gradient Layer"), "layer.newGenerator.gradient");
        entry(QStringLiteral("layers/generator"), tr("Colour Layer"), "layer.newGenerator.solid");
        menu.addSeparator();
        entry(QStringLiteral("actions/import"), tr("Image..."), "file.importImage");
        entry(QStringLiteral("actions/import"), tr("Image Sequence..."), "file.importSequence");
        entry(QStringLiteral("actions/import"), tr("Video..."), "file.importVideo");
        entry(QStringLiteral("actions/import"), tr("Pages from a Project..."), "file.importPages");
        entry(QStringLiteral("actions/import"), tr("Sound..."), "file.importSound");
        entry(QStringLiteral("actions/duplicate"), tr("Duplicate This Layer"), "layer.duplicate");
        menu.exec(add->mapToGlobal(QPoint(0, -menu.sizeHint().height() - 4)));
    });
    h->addWidget(add);
    h->addWidget(button("layer.delete", QStringLiteral("actions/delete"), tr("Delete Layer")));
    m_autoKey = button(nullptr, QStringLiteral("actions/keyframe"),
        tr("Auto Key: moving a layer sets a keyframe"));
    m_autoKey->setCheckable(true);
    connect(m_autoKey, &QToolButton::clicked, this, [this](bool on) {
        ViewOptions v = m_doc->viewOptions();
        v.animateMode = on;
        m_doc->setViewOptions(v);
    });
    h->addWidget(m_autoKey);
    h->addStretch(1);

    // Playing.
    m_loop = button(nullptr, QStringLiteral("actions/loop"), tr("Loop"));
    m_loop->setCheckable(true);
    m_loop->setEnabled(m_playback);
    connect(m_loop, &QToolButton::clicked, this, [this](bool on) { m_playback->setLoop(on); });
    h->addWidget(m_loop);
    if (m_playback) {
        auto *sound = m_playback->sound();
        auto *mute = button(nullptr, QStringLiteral("sound/speaker"), tr("Mute sound"));
        mute->setCheckable(true);
        connect(mute, &QToolButton::toggled, sound, &SoundPlayer::setMuted);
        h->addWidget(mute);
        auto *level = new kit::SliderBar({}, 0, 100, 100, 0, bar);
        level->setToolTip(tr("Playback volume"));
        level->setSuffix("%");
        level->setFixedWidth(kit::px(74));
        connect(level, &kit::SliderBar::valueChanged, sound, [sound](double v) { sound->setVolume(v / 100); });
        h->addWidget(level);
        auto *scrub = button(nullptr, QStringLiteral("sound/scrub"), tr("Hear sound while scrubbing"));
        scrub->setCheckable(true);
        scrub->setChecked(sound->scrubbing);
        connect(scrub, &QToolButton::toggled, sound, [sound](bool on) { sound->scrubbing = on; });
        h->addWidget(scrub);
    }
    auto step = [this](const QString &iconName, const QString &tip, void (PlaybackController::*go)()) {
        auto *b = button(nullptr, iconName, tip);
        b->setEnabled(m_playback);
        connect(b, &QToolButton::clicked, this, [this, go]() { (m_playback->*go)(); });
        return b;
    };
    h->addWidget(step(QStringLiteral("actions/first"), tr("First Frame"), &PlaybackController::firstFrame));
    h->addWidget(
        step(QStringLiteral("actions/prev"), tr("Previous Frame"), &PlaybackController::previousFrame));
    m_play = step(QStringLiteral("actions/play"), tr("Play"), &PlaybackController::toggle);
    m_play->setExtent(32);
    h->addWidget(m_play);
    h->addWidget(step(QStringLiteral("actions/next"), tr("Next Frame"), &PlaybackController::nextFrame));
    h->addWidget(step(QStringLiteral("actions/last"), tr("Last Frame"), &PlaybackController::lastFrame));
    h->addSpacing(kit::px(12));

    // Drawings; a selected range of cels brings its own buttons.
    auto group = [this, bar, h]() {
        auto *w = new QWidget(bar);
        auto *l = new QHBoxLayout(w);
        l->setContentsMargins(0, 0, 0, 0);
        l->setSpacing(h->spacing());
        h->addWidget(w);
        return w;
    };
    m_drawingButtons = group();
    auto one = [this](const char *command, const char *iconName, const QString &tip) {
        m_drawingButtons->layout()->addWidget(button(command, QLatin1String(iconName), tip));
    };
    one("timeline.decrease", "actions/remove", tr("Hold One Frame Less"));
    one("timeline.increase", "actions/add", tr("Hold One Frame More"));
    one("drawing.new", "actions/new", tr("New Drawing"));
    one("drawing.duplicate", "actions/duplicate", tr("Duplicate Drawing"));
    one("drawing.markKey", "shell/mark", tr("Mark as Key Drawing"));
    one("timeline.clearCells", "shell/clear-cel", tr("Clear Frames"));

    m_celButtons = group();
    auto cel = [this](const char *iconName, const QString &tip, std::function<void()> run) {
        auto *b = button(nullptr, QLatin1String(iconName), tip);
        connect(b, &QToolButton::clicked, this, std::move(run));
        m_celButtons->layout()->addWidget(b);
        return b;
    };
    auto selected = [this]() { return m_doc->effectiveCellSelection(); };
    cel("actions/copy", tr("Copy Cels  (Ctrl+C)"), [this]() { m_view->copyCels(); refreshCels(); });
    cel("actions/cut", tr("Cut Cels  (Ctrl+X)"), [this]() { m_view->cutCels(); refreshCels(); });
    m_paste = cel("actions/paste", tr("Paste Cels  (Ctrl+V)"), [this]() { m_view->pasteCels(); });
    cel("actions/duplicate", tr("Duplicate: the same frames once more  (Ctrl+D)"),
        [this]() { m_view->duplicateCels(); });
    cel("actions/swap", tr("Reverse"), [this, selected]() { cels::reverse(*m_doc, selected()); });
    cel("actions/cel-extend", tr("Extend: hold each drawing over the empty frames"),
        [this, selected]() { cels::extend(*m_doc, selected()); });
    cel("shell/clear-cel", tr("Clear: the frames become empty  (Del)"),
        [this, selected]() { cels::clear(*m_doc, selected()); });
    cel("actions/delete", tr("Delete: later cels move up  (Shift+Del)"),
        [this, selected]() { cels::remove(*m_doc, selected()); });
    m_multiButtons = group();
    auto many = [this](const char *iconName, const QString &tip, std::function<void()> run) {
        auto *b = button(nullptr, QLatin1String(iconName), tip);
        connect(b, &QToolButton::clicked, this, std::move(run));
        m_multiButtons->layout()->addWidget(b);
    };
    many("tools/transform", tr("Move, scale and turn all drawings in the range"),
        [this]() { m_view->openMultiTransform(); });
    many("actions/tint", tr("Recolour all drawings in the range with the current colour"),
        [this]() { multiframe::recolour(*m_doc); });
    many("shell/clear-cel", tr("Clear all drawings in the range"),
        [this]() { multiframe::clear(*m_doc); });
    m_multi = button(nullptr, QStringLiteral("actions/multi-frame"),
        tr("Multi-frame: edit the drawings around the playhead together"));
    m_multi->setCheckable(true);
    connect(m_multi, &QToolButton::clicked, this, [this](bool on) { multiframe::setOn(*m_doc, on); });
    h->addWidget(m_multi);
    h->addStretch(1);

    // Time.
    m_time = new QToolButton(bar);
    m_time->setObjectName(QStringLiteral("topChip"));
    m_time->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_time->setFocusPolicy(Qt::NoFocus);
    m_time->setToolTip(tr("Frame, time and length. Click to change them."));
    connect(m_time, &QToolButton::clicked, this, &TimelinePanel::openTime);
    h->addWidget(m_time);
    m_zoom = new QSlider(Qt::Horizontal, bar);
    m_zoom->setRange(6, 60);
    m_zoom->setValue(m_view->frameWidth());
    m_zoom->setFixedWidth(kit::px(90));
    m_zoom->setFocusPolicy(Qt::NoFocus);
    m_zoom->setToolTip(tr("Frame width (Ctrl+wheel). Alt+wheel changes the row height."));
    connect(m_zoom, &QSlider::valueChanged, m_view, &TimelineView::setFrameWidth);
    connect(m_view, &TimelineView::frameWidthChanged, this, [this](int w) {
        QSignalBlocker b(m_zoom);
        m_zoom->setValue(w);
    });
    h->addWidget(m_zoom);
    m_split = button(nullptr, QStringLiteral("actions/split-view"),
        tr("Second view: another part of the scene beside this one, with its own zoom"));
    m_split->setCheckable(true);
    connect(m_split, &QToolButton::toggled, this, &TimelinePanel::setSplit);
    h->addWidget(m_split);
    m_options = button(nullptr, QStringLiteral("actions/settings"), tr("Timeline Options"));
    connect(m_options, &QToolButton::clicked, this, &TimelinePanel::openOptions);
    h->addWidget(m_options);
    m_collapse = button(nullptr, QStringLiteral("actions/expand"), tr("Fold down to the buttons"));
    connect(m_collapse, &QToolButton::clicked, this, [this]() { setCollapsed(!m_collapsed); });
    h->addWidget(m_collapse);
    return bar;
}

QString TimelinePanel::timeText() const
{
    if (!m_doc)
        return {};
    const Scene &s = m_doc->scene();
    return tr("%1   %2 / %3").arg(m_doc->currentFrame() + 1).arg(
        secondsPlusFrames(m_doc->currentFrame(), s.fps), secondsPlusFrames(s.frameCount, s.fps));
}

void TimelinePanel::openTime()
{
    if (!m_doc)
        return;
    if (m_card && m_card->isVisible()) {
        m_card->dismiss();
        return;
    }
    if (m_card)
        m_card->deleteLater();
    m_card = new kit::Card(this);
    auto *form = new OptionsForm;
    form->setMinimumWidth(kit::px(250));
    const Scene &s = m_doc->scene();
    form->addSlider(tr("Frame"), 1, std::max(1, s.frameCount), m_doc->currentFrame() + 1, 0,
        [this](double v) { m_doc->setCurrentFrame(int(v) - 1); });
    auto apply = [this](int length, double fps) {
        const Scene &s = m_doc->scene();
        if (length != s.frameCount || !qFuzzyCompare(fps, s.fps))
            m_doc->setSceneSettings(s.width, s.height, fps, length, s.backgroundColor);
    };
    auto *length = form->addSlider(
        tr("Length"), 1, 99999, s.frameCount, 0, [this, apply](double v) { apply(int(v), m_doc->scene().fps); },
        tr(" frames"));
    length->setCurve(3.0);
    static constexpr double kRates[] = { 8, 12, 15, 23.976, 24, 25, 29.97, 30, 48, 50, 60 };
    QStringList names;
    int current = -1;
    for (int i = 0; i < int(std::size(kRates)); ++i) {
        names << QString::number(kRates[i]);
        if (std::abs(kRates[i] - s.fps) < 0.0015)
            current = i;
    }
    if (current < 0) {
        names << QString::number(s.fps);
        current = int(names.size()) - 1;
    }
    form->addCombo(tr("Frames per Second"), names, current, [this, apply, names](int i) {
        apply(m_doc->scene().frameCount, names.value(i).toDouble());
    });
    if (m_playback)
        form->addCombo(tr("Play at"), { tr("25%"), tr("50%"), tr("100%"), tr("200%") },
            m_playback->speed() < 0.3 ? 0 : m_playback->speed() < 0.8 ? 1 : m_playback->speed() < 1.5 ? 2 : 3,
            [this](int i) { m_playback->setSpeed(std::array { 0.25, 0.5, 1.0, 2.0 }[size_t(std::clamp(i, 0, 3))]); });
    form->addCombo(tr("Rows"), { tr("Slim"), tr("Pictures"), tr("Large") },
        m_view->rowHeight() < 32 ? 0 : m_view->rowHeight() < 48 ? 1 : 2,
        [this](int i) { m_view->setRowHeight(std::array { 24, 36, 60 }[size_t(std::clamp(i, 0, 2))]); });
    m_card->setContent(form);
    m_card->openAt(m_time, Qt::TopEdge);
}

void TimelinePanel::refreshPlaying()
{
    const bool playing = m_playback && m_playback->isPlaying();
    m_play->setIconName(playing ? QStringLiteral("actions/pause") : QStringLiteral("actions/play"));
    m_play->setToolTip(playing ? tr("Pause") : tr("Play"));
}

void TimelinePanel::refresh()
{
    if (!m_doc)
        return;
    m_time->setText(timeText());
    m_autoKey->setChecked(m_doc->viewOptions().animateMode);
    m_multi->setChecked(multiframe::isOn(*m_doc));
    if (m_playback)
        m_loop->setChecked(m_playback->loop());
}

WP_REGISTER_PANEL({ "timeline", QT_TRANSLATE_NOOP("wp::Panels", "Timeline"),
    Qt::BottomDockWidgetArea, true, 10, "bottom", [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new TimelinePanel(ctx, parent);
    } })

WP_REGISTER_COMMAND({ "timeline.split", QT_TRANSLATE_NOOP("wp::Commands", "Second Timeline View"), "Timeline", 905,
    {},
    [](const AppContext &ctx) {
        auto *window = qobject_cast<MainWindow *>(ctx.window);
        if (!window)
            return;
        window->showPanel(QStringLiteral("timeline"));
        if (auto *panel = window->findChild<TimelinePanel *>())
            panel->setSplit(!panel->isSplit());
    },
    {},
    [](const AppContext &ctx) {
        const auto *panel = ctx.window ? ctx.window->findChild<TimelinePanel *>() : nullptr;
        return panel && panel->isSplit();
    } })

} // namespace wp
