#pragma once

#include "core/Types.h"

#include <QColor>
#include <QPointF>
#include <QString>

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

    bool isSymmetry() const
    {
        return type == Type::SymmetryVertical || type == Type::SymmetryHorizontal
            || type == Type::SymmetryQuad;
    }
    static QString typeName(Type t);
    static Guide create(Type t);
};

} // namespace wp
