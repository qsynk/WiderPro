#pragma once

#include "core/Guide.h"

#include <QPainter>
#include <QTransform>
#include <QVector>

namespace wp {
class Layer;
}

namespace wp::guides {

// Draws the enabled guides. `stageToView` maps stage to widget coordinates,
// `viewRect` is the visible widget area.
void paint(QPainter &p, const QVector<Guide> &guides, const QTransform &stageToView,
    const QRectF &viewRect, bool showHandles);

// Path rulers take precedence, newest enabled first. Pass start as current
// on press so the first dab is on the path too. Other guides snap direction: from the stroke start, returns `current` projected
// onto the closest guide direction (ruler, grid axes, perspective lines).
// Returns `current` unchanged when no non-symmetry guide is enabled.
QPointF constrain(const QVector<Guide> &guides, const QPointF &start, const QPointF &current);

// Mirror transforms (stage space) for the enabled symmetry guides; the
// identity is not included. Draw tools add a mirrored copy per transform.
QVector<QTransform> symmetryTransforms(const QVector<Guide> &guides, const QPointF &start);

// The guides that hold while `layer` is drawn on: those of no layer and those
// of it or of a folder it is in.
QVector<Guide> forLayer(const QVector<Guide> &guides, const Layer *layer);

// Editable handle points of a guide (origin, vanishing points) in stage space.
QVector<QPointF> handles(const Guide &guide);
// Moves handle `index` of the guide to `stagePos`.
void setHandle(Guide &guide, int index, const QPointF &stagePos);

} // namespace wp::guides
