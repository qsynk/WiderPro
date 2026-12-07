#pragma once

#include "core/Drawing.h"

#include <QPainterPath>
#include <QPolygonF>
#include <QTransform>

namespace wp::geom {

// Smooth curve through the stroke points (Catmull-Rom converted to cubics).
QPainterPath centerlinePath(
    const QVector<StrokePoint> &points, bool closed = false, bool smooth = true);

// The filled shape of a stroke: variable-width outline for Brush strokes and
// pressure-sensitive Pencils, a regular pen outline for uniform Pencils.
// Invisible strokes return an empty path.
QPainterPath strokeOutline(const VectorStroke &stroke);

// Width of the stroke at a point with the given (mapped) pressure.
double widthAt(const VectorStroke &stroke, double pressure);

// Moving-average smoothing that keeps the end points. strength 0..1.
QVector<StrokePoint> smoothPoints(
    const QVector<StrokePoint> &points, double strength, int iterations = 2);
// Ramer-Douglas-Peucker simplification (removes redundant points).
QVector<StrokePoint> simplifyPoints(const QVector<StrokePoint> &points, double tolerance);
// Evenly spaced points along the polyline (pressure/tilt interpolated).
QVector<StrokePoint> resamplePoints(const QVector<StrokePoint> &points, double spacing);
double polylineLength(const QVector<StrokePoint> &points);

double distanceToSegment(const QPointF &p, const QPointF &a, const QPointF &b);
double distanceToStroke(const VectorStroke &stroke, const QPointF &p);
bool hitStroke(const VectorStroke &stroke, const QPointF &p, double tolerance);

// Removes the parts of the stroke inside `area` and returns what remains
// (zero or more strokes). With keepInside the parts outside are removed.
QVector<VectorStroke> clipStroke(
    const VectorStroke &stroke, const QPainterPath &area, bool keepInside = false);

// Applies a transform to the points; width scales with the transform.
VectorStroke transformedStroke(const VectorStroke &stroke, const QTransform &t);

// Rectangle/ellipse/polygon helpers for shape tools (closed point lists).
QVector<StrokePoint> rectanglePoints(const QRectF &r);
QVector<StrokePoint> ellipsePoints(const QRectF &r, int segments = 0);

} // namespace wp::geom
