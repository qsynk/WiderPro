#pragma once

#include "geom/MeshWarp.h"

namespace wp::geom {

struct Pin {
    QPointF source;
    QPointF target;
};

// Rigid moving least squares. Each point is fitted to nearby pins with a
// rotation and translation, preserving detail around stationary joints.
QPointF puppetPoint(QPointF point, const QVector<Pin> &pins);
MeshGrid puppetGrid(QRectF bounds, const QVector<Pin> &pins);

enum class LiquifyMode { Push, Pinch, Expand, Twirl };
// One inverse-mapped dab on premultiplied pixels. All positions and radii
// are drawing-local. Negative strength reverses the displacement.
bool liquifyDab(BitmapCanvas &canvas, QPointF centre, QPointF delta, double radius, double strength,
    LiquifyMode mode);

} // namespace wp::geom
