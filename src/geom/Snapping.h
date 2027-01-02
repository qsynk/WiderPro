#pragma once

#include <QLineF>
#include <QPointF>
#include <QRectF>
#include <QVector>

#include <optional>

// Snapping a box or a point that is being moved to the edges, middles, points
// and spacings of the things around it.
namespace wp::snapping {

struct Targets {
    QVector<double> xs, ys; // Edges and middles
    QVector<QPointF> points; // Line ends and control points
    QVector<QRectF> boxes; // For equal spacing

    void addBox(const QRectF &box);
};

struct Snap {
    QPointF offset; // Add to the move
    std::optional<double> x, y; // The line that was caught, for showing it
    std::optional<QPointF> point;
    QVector<QLineF> gaps; // The equal gaps that were caught
};

// A box (and the points travelling with it) being moved. A point that meets a
// target point wins; else each direction catches the nearest line or the
// nearest place with equal gaps, on its own.
Snap snapMove(const QRectF &box, const QVector<QPointF> &points, const Targets &targets,
    double tolerance);

// A single point, e.g. the corner of a shape being drawn.
Snap snapPoint(const QPointF &at, const Targets &targets, double tolerance);

} // namespace wp::snapping
