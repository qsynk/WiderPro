#include "core/Guide.h"

#include <QCoreApplication>

namespace wp {

QString Guide::typeName(Type t)
{
    switch (t) {
    case Type::Ellipse:
        return QCoreApplication::translate("wp", "Ellipse Ruler");
    case Type::Circle:
        return QCoreApplication::translate("wp", "Circle Ruler");
    case Type::Rectangle:
        return QCoreApplication::translate("wp", "Rectangle Ruler");
    case Type::Curve:
        return QCoreApplication::translate("wp", "Curve Ruler");
    case Type::RulerPen:
        return QCoreApplication::translate("wp", "Ruler Pen");
    case Type::RadialLine:
        return QCoreApplication::translate("wp", "Radial Lines");
    case Type::RadialCurve:
        return QCoreApplication::translate("wp", "Radial Curves");
    case Type::ConcentricCircle:
        return QCoreApplication::translate("wp", "Concentric Circles");
    case Type::ParallelCurve:
        return QCoreApplication::translate("wp", "Parallel Curves");
    case Type::MultipleCurve:
        return QCoreApplication::translate("wp", "Multiple Curves");
    case Type::Ruler:
        return QCoreApplication::translate("wp", "Ruler");
    case Type::SquareGrid:
        return QCoreApplication::translate("wp", "Square Grid");
    case Type::Isometric:
        return QCoreApplication::translate("wp", "Isometric");
    case Type::Perspective1:
        return QCoreApplication::translate("wp", "1-Point Perspective");
    case Type::Perspective2:
        return QCoreApplication::translate("wp", "2-Point Perspective");
    case Type::Perspective3Bird:
        return QCoreApplication::translate("wp", "3-Point Perspective (Bird's-Eye)");
    case Type::Perspective3Worm:
        return QCoreApplication::translate("wp", "3-Point Perspective (Worm's-Eye)");
    case Type::SymmetryVertical:
        return QCoreApplication::translate("wp", "Symmetry (Vertical)");
    case Type::SymmetryHorizontal:
        return QCoreApplication::translate("wp", "Symmetry (Horizontal)");
    case Type::SymmetryRotation:
        return QCoreApplication::translate("wp", "Symmetry (Rotational)");
    case Type::SymmetryQuad:
        return QCoreApplication::translate("wp", "Symmetry (Dual-Axis)");
    }
    return {};
}

Guide Guide::create(Type t)
{
    Guide g;
    g.uid = newUid();
    g.type = t;
    g.name = typeName(t);
    switch (t) {
    case Type::Isometric:
        g.angle = 30;
        break;
    case Type::Perspective1:
        g.vp1 = QPointF(0, 0);
        break;
    case Type::Perspective3Bird:
        g.vp3 = QPointF(0, 2000);
        break;
    case Type::Perspective3Worm:
        g.vp3 = QPointF(0, -2000);
        break;
    case Type::SymmetryVertical:
    case Type::SymmetryHorizontal:
    case Type::SymmetryQuad:
    case Type::SymmetryRotation:
        g.color = QColor(255, 90, 160);
        break;
    default:
        break;
    }
    if (g.isCurve()) {
        g.points = { { -200, 0 }, { -100, -90 }, { 100, 90 }, { 200, 0 } };
        if (t == Type::RadialCurve)
            g.points = { { 0, 0 }, { 80, -40 }, { 150, -20 }, { 220, 40 } };
    }
    if (t == Type::Circle)
        g.radii.setY(g.radii.x());
    return g;
}

} // namespace wp
