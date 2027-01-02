#pragma once

#include "geom/Snapping.h"
#include "tools/select/SelectionSupport.h"

class QImage;
class QPainter;

namespace wp {

class Document;

// What a move can snap to, in stage coordinates: the camera frame, the other
// things on the current drawing (all of it but `skip`) and the art of the other
// layers that are shown at this frame.
snapping::Targets collectSnapTargets(const Document &doc, const sel::ItemSet &skip);

// The ends of the chosen lines, in stage coordinates (a limited number).
QVector<QPointF> snapPointsOf(const Document &doc, const sel::ItemSet &set);

// The box around the painted pixels of `image` (empty if there are none).
QRect paintedBounds(const QImage &image);

// The lines, points and gaps that were caught. The painter is in view
// coordinates.
void paintSnap(QPainter &p, const snapping::Snap &snap, const QTransform &stageToView,
    const QRectF &view);

} // namespace wp
