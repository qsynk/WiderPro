#include "tools/camera/CameraOptions.h"

#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "tools/ToolManager.h"
#include "tools/camera/CameraInset.h"
#include "tools/camera/CameraSwitches.h"
#include "tools/camera/CameraTool.h"
#include "tools/camera/CameraTrack.h"
#include "tools/camera/DepthView.h"
#include "tools/camera/LookThrough.h"
#include "widgets/OptionsForm.h"

#include <QCheckBox>
#include <QLabel>
#include <QProgressDialog>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace wp {

CameraOptions::CameraOptions(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
    , m_doc(ctx.doc)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *form = new OptionsForm(this);
    layout->addWidget(form);

    const auto button = [form](const QString &label, const QString &tip) {
        auto *b = new QPushButton(label, form);
        b->setToolTip(tip);
        form->addFullWidthWidget(b);
        return b;
    };
    connect(button(tr("Look through"),
                tr("Look through the camera (Shift+V): see exactly what is exported and move it "
                   "by hand")),
        &QPushButton::clicked, this, [this] { LookThrough::toggle(m_ctx.canvas); });
    m_autoKey = form->addCheck(
        tr("Auto key"), true,
        [this](bool on) {
            ViewOptions v = m_doc->viewOptions();
            v.animateMode = on;
            m_doc->setViewOptions(v);
        },
        tr("On: a change is a key at this frame. Off: it moves the whole camera move."));

    form->addSection(tr("Follow"));
    m_status = form->addNote(QString());
    connect(button(tr("Follow this layer"),
                tr("The camera goes after the current layer, group or peg")),
        &QPushButton::clicked, this, &CameraOptions::followLayer);
    connect(button(tr("Follow the selection"),
                tr("Tracks what lies in the selected area through the frames")),
        &QPushButton::clicked, this, &CameraOptions::followSelection);
    m_pick = button(tr("Click it on the canvas"),
        tr("Click what to follow on a few frames, or drag a box around it. The camera goes "
           "smoothly through the points."));
    m_pick->setCheckable(true);
    connect(m_pick, &QPushButton::clicked, this, [this](bool on) {
        if (!m_ctx.tools)
            return;
        auto *tool = qobject_cast<CameraTool *>(m_ctx.tools->tool(QStringLiteral("camera")));
        if (!tool)
            return;
        m_ctx.tools->setCurrentTool(tool);
        tool->setPicking(on);
    });
    m_track = button(tr("Track from here"),
        tr("Finds what is in the box in the following frames by comparing the drawings. Where it "
           "goes wrong, click it again and track from there."));
    connect(m_track, &QPushButton::clicked, this, &CameraOptions::track);

    const auto slider = [this, form](const QString &label, double lo, double hi, double value,
                            const QString &key, const QString &suffix,
                            const std::function<void(CameraFollow &, double)> &set) {
        return form->addSlider(
            label, lo, hi, value, 0,
            [this, label, key, set](double v) {
                change(label, [&](CameraFollow &f) { set(f, v); }, key);
            },
            suffix);
    };
    m_on = form->addCheck(tr("Following"), true, [this](bool on) {
        change(tr("Follow On or Off"), [on](CameraFollow &f) { f.enabled = on; });
    });
    m_closeness = slider(tr("Closeness"), 0, 100, 70, QStringLiteral("close"), QStringLiteral(" %"),
        [](CameraFollow &f, double v) { f.closeness = v; });
    m_deadZone = slider(tr("Dead zone"), 0, 80, 0, QStringLiteral("dead"), QStringLiteral(" %"),
        [](CameraFollow &f, double v) { f.deadZone = v; });
    m_lookAhead = slider(tr("Look ahead"), 0, 48, 0, QStringLiteral("ahead"), QString(),
        [](CameraFollow &f, double v) { f.lookAhead = int(v); });
    m_horizontal = form->addCheck(tr("Left and right"), true, [this](bool on) {
        change(tr("Follow Left and Right"), [on](CameraFollow &f) { f.horizontal = on; });
    });
    m_vertical = form->addCheck(tr("Up and down"), true, [this](bool on) {
        change(tr("Follow Up and Down"), [on](CameraFollow &f) { f.vertical = on; });
    });
    m_inside = form->addCheck(
        tr("Stay on the background"), false, [this](bool on) { stayInside(on); },
        tr("The frame never goes past the edge of the background picture"));

    form->addSection(tr("Frames and box"), true);
    m_from = slider(tr("From frame"), 1, 2000, 1, QStringLiteral("from"), QString(),
        [](CameraFollow &f, double v) { f.from = int(v) - 1; });
    m_to = slider(tr("To frame"), 1, 2000, 2000, QStringLiteral("to"), QString(),
        [this](CameraFollow &f, double v) {
            f.to = int(v) >= m_doc->scene().frameCount ? -1 : int(v) - 1;
        });
    m_blendIn = slider(tr("Blend in"), 0, 96, 0, QStringLiteral("in"), QString(),
        [](CameraFollow &f, double v) { f.blendIn = int(v); });
    m_blendOut = slider(tr("Blend out"), 0, 96, 0, QStringLiteral("out"), QString(),
        [](CameraFollow &f, double v) { f.blendOut = int(v); });
    m_boxW = slider(tr("Box width"), 8, 2000, 160, QStringLiteral("boxw"), QStringLiteral(" px"),
        [](CameraFollow &f, double v) { f.box.setWidth(v); });
    m_boxH = slider(tr("Box height"), 8, 2000, 160, QStringLiteral("boxh"), QStringLiteral(" px"),
        [](CameraFollow &f, double v) { f.box.setHeight(v); });

    form->addSection(tr("Moves"), true);
    form->addCombo(tr("Move"),
        { tr("Push in"), tr("Pull out"), tr("Pan left"), tr("Pan right"), tr("Truck in"),
            tr("Whip pan"), tr("Zoom burst"), tr("Arc and roll"), tr("Focus on this layer"),
            tr("Small shake"), tr("Strong shake"), tr("Handheld") },
        0, [this](int i) { m_move = i; });
    form->addSlider(tr("Length"), 2, 480, m_length, 0, [this](double v) { m_length = int(v); },
        tr(" frames"));
    form->addCombo(tr("Ease"), { tr("Soft"), tr("Even"), tr("Starts slowly"), tr("Ends slowly") }, 0,
        [this](int i) { m_ease = i; });
    connect(button(tr("Add at this frame"),
                tr("Keys the move from the current frame on; change the keys on the canvas")),
        &QPushButton::clicked, this,
        [this] { addMove(CameraMove(m_move), m_length, CameraEase(m_ease)); });

    form->addSection(tr("Depth"), true);
    form->addFullWidthWidget(new DepthView(m_doc, form));

    form->addSection(tr("Cameras"), true);
    m_cameras = form->addNote(QString());
    connect(button(tr("New camera from here"),
                tr("A second camera for this cut, switched in at this frame")),
        &QPushButton::clicked, this, [this] { cameras::add(*m_doc, m_doc->currentFrame()); });
    m_next = button(tr("Switch camera here"),
        tr("From this frame on, the next camera is on. The track above the layers shows it."));
    connect(m_next, &QPushButton::clicked, this, [this] {
        cameras::switchTo(*m_doc, m_doc->currentFrame(),
            (camera() + 1) % m_doc->scene().rig.cameraCount());
    });
    connect(button(tr("Camera view picture"),
                tr("A small picture of what the camera sees stays on the canvas")),
        &QPushButton::clicked, this, [this] { CameraInset::toggle(m_ctx.canvas); });

    form->addSection(tr("Finish"));
    m_fit = form->addCheck(
        tr("Fit background to camera path"), false,
        [this](bool on) { fitBackground(on); },
        tr("Shows how large the picture of the current layer has to be so that its edge is never "
           "seen"));
    m_bake = button(tr("Turn into keys"),
        tr("Writes the followed move as camera keys, one a frame, and switches following off"));
    connect(m_bake, &QPushButton::clicked, this, &CameraOptions::bake);
    m_stop = button(tr("Stop following"), tr("Forgets what the camera follows"));
    connect(m_stop, &QPushButton::clicked, this, &CameraOptions::stopFollowing);
    connect(button(tr("Reset camera"), tr("Puts the camera back on the whole picture")),
        &QPushButton::clicked, this, [this] {
            const int n = camera();
            m_doc->modifyCameraState(tr("Reset Camera"), [n](CameraState &s) {
                s.transform(n) = LayerTransform();
                s.rig.followOf(n) = CameraFollow();
            });
        });

    if (m_ctx.tools)
        if (auto *tool = qobject_cast<CameraTool *>(m_ctx.tools->tool(QStringLiteral("camera"))))
            connect(tool, &CameraTool::pickingChanged, m_pick, &QPushButton::setChecked);
    connect(m_doc, &Document::cameraChanged, this, &CameraOptions::sync);
    connect(m_doc, &Document::currentFrameChanged, this, &CameraOptions::sync);
    connect(m_doc, &Document::documentReset, this, &CameraOptions::sync);
    connect(m_doc, &Document::layersChanged, this, &CameraOptions::sync);
    connect(m_doc, &Document::viewOptionsChanged, this, &CameraOptions::sync);
    sync();
}

int CameraOptions::camera() const
{
    return m_doc->scene().rig.cameraAt(m_doc->currentFrame());
}

void CameraOptions::change(
    const QString &text, const std::function<void(CameraFollow &)> &fn, const QString &key)
{
    const int n = camera();
    CameraFollow next = m_doc->scene().rig.followOf(n);
    fn(next);
    if (next == m_doc->scene().rig.followOf(n))
        return;
    m_doc->modifyCameraState(
        text, [&](CameraState &s) { s.rig.followOf(n) = next; },
        key.isEmpty() ? QString() : QStringLiteral("camera-follow-%1-%2").arg(n).arg(key));
}

void CameraOptions::say(const QString &message)
{
    if (m_ctx.tools && m_ctx.tools->currentTool())
        m_ctx.tools->currentTool()->showMessage(message, 5000);
}

void CameraOptions::followLayer()
{
    const Layer *layer = m_doc->currentLayer();
    if (!layer) {
        say(tr("Choose a layer first."));
        return;
    }
    change(tr("Follow Layer"), [&](CameraFollow &f) {
        f.target = CameraFollow::Target::Layer;
        f.layer = layer->uid;
        f.enabled = true;
    });
}

void CameraOptions::followSelection()
{
    if (!m_doc->hasSelection()) {
        say(tr("Select what to follow first."));
        return;
    }
    const SelectionMask &mask = m_doc->selection();
    const QRectF area = mask.bounds();
    const Layer *layer = m_doc->currentLayer();
    const int frame = m_doc->currentFrame();
    change(tr("Follow Selection"), [&](CameraFollow &f) {
        f.target = CameraFollow::Target::Points;
        f.layer = layer && layer->isDrawingLayer()
                && camera::layerBounds(*layer, frame).intersects(area)
            ? layer->uid
            : 0;
        f.enabled = true;
        f.box = area.size().expandedTo(QSizeF(8, 8));
        f.points = { { frame, area.center() } };
    });
    track();
}

void CameraOptions::track()
{
    const Scene &s = m_doc->scene();
    const int frame = m_doc->currentFrame();
    const int n = camera();
    const CameraFollow &f = s.rig.followOf(n);
    if (f.target != CameraFollow::Target::Points || f.points.isEmpty()) {
        say(tr("Click what to follow first."));
        return;
    }
    const auto here = camera::targetAt(s, f, frame);
    const QRectF box(*here - QPointF(f.box.width(), f.box.height()) / 2, f.box);
    const int to = f.to < 0 ? s.frameCount - 1 : std::min(f.to, s.frameCount - 1);
    QProgressDialog progress(tr("Following the drawing…"), tr("Stop"), frame, std::max(frame + 1, to),
        window());
    progress.setWindowModality(Qt::ApplicationModal);
    progress.setMinimumDuration(500);
    const TrackResult result = trackDrawing(s, f.layer, box, frame, to, [&](int at) {
        progress.setValue(at);
        return !progress.wasCanceled();
    });
    progress.reset();
    if (result.points.size() < 2 && result.lostAt < 0)
        return;
    change(tr("Track"), [&](CameraFollow &next) {
        // Points after this frame are replaced by what was found.
        for (auto it = next.points.upperBound(frame); it != next.points.end();)
            it = next.points.erase(it);
        next.points.insert(result.points);
    });
    if (result.lostAt >= 0) {
        m_doc->setCurrentFrame(result.lostAt);
        say(tr("Lost it at frame %1. Click it there and track again.").arg(result.lostAt + 1));
    } else {
        say(tr("Tracked %1 frames.").arg(result.points.size()));
    }
}

void CameraOptions::stayInside(bool on)
{
    const Scene &s = m_doc->scene();
    const Layer *background = on ? camera::background(s, 0) : nullptr;
    if (on && !background) {
        say(tr("There is no picture as large as the frame to stay on."));
        sync();
        return;
    }
    change(tr("Stay on the Background"), [&](CameraFollow &f) {
        f.border = background ? camera::layerBounds(*background, 0) : QRectF();
        f.borderDepth = background ? camera::depthOf(*background, 0) : 0;
    });
}

void CameraOptions::addMove(CameraMove move, int frames, CameraEase ease)
{
    const Scene &s = m_doc->scene();
    const int from = m_doc->currentFrame();
    const int to = std::min(from + std::max(2, frames) - 1, s.frameCount - 1);
    if (to <= from) {
        say(tr("Go to an earlier frame: the move needs room."));
        return;
    }
    QRectF focus;
    if (move == CameraMove::FocusTo) {
        if (const Layer *l = m_doc->currentLayer())
            focus = camera::layerBounds(*l, to);
        if (focus.isEmpty()) {
            say(tr("Choose a layer with a drawing to focus on."));
            return;
        }
    }
    const int n = camera();
    m_doc->modifyCameraState(tr("Camera Move"), [&](CameraState &state) {
        camera::applyMove(state, n, move, from, to, ease, QSizeF(s.width, s.height), focus);
    });
}

void CameraOptions::fitBackground(bool on)
{
    auto *tool = m_ctx.tools
        ? qobject_cast<CameraTool *>(m_ctx.tools->tool(QStringLiteral("camera")))
        : nullptr;
    if (!tool)
        return;
    tool->setShowNeeded(on);
    if (!on)
        return;
    m_ctx.tools->setCurrentTool(tool);
    const QRectF needed = tool->neededArea();
    say(tr("The picture has to be at least %1 × %2 px.")
            .arg(std::ceil(needed.width()))
            .arg(std::ceil(needed.height())));
}

void CameraOptions::bake()
{
    const int n = camera();
    if (!m_doc->scene().rig.followOf(n).active())
        return;
    const Scene &s = m_doc->scene();
    m_doc->modifyCameraState(
        tr("Turn Follow into Keys"), [&](CameraState &state) { camera::bake(s, state, n); });
}

void CameraOptions::stopFollowing()
{
    change(tr("Stop Following"), [](CameraFollow &f) { f = CameraFollow(); });
}

void CameraOptions::sync()
{
    if (!m_doc)
        return;
    const Scene &s = m_doc->scene();
    const CameraFollow &f = s.rig.followOf(camera());
    const bool any = f.target != CameraFollow::Target::None;
    QString status = tr("The camera moves by its keys only.");
    if (f.target == CameraFollow::Target::Layer) {
        const Layer *l = s.findLayer(f.layer);
        status = l ? tr("Following the layer %1.").arg(l->name)
                   : tr("The followed layer is gone.");
    } else if (f.target == CameraFollow::Target::Points) {
        status = tr("Following %n point(s).", nullptr, int(f.points.size()));
    }
    m_status->setText(status);
    m_cameras->setText(s.rig.cameraCount() > 1
            ? tr("%1 is on at this frame.").arg(camera::name(camera()))
            : tr("One camera."));
    m_next->setEnabled(s.rig.cameraCount() > 1);
    const auto check = [](QCheckBox *box, bool on) {
        const QSignalBlocker quiet(box);
        box->setChecked(on);
    };
    check(m_autoKey, m_doc->viewOptions().animateMode);
    if (const auto *tool = m_ctx.tools
            ? qobject_cast<CameraTool *>(m_ctx.tools->tool(QStringLiteral("camera")))
            : nullptr)
        check(m_fit, tool->showsNeeded());
    check(m_on, f.enabled);
    check(m_horizontal, f.horizontal);
    check(m_vertical, f.vertical);
    check(m_inside, !f.border.isEmpty());
    m_closeness->setValue(f.closeness);
    m_deadZone->setValue(f.deadZone);
    m_lookAhead->setValue(f.lookAhead);
    m_from->setValue(f.from + 1);
    m_to->setValue(f.to < 0 ? s.frameCount : f.to + 1);
    m_blendIn->setValue(f.blendIn);
    m_blendOut->setValue(f.blendOut);
    m_boxW->setValue(f.box.width());
    m_boxH->setValue(f.box.height());
    for (QWidget *w : { static_cast<QWidget *>(m_on), static_cast<QWidget *>(m_closeness),
             static_cast<QWidget *>(m_deadZone), static_cast<QWidget *>(m_lookAhead),
             static_cast<QWidget *>(m_horizontal), static_cast<QWidget *>(m_vertical),
             static_cast<QWidget *>(m_inside), static_cast<QWidget *>(m_from),
             static_cast<QWidget *>(m_to), static_cast<QWidget *>(m_blendIn),
             static_cast<QWidget *>(m_blendOut), static_cast<QWidget *>(m_stop) })
        w->setEnabled(any);
    m_track->setEnabled(f.target == CameraFollow::Target::Points && !f.points.isEmpty());
    m_boxW->setEnabled(f.target == CameraFollow::Target::Points);
    m_boxH->setEnabled(f.target == CameraFollow::Target::Points);
    m_bake->setEnabled(f.active());
}

} // namespace wp
