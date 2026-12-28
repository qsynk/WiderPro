#include "panels/timeline/TimelinePanel.h"

#include "app/ActionManager.h"
#include "app/PlaybackController.h"
#include "app/Theme.h"
#include "core/Timesheet.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/Kit.h"

#include <QHBoxLayout>
#include <QMenu>
#include <QPainter>
#include <QSlider>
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
    root->addWidget(m_view, 1);
    root->addWidget(makeBar());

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
    refresh();
    refreshPlaying();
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

    // Drawings.
    h->addWidget(button("timeline.decrease", QStringLiteral("actions/remove"), tr("Hold One Frame Less")));
    h->addWidget(button("timeline.increase", QStringLiteral("actions/add"), tr("Hold One Frame More")));
    h->addWidget(button("drawing.new", QStringLiteral("actions/new"), tr("New Drawing")));
    h->addWidget(button("drawing.duplicate", QStringLiteral("actions/duplicate"), tr("Duplicate Drawing")));
    h->addWidget(button("drawing.markKey", QStringLiteral("shell/mark"), tr("Mark as Key Drawing")));
    h->addWidget(button("timeline.clearCells", QStringLiteral("shell/clear-cel"), tr("Clear Frames")));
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
    if (m_playback)
        m_loop->setChecked(m_playback->loop());
}

WP_REGISTER_PANEL({ "timeline", QT_TRANSLATE_NOOP("wp::Panels", "Timeline"),
    Qt::BottomDockWidgetArea, true, 10, "bottom", [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new TimelinePanel(ctx, parent);
    } })

} // namespace wp
