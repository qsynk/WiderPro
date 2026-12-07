#include "tools/select/BoxGizmo.h"

#include "app/Theme.h"

#include <QPainter>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace wp {

namespace {
    constexpr double kHandleRadius = 8.0; // View pixels
    constexpr double kRotateZone = 26.0;

    QPointF unit(const QPointF &v)
    {
        const double l = std::hypot(v.x(), v.y());
        return l > 1e-9 ? v / l : QPointF(1, 0);
    }

    // Box -> stage matrix whose origin is `origin` and axes are `ex`, `ey`.
    QTransform frame(const QPointF &origin, const QPointF &ex, const QPointF &ey)
    {
        return QTransform(ex.x(), ex.y(), ey.x(), ey.y(), origin.x(), origin.y());
    }
}

QTransform rotationAbout(const QPointF &c, double degrees)
{
    QTransform t;
    t.translate(c.x(), c.y());
    t.rotate(degrees);
    t.translate(-c.x(), -c.y());
    return t;
}

QTransform scaleAbout(const QPointF &c, double sx, double sy)
{
    QTransform t;
    t.translate(c.x(), c.y());
    t.scale(sx, sy);
    t.translate(-c.x(), -c.y());
    return t;
}

void BoxGizmo::setQuad(const QPolygonF &quad, bool resetPivot)
{
    m_quad = quad;
    if (resetPivot && isValid())
        m_pivot = center();
}

void BoxGizmo::setRect(const QRectF &rect, const QTransform &toStage, bool resetPivot)
{
    QPolygonF q;
    q << toStage.map(rect.topLeft()) << toStage.map(rect.topRight())
      << toStage.map(rect.bottomRight()) << toStage.map(rect.bottomLeft());
    setQuad(q, resetPivot);
}

QPointF BoxGizmo::center() const
{
    if (!isValid())
        return {};
    return (m_quad[0] + m_quad[2]) / 2.0;
}

QPointF BoxGizmo::handlePoint(Handle h) const
{
    switch (h) {
    case TopLeft:
        return m_quad[0];
    case Top:
        return (m_quad[0] + m_quad[1]) / 2.0;
    case TopRight:
        return m_quad[1];
    case Right:
        return (m_quad[1] + m_quad[2]) / 2.0;
    case BottomRight:
        return m_quad[2];
    case Bottom:
        return (m_quad[2] + m_quad[3]) / 2.0;
    case BottomLeft:
        return m_quad[3];
    case Left:
        return (m_quad[3] + m_quad[0]) / 2.0;
    default:
        return center();
    }
}

QPointF BoxGizmo::oppositePoint(Handle h) const
{
    switch (h) {
    case TopLeft:
        return handlePoint(BottomRight);
    case Top:
        return handlePoint(Bottom);
    case TopRight:
        return handlePoint(BottomLeft);
    case Right:
        return handlePoint(Left);
    case BottomRight:
        return handlePoint(TopLeft);
    case Bottom:
        return handlePoint(Top);
    case BottomLeft:
        return handlePoint(TopRight);
    case Left:
        return handlePoint(Right);
    default:
        return center();
    }
}

BoxGizmo::Handle BoxGizmo::hit(
    const QPointF &viewPos, const QTransform &s2v, bool withPivot, bool allowRotate) const
{
    if (!isValid())
        return None;
    auto dist = [&](const QPointF &stage) {
        const QPointF v = s2v.map(stage);
        return std::hypot(v.x() - viewPos.x(), v.y() - viewPos.y());
    };
    if (withPivot && dist(m_pivot) <= kHandleRadius)
        return PivotHandle;
    static const Handle corners[] = { TopLeft, TopRight, BottomRight, BottomLeft };
    static const Handle edges[] = { Top, Right, Bottom, Left };
    for (Handle h : corners)
        if (dist(handlePoint(h)) <= kHandleRadius)
            return h;
    const QPolygonF view = s2v.map(m_quad);
    const double edgeLenA = std::hypot(view[1].x() - view[0].x(), view[1].y() - view[0].y());
    const double edgeLenB = std::hypot(view[3].x() - view[0].x(), view[3].y() - view[0].y());
    for (Handle h : edges) {
        const bool horizontal = (h == Top || h == Bottom);
        const double len = horizontal ? edgeLenA : edgeLenB;
        if (len < 2 * kHandleRadius + 6)
            continue; // Too small: edge handles would cover the corners
        if (dist(handlePoint(h)) <= kHandleRadius)
            return h;
    }
    if (view.containsPoint(viewPos, Qt::WindingFill))
        return Move;
    if (allowRotate) {
        for (int i = 0; i < 4; ++i) {
            if (dist(m_quad[i]) <= kRotateZone)
                return Handle(RotateTopLeft + i);
        }
    }
    return None;
}

QTransform BoxGizmo::dragTransform(
    Handle h, const QPointF &press, const QPointF &cur, Qt::KeyboardModifiers mods) const
{
    if (!isValid() || h == None)
        return {};
    const bool shift = mods.testFlag(Qt::ShiftModifier);
    const bool alt = mods.testFlag(Qt::AltModifier);
    const bool ctrl = mods.testFlag(Qt::ControlModifier);

    if (h == Move) {
        QPointF d = cur - press;
        if (shift) { // Constrain to the dominant axis
            if (std::abs(d.x()) > std::abs(d.y()))
                d.setY(0);
            else
                d.setX(0);
        }
        return QTransform::fromTranslate(d.x(), d.y());
    }
    if (h == PivotHandle)
        return {};
    if (isRotate(h)) {
        const QPointF c = m_pivot;
        const double a0 = std::atan2(press.y() - c.y(), press.x() - c.x());
        const double a1 = std::atan2(cur.y() - c.y(), cur.x() - c.x());
        double deg = (a1 - a0) * 180.0 / std::numbers::pi;
        if (shift)
            deg = std::round(deg / 15.0) * 15.0;
        return rotationAbout(c, deg);
    }

    const QPointF ex = unit(m_quad[1] - m_quad[0]);
    const QPointF ey = unit(m_quad[3] - m_quad[0]);
    const QPointF anchor = alt ? m_pivot : oppositePoint(h);
    const QTransform b = frame(anchor, ex, ey);
    bool invertible = false;
    const QTransform bi = b.inverted(&invertible);
    if (!invertible)
        return {};
    const QPointF p0 = bi.map(press); // Box coordinates relative to the anchor
    const QPointF p1 = bi.map(cur);

    const bool horizontalEdge = (h == Top || h == Bottom);
    if (isEdge(h) && ctrl) {
        // Skew parallel to the edge.
        QTransform sh;
        if (horizontalEdge) {
            if (std::abs(p0.y()) < 1e-6)
                return {};
            sh = QTransform(1, 0, (p1.x() - p0.x()) / p0.y(), 1, 0, 0);
        } else {
            if (std::abs(p0.x()) < 1e-6)
                return {};
            sh = QTransform(1, (p1.y() - p0.y()) / p0.x(), 0, 1, 0, 0);
        }
        return bi * sh * b;
    }

    double sx = 1, sy = 1;
    auto ratio = [](double num, double den) {
        if (std::abs(den) < 1e-6)
            return 1.0;
        return num / den;
    };
    if (isCorner(h)) {
        sx = ratio(p1.x(), p0.x());
        sy = ratio(p1.y(), p0.y());
        if (shift) {
            const double s = std::abs(sx - 1) > std::abs(sy - 1) ? sx : sy;
            sx = sy = s;
        }
    } else if (horizontalEdge) {
        sy = ratio(p1.y(), p0.y());
        if (shift)
            sx = sy;
    } else {
        sx = ratio(p1.x(), p0.x());
        if (shift)
            sy = sx;
    }
    // A scale of exactly zero would make the art vanish irrecoverably.
    auto fix = [](double s) {
        if (std::abs(s) < 0.01)
            return s < 0 ? -0.01 : 0.01;
        return s;
    };
    sx = fix(sx);
    sy = fix(sy);
    QTransform sc;
    sc.scale(sx, sy);
    return bi * sc * b;
}

QCursor BoxGizmo::cursorFor(Handle h)
{
    switch (h) {
    case Move:
        return Qt::SizeAllCursor;
    case TopLeft:
    case BottomRight:
        return Qt::SizeFDiagCursor;
    case TopRight:
    case BottomLeft:
        return Qt::SizeBDiagCursor;
    case Top:
    case Bottom:
        return Qt::SizeVerCursor;
    case Left:
    case Right:
        return Qt::SizeHorCursor;
    case RotateTopLeft:
    case RotateTopRight:
    case RotateBottomRight:
    case RotateBottomLeft:
        return Qt::PointingHandCursor;
    case PivotHandle:
        return Qt::CrossCursor;
    default:
        return Qt::ArrowCursor;
    }
}

void BoxGizmo::paint(
    QPainter &p, const QTransform &s2v, const QTransform &extra, bool showPivot) const
{
    if (!isValid())
        return;
    const ThemeColors &c = Theme::colors();
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const QPolygonF view = s2v.map(extra.map(m_quad));
    QPen dash(c.accent, 1.0, Qt::DashLine);
    dash.setCosmetic(true);
    p.setPen(dash);
    p.setBrush(Qt::NoBrush);
    p.drawPolygon(view);

    static const Handle all[] = { TopLeft, Top, TopRight, Right, BottomRight, Bottom, BottomLeft,
        Left };
    const double edgeLenA = std::hypot(view[1].x() - view[0].x(), view[1].y() - view[0].y());
    const double edgeLenB = std::hypot(view[3].x() - view[0].x(), view[3].y() - view[0].y());
    p.setPen(QPen(c.accent, 1.2));
    p.setBrush(c.panel);
    for (Handle h : all) {
        const bool edge = isEdge(h);
        if (edge) {
            const double len = (h == Top || h == Bottom) ? edgeLenA : edgeLenB;
            if (len < 2 * kHandleRadius + 6)
                continue;
        }
        const QPointF v = s2v.map(extra.map(handlePoint(h)));
        const double r = edge ? 3.0 : 3.6;
        p.drawRect(QRectF(v.x() - r, v.y() - r, 2 * r, 2 * r));
    }
    if (showPivot) {
        const QPointF v = s2v.map(extra.map(m_pivot));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(c.accent, 1.2));
        p.drawEllipse(v, 5.0, 5.0);
        p.drawLine(QPointF(v.x() - 8, v.y()), QPointF(v.x() + 8, v.y()));
        p.drawLine(QPointF(v.x(), v.y() - 8), QPointF(v.x(), v.y() + 8));
    }
    p.restore();
}

} // namespace wp
