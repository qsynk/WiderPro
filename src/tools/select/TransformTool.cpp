#include "tools/select/TransformTool.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "tools/ToolRegistry.h"
#include "tools/drawing/BarSupport.h"
#include "tools/select/SelectionSupport.h"
#include "widgets/OptionsForm.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QSignalBlocker>
#include <QToolButton>
#include <QLineF>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>
#include <vector>

namespace wp {

WP_REGISTER_TOOL(TransformTool)

namespace {
    // Union of the drawings of all descendants, mapped into the space of `target`.
    void unionChildren(
        const Layer *target, const QTransform &targetWorldInv, int frame, QRectF &out, bool &any)
    {
        for (const auto &child : target->children) {
            if (child->isDrawingLayer()) {
                if (const Drawing *d = child->drawingAt(frame); d && !d->isEmpty()) {
                    const QRectF b = d->bounds();
                    if (!b.isNull()) {
                        const QTransform rel = child->worldTransform(frame) * targetWorldInv;
                        const QRectF m = rel.mapRect(b);
                        out = any ? out.united(m) : m;
                        any = true;
                    }
                }
            } else {
                unionChildren(child.get(), targetWorldInv, frame, out, any);
            }
        }
    }
}

Layer *TransformTool::targetLayer() const
{
    if (m_settings.camera || !document())
        return nullptr;
    Layer *l = document()->currentLayer();
    if (!l || l == document()->rootLayer())
        return nullptr;
    if (!m_settings.pegMode)
        return l;
    for (Layer *p = l; p && p != document()->rootLayer(); p = p->parent)
        if (p->type == LayerType::Peg)
            return p;
    return nullptr;
}

LayerTransform &TransformTool::targetTransform() const
{
    if (m_settings.camera)
        return document()->scene().camera;
    return targetLayer()->transform;
}

QTransform TransformTool::worldTransform(double frame) const
{
    if (m_settings.camera)
        return document()->scene().camera.matrixAt(frame);
    Layer *l = targetLayer();
    return l ? l->worldTransform(frame) : QTransform();
}

QTransform TransformTool::parentWorld(double frame) const
{
    if (m_settings.camera)
        return QTransform();
    Layer *l = targetLayer();
    return (l && l->parent) ? l->parent->worldTransform(frame) : QTransform();
}

QRectF TransformTool::localBounds() const
{
    const int frame = document()->currentFrame();
    QRectF r;
    if (m_settings.camera) {
        r = document()->scene().cameraRect();
    } else if (Layer *l = targetLayer()) {
        if (l->isDrawingLayer()) {
            if (const Drawing *d = l->drawingAt(frame); d && !d->isEmpty())
                r = d->bounds();
        } else {
            bool any = false;
            bool ok = false;
            const QTransform inv = l->worldTransform(frame).inverted(&ok);
            if (ok)
                unionChildren(l, inv, frame, r, any);
            if (!any)
                r = QRectF();
        }
    }
    if (r.isNull() || r.width() < 1e-3 || r.height() < 1e-3)
        r = QRectF(-50, -50, 100, 100);
    return r;
}

BoxGizmo TransformTool::currentGizmo() const
{
    BoxGizmo g;
    if (!document() || (!m_settings.camera && !targetLayer()))
        return g;
    const int frame = document()->currentFrame();
    const QTransform w = worldTransform(frame);
    g.setRect(localBounds(), w);
    const LayerTransform &t = targetTransform();
    g.setPivot(w.map(QPointF(t.channel(Channel::PivotX).valueAt(frame),
        t.channel(Channel::PivotY).valueAt(frame))));
    return g;
}

TransformTool::Channels TransformTool::decompose(
    const QTransform &m, const QPointF &p, double refRotation)
{
    Channels c;
    const double sx = std::max(1e-9, std::hypot(m.m11(), m.m12()));
    double rot = std::atan2(m.m12(), m.m11()) * 180.0 / std::numbers::pi;
    rot += 360.0 * std::round((refRotation - rot) / 360.0);
    const double rad = rot * std::numbers::pi / 180.0;
    const double cs = std::cos(rad);
    const double sn = std::sin(rad);
    double sy = -sn * m.m21() + cs * m.m22();
    double h = 0;
    if (std::abs(sy) > 1e-9)
        h = (cs * m.m21() + sn * m.m22()) / sy;
    else
        sy = 1e-9;
    c.rotation = rot;
    c.scaleX = sx;
    c.scaleY = sy;
    c.skew = std::atan(h) * 180.0 / std::numbers::pi;
    const double lpx = p.x() * m.m11() + p.y() * m.m21();
    const double lpy = p.x() * m.m12() + p.y() * m.m22();
    c.posX = m.dx() - p.x() + lpx;
    c.posY = m.dy() - p.y() + lpy;
    return c;
}

// ---------------------------------------------------------------------------

void TransformTool::activate()
{
    if (!document() || m_connected)
        return;
    m_connected = true;
    Document *d = document();
    auto repaint = [this]() { requestRepaint(); };
    connect(d, &Document::layerChanged, this, repaint);
    connect(d, &Document::cameraChanged, this, repaint);
    connect(d, &Document::currentFrameChanged, this, repaint);
    connect(d, &Document::currentLayerChanged, this, repaint);
    connect(d, &Document::viewOptionsChanged, this, repaint);
    connect(d, &Document::drawingChanged, this, repaint);
    connect(d, &Document::documentReset, this, [this]() {
        m_mode = Mode::Idle;
        requestRepaint();
    });
    requestRepaint();
}

void TransformTool::deactivate()
{
    m_mode = Mode::Idle;
    if (m_connected && document())
        document()->disconnect(this);
    m_connected = false;
}

void TransformTool::cancel()
{
    // Edits are applied live and merged into one undo step; Esc just ends the drag.
    m_mode = Mode::Idle;
    requestRepaint();
}

void TransformTool::hover(const ToolEvent &e)
{
    if (!canvas() || !document())
        return;
    const BoxGizmo g = currentGizmo();
    const auto h = g.isValid() ? g.hit(e.viewPos, canvas()->stageToView()) : BoxGizmo::None;
    canvas()->setCursor(h == BoxGizmo::None ? QCursor(Qt::ArrowCursor) : BoxGizmo::cursorFor(h));
}

void TransformTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton || !document())
        return;
    if (!m_settings.camera) {
        Layer *l = targetLayer();
        if (!l) {
            showMessage(m_settings.pegMode ? tr("The current layer has no parent peg.")
                                           : tr("Select a layer first."));
            return;
        }
        if (l->isEffectivelyLocked()) {
            showMessage(tr("The layer is locked."));
            return;
        }
    }
    const BoxGizmo g = currentGizmo();
    if (!g.isValid())
        return;
    const QTransform s2v = canvas() ? canvas()->stageToView() : QTransform();
    const BoxGizmo::Handle h = g.hit(e.viewPos, s2v);
    if (h == BoxGizmo::None)
        return;
    m_dragGizmo = g;
    m_handle = h;
    m_pressStage = e.stagePos;
    m_frame = document()->currentFrame();
    m_startWorld = worldTransform(m_frame);
    m_start = targetTransform();
    m_mergeKey = QStringLiteral("transform-tool-drag-%1").arg(++m_dragCounter);
    m_mode = (h == BoxGizmo::PivotHandle) ? Mode::Pivot : Mode::Drag;
}

void TransformTool::apply(const std::function<void(LayerTransform &)> &fn)
{
    if (m_settings.camera) {
        document()->modifyCamera(tr("Transform Camera"), fn, m_mergeKey);
    } else if (Layer *l = targetLayer()) {
        document()->modifyTransform(l->uid, tr("Transform Layer"), fn, m_mergeKey);
    }
}

void TransformTool::writeChannels(const Channels &c, bool pivotChanged, const QPointF &pivot)
{
    const LayerTransform &cur = targetTransform();
    std::vector<std::pair<Channel, double>> writes;
    auto want = [&](Channel ch, double v) {
        if (std::abs(cur.channel(ch).valueAt(m_frame) - v) > 1e-7)
            writes.emplace_back(ch, v);
    };
    want(Channel::PosX, c.posX);
    want(Channel::PosY, c.posY);
    if (pivotChanged) {
        want(Channel::PivotX, pivot.x());
        want(Channel::PivotY, pivot.y());
    } else {
        want(Channel::Rotation, c.rotation);
        want(Channel::ScaleX, c.scaleX);
        want(Channel::ScaleY, c.scaleY);
        want(Channel::Skew, c.skew);
    }
    if (writes.empty())
        return;
    const bool animate = document()->viewOptions().animateMode;
    const int frame = m_frame;
    apply([writes, animate, frame](LayerTransform &t) {
        for (const auto &w : writes) {
            AnimatedValue &v = t.channel(w.first);
            v.setValue(frame, w.second, animate || v.isAnimated());
        }
    });
}

void TransformTool::move(const ToolEvent &e)
{
    if (m_mode == Mode::Idle || !document())
        return;
    if (m_mode == Mode::Drag) {
        const QTransform d
            = m_dragGizmo.dragTransform(m_handle, m_pressStage, e.stagePos, e.modifiers);
        bool ok = false;
        const QTransform pwInv = parentWorld(m_frame).inverted(&ok);
        if (!ok)
            return;
        const QTransform newLocal = m_startWorld * d * pwInv;
        const QPointF pivot(m_start.channel(Channel::PivotX).valueAt(m_frame),
            m_start.channel(Channel::PivotY).valueAt(m_frame));
        const double ref = targetTransform().channel(Channel::Rotation).valueAt(m_frame);
        writeChannels(decompose(newLocal, pivot, ref), false, pivot);
    } else {
        bool ok = false;
        const QTransform inv = m_startWorld.inverted(&ok);
        if (!ok)
            return;
        const QPointF newPivot = inv.map(e.stagePos);
        const QPointF oldPivot(m_start.channel(Channel::PivotX).valueAt(m_frame),
            m_start.channel(Channel::PivotY).valueAt(m_frame));
        // Keep the art where it is: the pivot only moves the centre of rotation/scale.
        const QTransform m0 = m_start.matrixAt(m_frame);
        const QPointF shift = m0.map(newPivot) - m0.map(oldPivot) - (newPivot - oldPivot);
        Channels c;
        c.posX = m_start.channel(Channel::PosX).valueAt(m_frame) + shift.x();
        c.posY = m_start.channel(Channel::PosY).valueAt(m_frame) + shift.y();
        writeChannels(c, true, newPivot);
    }
    requestRepaint();
}

void TransformTool::release(const ToolEvent &e)
{
    if (m_mode == Mode::Idle)
        return;
    move(e);
    m_mode = Mode::Idle;
    requestRepaint();
}

// ---------------------------------------------------------------------------

void TransformTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!document())
        return;
    const BoxGizmo g = currentGizmo();
    if (!g.isValid())
        return;
    const ThemeColors &c = Theme::colors();
    const QTransform s2v = view.stageToView();
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);

    if (m_settings.showMotionPath) {
        const int count = document()->scene().frameCount;
        const LayerTransform &t = targetTransform();
        QPolygonF path;
        for (int f = 0; f < count; ++f) {
            const QTransform w = worldTransform(f);
            path << w.map(QPointF(t.channel(Channel::PivotX).valueAt(f),
                t.channel(Channel::PivotY).valueAt(f)));
        }
        if (path.size() >= 2 && t.isAnimated()) {
            QColor line = c.keyframe;
            line.setAlpha(190);
            QPen pen(line, 1.2);
            pen.setCosmetic(true);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawPolyline(s2v.map(path));
            p.setBrush(c.keyframe);
            p.setPen(Qt::NoPen);
            for (int f : t.keyFrames())
                if (f >= 0 && f < path.size())
                    p.drawEllipse(s2v.map(path[f]), 3.5, 3.5);
        }
        if (path.size() > document()->currentFrame() && document()->currentFrame() >= 0) {
            p.setPen(QPen(c.accent, 1.2));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(s2v.map(path[document()->currentFrame()]), 5.5, 5.5);
        }
    }
    g.paint(p, s2v);
    p.restore();
}

// ---------------------------------------------------------------------------

QWidget *TransformTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    f->addSection(tr("Target"));
    f->addCheck(
        tr("Peg selection mode"), m_settings.pegMode,
        [this](bool v) {
            m_settings.pegMode = v;
            requestRepaint();
        },
        tr("Transform the nearest parent peg of the current layer."));
    f->addCheck(
        tr("Camera"), m_settings.camera,
        [this](bool v) {
            m_settings.camera = v;
            requestRepaint();
        },
        tr("Transform the scene camera instead of a layer."));
    f->addSection(tr("Animation"));
    QCheckBox *animate = f->addCheck(
        tr("Animate mode"), document() ? document()->viewOptions().animateMode : true,
        [this](bool v) {
            if (!document())
                return;
            ViewOptions o = document()->viewOptions();
            o.animateMode = v;
            document()->setViewOptions(o);
        },
        tr("When on, transform changes create keyframes."));
    if (document()) {
        connect(document(), &Document::viewOptionsChanged, animate, [this, animate]() {
            QSignalBlocker b(animate);
            animate->setChecked(document()->viewOptions().animateMode);
        });
    }
    f->addCheck(tr("Show motion path"), m_settings.showMotionPath, [this](bool v) {
        m_settings.showMotionPath = v;
        requestRepaint();
    });
    f->addFullWidthWidget(sel::actionRow(f, { tr("Add keyframe"), tr("Remove keyframe") }, {},
        [this](int i) {
            if (!document())
                return;
            const int frame = document()->currentFrame();
            if (m_settings.camera) {
                document()->modifyCamera(i == 0 ? tr("Insert Keyframe") : tr("Delete Keyframe"),
                    [i, frame](LayerTransform &t) {
                        if (i == 0)
                            t.keyAll(frame);
                        else
                            t.removeKeysAt(frame);
                    });
            } else if (Layer *l = targetLayer()) {
                if (i == 0)
                    document()->insertKeyframe(l->uid, frame);
                else
                    document()->removeKeyframes(l->uid, frame);
            }
        }));
    f->addNote(tr("Drag inside the box to move, outside a corner to rotate, handles to scale "
                  "(Shift keeps proportions, Ctrl+edge skews). Drag the crosshair to move the "
                  "pivot."));
    f->addStretch();
    return f;
}

QWidget *TransformTool::createOptionsBar(QWidget *parent)
{
    QHBoxLayout *h = nullptr;
    QWidget *w = bar::row(parent, &h);
    QToolButton *animate = bar::toggle(w, QStringLiteral("actions/animate"),
        tr("Animate mode: transform changes create keyframes"),
        document() ? document()->viewOptions().animateMode : true, [this](bool v) {
            if (!document())
                return;
            ViewOptions o = document()->viewOptions();
            o.animateMode = v;
            document()->setViewOptions(o);
        });
    animate->setText(tr("Animate"));
    animate->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    animate->setFixedWidth(88);
    h->addWidget(animate);
    if (document()) {
        connect(document(), &Document::viewOptionsChanged, animate, [this, animate]() {
            QSignalBlocker b(animate);
            animate->setChecked(document()->viewOptions().animateMode);
        });
    }
    h->addWidget(makeBarSeparator(w));
    QToolButton *peg = bar::toggle(w, QStringLiteral("actions/peg"),
        tr("Peg mode: transform the nearest parent peg"), m_settings.pegMode, [this](bool v) {
            m_settings.pegMode = v;
            requestRepaint();
        });
    peg->setText(tr("Peg"));
    peg->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    peg->setFixedWidth(64);
    h->addWidget(peg);
    h->addWidget(bar::toggle(w, QStringLiteral("actions/camera"),
        tr("Transform the scene camera instead of a layer"), m_settings.camera, [this](bool v) {
            m_settings.camera = v;
            requestRepaint();
        }));
    h->addWidget(bar::toggle(w, QStringLiteral("actions/curve"), tr("Show motion path"),
        m_settings.showMotionPath, [this](bool v) {
            m_settings.showMotionPath = v;
            requestRepaint();
        }));
    return w;
}

void TransformTool::saveSettings(QSettings &s) const
{
    s.setValue("pegMode", m_settings.pegMode);
    s.setValue("showMotionPath", m_settings.showMotionPath);
}

void TransformTool::loadSettings(QSettings &s)
{
    m_settings.pegMode = s.value("pegMode", m_settings.pegMode).toBool();
    m_settings.showMotionPath = s.value("showMotionPath", m_settings.showMotionPath).toBool();
}

} // namespace wp
