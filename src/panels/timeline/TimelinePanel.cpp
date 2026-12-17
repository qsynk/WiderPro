#include "panels/timeline/TimelinePanel.h"

#include "app/ActionManager.h"
#include "app/PlaybackController.h"
#include "app/Theme.h"

#include <QDoubleSpinBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {

QToolButton *makeButton(QWidget *parent, const QString &tip, bool checkable = false)
{
    auto *b = new QToolButton(parent);
    b->setAutoRaise(true);
    b->setToolTip(tip);
    b->setCheckable(checkable);
    b->setIconSize(QSize(16, 16));
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}

void setButtonIcon(QToolButton *b, const QString &name, const QString &fallbackText)
{
    const QIcon ic = icon(name);
    b->setIcon(ic);
    b->setText(ic.isNull() ? fallbackText : QString());
    b->setToolButtonStyle(ic.isNull() ? Qt::ToolButtonTextOnly : Qt::ToolButtonIconOnly);
}

QFrame *makeSeparator(QWidget *parent)
{
    auto *f = new QFrame(parent);
    f->setFrameShape(QFrame::VLine);
    f->setFrameShadow(QFrame::Plain);
    f->setFixedHeight(18);
    f->setStyleSheet(QStringLiteral("color: palette(mid);"));
    return f;
}

QLabel *makeLabel(QWidget *parent, const QString &text)
{
    auto *l = new QLabel(text, parent);
    l->setProperty("dim", true);
    return l;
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

    auto *bar = new QWidget(this);
    auto *h = new QHBoxLayout(bar);
    h->setContentsMargins(6, 3, 6, 3);
    h->setSpacing(2);

    m_first = makeButton(bar, tr("First Frame"));
    m_prev = makeButton(bar, tr("Previous Frame"));
    m_play = makeButton(bar, tr("Play / Pause"));
    m_next = makeButton(bar, tr("Next Frame"));
    m_last = makeButton(bar, tr("Last Frame"));
    m_loop = makeButton(bar, tr("Loop"), true);
    m_onion = makeButton(bar, tr("Onion Skin"), true);
    m_addDrawing = makeButton(bar, tr("New Drawing Layer"));
    m_addPeg = makeButton(bar, tr("New Peg"));
    m_addGroup = makeButton(bar, tr("New Group"));
    m_delete = makeButton(bar, tr("Delete Layer"));

    for (QToolButton *b : { m_first, m_prev, m_play, m_next, m_last, m_loop })
        h->addWidget(b);
    h->addSpacing(4);
    h->addWidget(makeSeparator(bar));
    h->addSpacing(4);

    h->addWidget(makeLabel(bar, tr("Frame")));
    m_frame = new QSpinBox(bar);
    m_frame->setRange(1, 1);
    m_frame->setKeyboardTracking(false);
    m_frame->setToolTip(tr("Current frame"));
    h->addWidget(m_frame);
    h->addSpacing(4);
    h->addWidget(makeLabel(bar, tr("Length")));
    m_length = new QSpinBox(bar);
    m_length->setRange(1, 99999);
    m_length->setKeyboardTracking(false);
    m_length->setToolTip(tr("Scene length in frames"));
    h->addWidget(m_length);
    h->addSpacing(4);
    h->addWidget(makeLabel(bar, tr("FPS")));
    m_fps = new QDoubleSpinBox(bar);
    m_fps->setRange(1.0, 120.0); // Same limit as Document and ProjectIO
    m_fps->setDecimals(3);
    m_fps->setKeyboardTracking(false);
    m_fps->setToolTip(tr("Frames per second"));
    h->addWidget(m_fps);
    h->addSpacing(4);
    h->addWidget(m_onion);
    h->addSpacing(4);
    h->addWidget(makeSeparator(bar));
    h->addSpacing(4);
    h->addWidget(m_addDrawing);
    h->addWidget(m_addPeg);
    h->addWidget(m_addGroup);
    h->addWidget(m_delete);
    h->addStretch(1);
    auto *zoomIcon = new QLabel(bar);
    zoomIcon->setProperty("dim", true);
    zoomIcon->setText(tr("Zoom"));
    h->addWidget(zoomIcon);
    m_zoom = new QSlider(Qt::Horizontal, bar);
    m_zoom->setRange(6, 40);
    m_zoom->setValue(16);
    m_zoom->setFixedWidth(110);
    m_zoom->setToolTip(tr("Frame zoom"));
    h->addWidget(m_zoom);
    root->addWidget(bar);

    auto *line = new QFrame(this);
    line->setFrameShape(QFrame::HLine);
    line->setStyleSheet(QStringLiteral("color: palette(mid);"));
    root->addWidget(line);

    m_view = new TimelineView(m_doc, m_playback, this);
    root->addWidget(m_view, 1);

    refreshIcons();
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this,
        &TimelinePanel::refreshIcons);

    // --- Wiring -------------------------------------------------------------
    Document *doc = m_doc;
    PlaybackController *pb = m_playback;
    auto step = [doc, pb](int delta, bool toEnd, bool toStart) {
        return [doc, pb, delta, toEnd, toStart]() {
            if (!doc)
                return;
            if (pb) {
                if (toStart)
                    pb->firstFrame();
                else if (toEnd)
                    pb->lastFrame();
                else if (delta > 0)
                    pb->nextFrame();
                else
                    pb->previousFrame();
            } else if (toStart) {
                doc->setCurrentFrame(0);
            } else if (toEnd) {
                doc->setCurrentFrame(doc->scene().frameCount - 1);
            } else {
                doc->setCurrentFrame(doc->currentFrame() + delta);
            }
        };
    };
    connect(m_first, &QToolButton::clicked, this, step(0, false, true));
    connect(m_prev, &QToolButton::clicked, this, step(-1, false, false));
    connect(m_next, &QToolButton::clicked, this, step(1, false, false));
    connect(m_last, &QToolButton::clicked, this, step(0, true, false));
    connect(m_play, &QToolButton::clicked, this, [pb]() {
        if (pb)
            pb->toggle();
    });
    connect(m_loop, &QToolButton::toggled, this, [pb](bool on) {
        if (pb)
            pb->setLoop(on);
    });
    if (pb) {
        connect(pb, &PlaybackController::playingChanged, this, [this]() { refreshIcons(); });
        connect(pb, &PlaybackController::settingsChanged, this, [this]() { syncHeader(); });
    } else {
        m_play->setEnabled(false);
        m_loop->setEnabled(false);
    }

    connect(m_frame, &QSpinBox::valueChanged, this, [doc](int v) {
        if (doc)
            doc->setCurrentFrame(v - 1);
    });
    auto applySettings = [doc](int length, double fps) {
        if (!doc)
            return;
        const Scene &s = doc->scene();
        if (length == s.frameCount && qFuzzyCompare(fps, s.fps))
            return;
        doc->setSceneSettings(s.width, s.height, fps, length, s.backgroundColor);
    };
    connect(m_length, &QSpinBox::valueChanged, this,
        [this, applySettings](int v) { applySettings(v, m_fps->value()); });
    connect(m_fps, &QDoubleSpinBox::valueChanged, this,
        [this, applySettings](double v) { applySettings(m_length->value(), v); });
    connect(m_onion, &QToolButton::toggled, this, [doc](bool on) {
        if (!doc)
            return;
        OnionSkinSettings s = doc->onionSkin();
        if (s.enabled != on) {
            s.enabled = on;
            doc->setOnionSkin(s);
        }
    });
    auto runOr = [](const char *id, std::function<void()> fallback) {
        return [id, fallback]() {
            if (QAction *a = ActionManager::instance()->action(QString::fromLatin1(id)))
                a->trigger();
            else
                fallback();
        };
    };
    connect(m_addDrawing, &QToolButton::clicked, this, runOr("layer.newDrawing", [doc]() {
        if (doc)
            doc->addLayer(LayerType::Drawing);
    }));
    connect(m_addPeg, &QToolButton::clicked, this, runOr("layer.newPeg", [doc]() {
        if (doc)
            doc->addLayer(LayerType::Peg);
    }));
    connect(m_addGroup, &QToolButton::clicked, this, runOr("layer.newGroup", [doc]() {
        if (doc)
            doc->addLayer(LayerType::Group);
    }));
    connect(m_delete, &QToolButton::clicked, this, [doc]() {
        if (doc && doc->currentLayer())
            doc->removeLayer(doc->currentLayerUid());
    });
    connect(m_zoom, &QSlider::valueChanged, m_view, &TimelineView::setFrameWidth);
    connect(m_view, &TimelineView::frameWidthChanged, this, [this](int w) {
        QSignalBlocker b(m_zoom);
        m_zoom->setValue(w);
    });

    if (doc) {
        connect(doc, &Document::documentReset, this, &TimelinePanel::syncHeader);
        connect(doc, &Document::currentFrameChanged, this, &TimelinePanel::syncHeader);
        connect(doc, &Document::sceneSettingsChanged, this, &TimelinePanel::syncHeader);
        connect(doc, &Document::onionSkinChanged, this, &TimelinePanel::syncHeader);
        connect(doc, &Document::layersChanged, this, &TimelinePanel::syncHeader);
    }
    syncHeader();
}

void TimelinePanel::refreshIcons()
{
    setButtonIcon(m_first, QStringLiteral("actions/first"), QStringLiteral("|<"));
    setButtonIcon(m_prev, QStringLiteral("actions/prev"), QStringLiteral("<"));
    const bool playing = m_playback && m_playback->isPlaying();
    setButtonIcon(m_play, playing ? QStringLiteral("actions/pause") : QStringLiteral("actions/play"),
        playing ? QStringLiteral("||") : QStringLiteral(">"));
    setButtonIcon(m_next, QStringLiteral("actions/next"), QStringLiteral(">"));
    setButtonIcon(m_last, QStringLiteral("actions/last"), QStringLiteral(">|"));
    setButtonIcon(m_loop, QStringLiteral("actions/loop"), tr("Loop"));
    setButtonIcon(m_onion, QStringLiteral("actions/onion-skin"), tr("Onion"));
    setButtonIcon(m_addDrawing, QStringLiteral("actions/layer-drawing"), QStringLiteral("+D"));
    setButtonIcon(m_addPeg, QStringLiteral("actions/layer-peg"), QStringLiteral("+P"));
    setButtonIcon(m_addGroup, QStringLiteral("actions/layer-group"), QStringLiteral("+G"));
    setButtonIcon(m_delete, QStringLiteral("actions/delete"), QStringLiteral("x"));
}

void TimelinePanel::syncHeader()
{
    if (!m_doc)
        return;
    const Scene &s = m_doc->scene();
    {
        QSignalBlocker b1(m_frame), b2(m_length), b3(m_fps), b4(m_onion), b5(m_loop);
        m_length->setValue(s.frameCount);
        m_frame->setRange(1, std::max(1, s.frameCount));
        m_frame->setValue(m_doc->currentFrame() + 1);
        m_fps->setValue(s.fps);
        m_onion->setChecked(m_doc->onionSkin().enabled);
        if (m_playback)
            m_loop->setChecked(m_playback->loop());
    }
    // Icons are refreshed on construction, theme change and play/pause only:
    // this runs on every playback frame.
}

WP_REGISTER_PANEL({ "timeline", QT_TRANSLATE_NOOP("wp::Panels", "Timeline"),
    Qt::BottomDockWidgetArea, true, 10, "bottom", [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new TimelinePanel(ctx, parent);
    } })

} // namespace wp
