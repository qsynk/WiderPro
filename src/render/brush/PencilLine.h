#pragma once

#include "core/Drawing.h"

#include <QColor>
#include <QPainter>

namespace wp {

// One piece of a pencil line on a bitmap, from `a` to `b` in drawing units with
// a width at each end, so that a line that gets thinner has no steps. Both ends
// are round. The canvas grows as needed.
void paintPencilPiece(BitmapCanvas &canvas, const QPointF &a, double widthA, const QPointF &b,
    double widthB, const QColor &color,
    QPainter::CompositionMode mode = QPainter::CompositionMode_SourceOver);

} // namespace wp
