#pragma once

#include <QCursor>
#include <QPointF>
#include <QPolygonF>
#include <QRectF>
#include <QTransform>

class QPainter;

namespace wp {

// An interactive transform box: a quad (top-left, top-right, bottom-right,
// bottom-left, in stage coordinates) with 8 scale handles, rotation zones
// outside the corners and a movable pivot. It only does geometry and painting;
// the owning tool applies the resulting transform.
class BoxGizmo {
public:
    enum Handle {
        None = -1,
        Move = 0,
        TopLeft,
        Top,
        TopRight,
        Right,
        BottomRight,
        Bottom,
        BottomLeft,
        Left,
        RotateTopLeft,
        RotateTopRight,
        RotateBottomRight,
        RotateBottomLeft,
        PivotHandle,
    };

    BoxGizmo() = default;

    // Corners in the order TL, TR, BR, BL. The pivot defaults to the centre.
    void setQuad(const QPolygonF &quad, bool resetPivot = true);
    // Convenience for an axis-aligned rectangle mapped through `toStage`.
    void setRect(const QRectF &rect, const QTransform &toStage, bool resetPivot = true);
    void clear() { m_quad.clear(); }
    const QPolygonF &quad() const { return m_quad; }
    bool isValid() const { return m_quad.size() == 4; }
    QPointF center() const;
    QPointF pivot() const { return m_pivot; }
    void setPivot(const QPointF &stage) { m_pivot = stage; }

    // `stageToView` maps stage points to widget pixels. Hit testing happens in
    // view pixels so the handles keep a constant size at any zoom.
    Handle hit(const QPointF &viewPos, const QTransform &stageToView, bool withPivot = true,
        bool allowRotate = true) const;

    // Stage-space transform produced by dragging `handle` from `press` to `cur`.
    //   Shift: uniform scale / 15 degree rotation steps; Alt: scale around the pivot;
    //   Ctrl on an edge handle: skew.
    QTransform dragTransform(Handle handle, const QPointF &press, const QPointF &cur,
        Qt::KeyboardModifiers mods) const;

    // Draws the box (optionally already moved by `extra`). Painter in view coordinates.
    void paint(QPainter &p, const QTransform &stageToView, const QTransform &extra = {},
        bool showPivot = true) const;

    static QCursor cursorFor(Handle h);
    static bool isRotate(Handle h) { return h >= RotateTopLeft && h <= RotateBottomLeft; }
    static bool isCorner(Handle h)
    {
        return h == TopLeft || h == TopRight || h == BottomRight || h == BottomLeft;
    }
    static bool isEdge(Handle h) { return h == Top || h == Right || h == Bottom || h == Left; }

private:
    QPointF handlePoint(Handle h) const; // Stage position of a scale handle
    QPointF oppositePoint(Handle h) const;

    QPolygonF m_quad;
    QPointF m_pivot;
};

// Rotation about `center` by `degrees` (clockwise on screen, y down).
QTransform rotationAbout(const QPointF &center, double degrees);
QTransform scaleAbout(const QPointF &center, double sx, double sy);

} // namespace wp
