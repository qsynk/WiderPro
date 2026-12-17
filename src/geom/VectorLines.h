#pragma once

#include "core/Drawing.h"

namespace wp::geom {

// Age is measured from the first frame of this exposure. Negative ages
// request the finished, steady stroke (thumbnails and standalone art).
QPainterPath modifiedOutline(const VectorStroke &stroke, int age);

// Returns a fitted line, quadratic curve or ellipse. An empty result keeps
// the freehand stroke when the input does not resemble any supported shape.
QVector<StrokePoint> smartShape(const QVector<StrokePoint> &points);

bool connectLines(VectorStroke &first, const VectorStroke &second);
bool redrawLine(VectorStroke &stroke, QVector<StrokePoint> trace, bool widthOnly);

} // namespace wp::geom
