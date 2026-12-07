#include "core/Guide.h"

#include <QCoreApplication>

namespace wp {

QString Guide::typeName(Type t)
{
    switch (t) {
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
        g.color = QColor(255, 90, 160);
        break;
    default:
        break;
    }
    return g;
}

} // namespace wp
