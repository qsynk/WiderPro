#include "tools/rig/RigTool.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "tools/ToolManager.h"
#include "tools/ToolRegistry.h"
#include "widgets/OptionsForm.h"

#include <QLineF>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace wp {
WP_REGISTER_TOOL(RigTool)
const Scene *RigTool::restPreview()
{
    if ((mode != Rest && mode != Weights) || !document())
        return nullptr;
    auto *l = document()->currentLayer();
    if (!l || !l->rig || !l->rig->enabled)
        return nullptr;
    const auto &r = *l->rig;
    if (r.pins.isEmpty() && std::none_of(r.joints.begin(), r.joints.end(), [](const Joint &j) {
            return j.swing || j.look >= 0 || j.keys.isAnimated();
        }))
        return nullptr;
    const int frame = document()->currentFrame();
    if (!m_rest || m_revision != document()->revision() || m_restLayer != l->uid
        || m_restFrame != frame) {
        m_rest = document()->scene().snapshotForFrame(frame);
        if (auto *copy = m_rest->findLayer(l->uid))
            copy->rig.reset();
        m_restLayer = l->uid;
        m_restFrame = frame;
        m_revision = document()->revision();
    }
    return m_rest.get();
}
void RigTool::activate()
{
    cancel();
    if (auto *l = document()->currentLayer()) {
        m_layer = l->uid;
        selected = l->rig ? int(l->rig->joints.size()) - 1 : -1;
        mode = l->rig ? Pull : Rest;
    }
    if (auto *brush = toolManager() ? toolManager()->tool("brush") : nullptr)
        m_size = std::max(1., brush->brushSize());
    emit optionsChanged();
    requestRepaint();
}
void RigTool::setBrushSize(double size)
{
    m_size = std::clamp(size, 1., 500.);
    emit optionsChanged();
    requestRepaint();
}
void RigTool::select(int i)
{
    selected = i;
    m_start.reset();
    emit optionsChanged();
    requestRepaint();
}
void RigTool::setMode(Mode next)
{
    cancel();
    mode = next;
    emit optionsChanged();
    requestRepaint();
}
void RigTool::cancel()
{
    m_rest.reset();
    m_start.reset();
    m_drag = -1;
    m_before = { };
    m_key.clear();
    requestRepaint();
}
void RigTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton || !document() || !canvas())
        return;
    auto *l = document()->currentLayer();
    if (!l || l->isEffectivelyLocked() || (!l->isDrawingLayer() && !l->isContainer())) {
        showMessage(tr("Choose an unlocked drawing layer or folder."));
        return;
    }
    if (m_layer != l->uid) {
        cancel();
        m_layer = l->uid;
        selected = -1;
    }
    m_frame = document()->currentFrame();
    const auto world = l->worldTransform(m_frame);
    bool ok = false;
    const auto inverse = world.inverted(&ok);
    if (!ok)
        return;
    m_press = inverse.map(e.stagePos);
    Rig r = l->rig ? *l->rig : Rig { };
    if (!l->rig && mode != Rest)
        setMode(Rest);
    const auto state = r.at(m_frame);
    m_drag = -1;
    m_root = false;
    if (mode == Weights) {
        if (selected < 0 || selected >= r.joints.size())
            return;
        m_drag = selected;
    } else if ((e.modifiers & Qt::ShiftModifier) && mode == Rest) {
        selected = -1;
        m_start = m_press;
        requestRepaint();
        return;
    } else {
        auto hit = [&](QPointF a) {
            return QLineF(canvas()->mapToView(world.map(a)), e.viewPos).length() < kit::px(14);
        };
        for (int i = int(state.poses.size()) - 1; i >= 0; --i) {
            const auto &j = r.joints[i];
            if (hit(mode == Rest ? j.b : rig::point(state.poses[i].b))) {
                m_drag = i;
                break;
            }
            if (mode == Rest && j.parent < 0 && hit(j.a)) {
                m_drag = i;
                m_root = true;
                break;
            }
        }
        if (m_drag < 0) {
            if (mode != Rest)
                return;
            if (!m_start && (selected < 0 || selected >= r.joints.size())) {
                m_start = m_press;
                requestRepaint();
                return;
            }
            const auto start = m_start ? *m_start : r.joints[selected].b;
            if (QLineF(start, m_press).length() < 1. || r.joints.size() >= 512)
                return;
            Joint j;
            j.name = tr("Joint %1").arg(r.joints.size() + 1);
            j.a = start;
            j.b = m_press;
            j.parent = m_start ? -1 : selected;
            r.joints << j;
            for (auto &v : r.poses)
                v << 0.;
            document()->setRig(l->uid, r, tr("Add Joint"));
            select(int(r.joints.size()) - 1);
            return;
        }
        select(m_drag);
    }
    m_before = r;
    m_key = QString::number(newUid());
    if (mode == Weights)
        move(e);
}
void RigTool::move(const ToolEvent &e)
{
    if (m_drag < 0 || m_key.isEmpty())
        return;
    auto *l = document()->currentLayer();
    if (!l || l->uid != m_layer || document()->currentFrame() != m_frame || !l->rig
        || m_drag >= l->rig->joints.size()) {
        cancel();
        return;
    }
    const auto at = l->worldTransform(m_frame).inverted().map(e.stagePos);
    if (mode != Weights && QLineF(m_press, at).length() < .01)
        return;
    Rig r = mode == Weights ? *l->rig : m_before;
    auto &j = r.joints[m_drag];
    if (mode == Rest) {
        if (m_root)
            j.a = at;
        else {
            for (auto &child : r.joints)
                if (child.parent == m_drag)
                    child.a = at;
            j.b = at;
        }
    } else if (mode == Weights) {
        if (r.paint.size() >= 100000)
            return;
        const auto from = r.paint.size() > m_before.paint.size() ? r.paint.last().at : at;
        int steps = std::clamp(
            int(std::ceil(QLineF(from, at).length() / std::max(1., m_size * .25))), 1, 256);
        for (int k = 1; k <= steps; ++k)
            r.paint.append(PaintWeight { from + (at - from) * (double(k) / steps), m_size * .5,
                e.isEraserTip || (e.modifiers & Qt::AltModifier) ? -1 : selected });
    } else {
        if (!r.pull(m_frame,
                { rig::point(at), m_drag, mode == Pull ? links : 1, bend, int(stretch), m_frame,
                    m_frame }))
            return;
    }
    if (r.valid())
        document()->setRig(l->uid, r,
            mode == Weights    ? tr("Paint Weights")
                : mode == Rest ? tr("Move Joint")
                               : tr("Pose Character"),
            m_key);
    requestRepaint();
}
void RigTool::release(const ToolEvent &e)
{
    if (m_drag < 0)
        return;
    if (mode != Weights)
        move(e);
    m_drag = -1;
    m_key.clear();
    m_before = { };
    emit optionsChanged();
    requestRepaint();
}
void RigTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    auto *l = document()->currentLayer();
    if (!l)
        return;
    const int f = document()->currentFrame();
    auto map = l->worldTransform(f) * view.stageToView();
    auto col = Theme::colors();
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    auto dot = [&](QPointF v, bool active) {
        p.setPen(QPen(col.base, kit::px(2)));
        p.setBrush(active ? col.accent : col.text);
        int radius = kit::px(active ? 7 : 5);
        p.drawEllipse(map.map(v), radius, radius);
    };
    if (m_layer == l->uid && m_start)
        dot(*m_start, true);
    if (l->rig) {
        const auto &r = *l->rig;
        const auto state = r.at(f);
        if (mode == Weights) {
            p.setPen(Qt::NoPen);
            auto tint = col.accent;
            tint.setAlpha(90);
            p.setBrush(tint);
            for (auto s : r.paint)
                if (s.joint == selected)
                    p.drawEllipse(
                        map.map(s.at), s.radius * view.viewScale(), s.radius * view.viewScale());
        }
        for (int i = 0; i < state.poses.size(); ++i) {
            const auto &j = r.joints[i];
            const bool rest = mode == Rest || mode == Weights || !r.enabled;
            const QPointF a = rest ? j.a : rig::point(state.poses[i].a),
                          b = rest ? j.b : rig::point(state.poses[i].b);
            p.setPen(QPen(col.base, kit::px(5)));
            p.drawLine(map.map(a), map.map(b));
            p.setPen(QPen(i == selected ? col.accent : col.text, kit::px(2)));
            p.drawLine(map.map(a), map.map(b));
            if (j.parent < 0)
                dot(a, false);
            dot(b, i == selected);
        }
        for (auto pin : r.pins)
            if (pin.first <= f && pin.last >= f) {
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(col.warning, kit::px(2)));
                p.drawEllipse(map.map(rig::point(pin.goal)), kit::px(11), kit::px(11));
            }
    }
    p.restore();
}
QWidget *RigTool::createOptionsWidget(QWidget *parent)
{
    return rigPanel(document(), this, parent);
}
QWidget *RigTool::createOptionsBar(QWidget *parent)
{
    auto *form = new OptionsForm(parent);
    form->addButtonRow({ }, { tr("Rest"), tr("Turn"), tr("Pull"), tr("Weights") }, mode,
        [this](int i) { setMode(Mode(i)); });
    return form;
}
}
