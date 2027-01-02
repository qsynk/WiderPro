#include "tools/guide/GuideTool.h"

#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "guides/GuideMath.h"
#include "tools/ToolRegistry.h"

#include <QPainter>
#include <QtMath>

#include <cmath>

namespace wp {

WP_REGISTER_TOOL(GuideTool)

namespace {
    constexpr double kHitRadiusView = 8.0;

    bool hasOriginAndAngle(const Guide &g)
    {
        return g.type == Guide::Type::Ruler || g.type == Guide::Type::SquareGrid
            || g.type == Guide::Type::Isometric || g.isSymmetry() || g.isFigure() || g.isCurve();
    }

    double distanceToLine(const QPointF &p, const QPointF &origin, double angleDeg)
    {
        const double r = qDegreesToRadians(angleDeg);
        const QPointF d(std::cos(r), std::sin(r));
        const QPointF v = p - origin;
        return std::abs(v.x() * d.y() - v.y() * d.x());
    }
}

double GuideTool::hitRadiusStage() const
{
    const double scale = canvas() ? canvas()->viewScale() : 1.0;
    return kHitRadiusView / std::max(scale, 1e-6);
}

GuideTool::Hit GuideTool::hitTest(const QPointF &pos, bool rotating) const
{
    Hit best;
    if (!document())
        return best;
    const double radius = hitRadiusStage();
    double bestDist = radius;
    const QVector<Guide> gs
        = guides::forLayer(document()->scene().guides, document()->currentLayer());
    // Later guides are drawn on top: test them first.
    for (int gi = gs.size() - 1; gi >= 0; --gi) {
        const Guide &g = gs[gi];
        if (!g.enabled || g.locked)
            continue;
        const QVector<QPointF> hs = guides::handles(g);
        for (int i = 0; i < hs.size(); ++i) {
            const double d = std::hypot(hs[i].x() - pos.x(), hs[i].y() - pos.y());
            if (d < bestDist || (d == bestDist && !best.uid)) {
                bestDist = d;
                best = { g.uid, i };
            }
        }
        // Shift: a ruler can be grabbed anywhere along its line to rotate it.
        if (rotating && g.type == Guide::Type::Ruler && best.uid == 0
            && distanceToLine(pos, g.origin, g.angle) <= radius)
            best = { g.uid, -1 };
    }
    return best;
}

void GuideTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton || !document())
        return;
    const bool shift = e.modifiers.testFlag(Qt::ShiftModifier);
    const Hit hit = hitTest(e.stagePos, shift);
    if (hit.uid == 0)
        return;
    const Guide *g = nullptr;
    for (const Guide &x : document()->scene().guides)
        if (x.uid == hit.uid)
            g = &x;
    if (!g)
        return;
    m_uid = hit.uid;
    m_handle = hit.handle;
    m_rotate = (shift && hasOriginAndAngle(*g)) || hit.handle < 0;
    if (m_handle >= 0) {
        const QVector<QPointF> hs = guides::handles(*g);
        m_grabOffset = hs.value(m_handle) - e.stagePos;
    } else {
        m_grabOffset = QPointF();
    }
    m_mergeKey = QStringLiteral("guide-drag-%1-%2").arg(m_uid).arg(++m_dragCounter);
    requestRepaint();
}

void GuideTool::apply(const QPointF &stagePos)
{
    const Uid uid = m_uid;
    const int handle = m_handle;
    const bool rotate = m_rotate;
    const QPointF offset = m_grabOffset;
    document()->modifyGuides(
        rotate ? tr("Rotate Guide") : tr("Move Guide"),
        [&](QVector<Guide> &gs) {
            for (Guide &g : gs) {
                if (g.uid != uid)
                    continue;
                if (rotate) {
                    const QPointF v = stagePos - g.origin;
                    if (std::hypot(v.x(), v.y()) > 1e-6)
                        g.angle = qRadiansToDegrees(std::atan2(v.y(), v.x()));
                } else {
                    guides::setHandle(g, handle, stagePos + offset);
                }
            }
        },
        m_mergeKey);
}

void GuideTool::move(const ToolEvent &e)
{
    if (!m_uid || !document())
        return;
    apply(e.stagePos);
}

void GuideTool::release(const ToolEvent &e)
{
    if (!m_uid)
        return;
    m_uid = 0;
    m_handle = -1;
    m_rotate = false;
    m_hover = {};
    requestRepaint();
}

void GuideTool::hover(const ToolEvent &e)
{
    const Hit h = hitTest(e.stagePos, e.modifiers.testFlag(Qt::ShiftModifier));
    if (h.uid != m_hover.uid || h.handle != m_hover.handle) {
        m_hover = h;
        requestRepaint();
    }
}

void GuideTool::cancel()
{
    m_uid = 0;
    m_hover = {};
}

void GuideTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!document())
        return;
    const Uid target = m_uid ? m_uid : m_hover.uid;
    if (!target)
        return;
    const int handle = m_uid ? m_handle : m_hover.handle;
    for (const Guide &g : document()->scene().guides) {
        if (g.uid != target || handle < 0)
            continue;
        const QVector<QPointF> hs = guides::handles(g);
        if (handle >= hs.size())
            continue;
        const QPointF c = view.stageToView().map(hs[handle]);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(g.color, 2));
        p.drawEllipse(c, 8.0, 8.0);
    }
}

} // namespace wp
