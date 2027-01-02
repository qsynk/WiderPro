#pragma once

#include "core/Types.h"

#include <QColor>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>

namespace wp {

// A drawing guide (ruler, grid, perspective or symmetry). Geometry is in scene
// (stage) coordinates. Snapping and drawing of guides live in guides/GuideMath.
struct Guide {
    enum class Type {
        Ruler, // origin + angle
        SquareGrid, // origin + angle + spacing
        Isometric, // origin + angle (default 30°) + spacing
        Perspective1, // horizonY, vp1
        Perspective2, // horizonY, vp1, vp2
        Perspective3Bird, // vp1, vp2 on horizon, vp3 below
        Perspective3Worm, // vp1, vp2 on horizon, vp3 above
        SymmetryVertical, // origin + angle: mirror across a vertical axis
        SymmetryHorizontal, // origin + angle: mirror across a horizontal axis
        SymmetryQuad, // origin + angle: both axes (4-way)
        Ellipse, Circle, Rectangle, Curve, RulerPen,
        RadialLine, RadialCurve, ConcentricCircle, ParallelCurve, MultipleCurve,
        SymmetryRotation, // Equal rotations about the guide origin
    };

    Uid uid = 0;
    Type type = Type::Ruler;
    QString name;
    bool enabled = true;
    bool locked = false;
    QPointF origin; // Ruler/grid/symmetry centre
    double angle = 0.0; // Degrees
    double spacing = 50; // Grid spacing, scene units
    double horizonY = 0; // Perspective horizon line (scene y)
    QPointF vp1 { -800, 0 };
    QPointF vp2 { 800, 0 };
    QPointF vp3 { 0, 2000 };
    QColor color { 0, 170, 255 };

    // Figure radii and curve points are local to the guide's origin and angle.
    QPointF radii { 200, 120 };
    QVector<QPointF> points;
    QRectF area; // Stage rectangle. An empty area leaves the guide unrestricted.
    int sectors = 6; // Includes the original stroke.
    Uid layer = 0; // Only for this layer and what is in it; 0 = every layer.
    double angleStep = 0; // Ruler: strokes also go at multiples of this from its angle.
    // Ruler: marks along it, `spacing` apart; golden cuts each part 38 : 62.
    enum class Marks { None, Equal, Golden };
    Marks marks = Marks::None;
    static constexpr int maxSectors = 360;
    bool appliesAt(const QPointF &point) const { return area.isEmpty() || area.contains(point); }
    bool isFigure() const { return type >= Type::Ellipse && type <= Type::Rectangle; }
    bool isCurve() const
    {
        return type == Type::Curve || type == Type::RulerPen || type == Type::RadialCurve
            || type == Type::ParallelCurve || type == Type::MultipleCurve;
    }

    bool isSymmetry() const
    {
        return type == Type::SymmetryVertical || type == Type::SymmetryHorizontal
            || type == Type::SymmetryQuad || type == Type::SymmetryRotation;
    }
    static QString typeName(Type t);
    static Guide create(Type t);
};

} // namespace wp
