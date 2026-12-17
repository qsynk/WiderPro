#pragma once

#include "core/Drawing.h"

namespace wp::geom {

// Adjust line width by brushing (G30): per-point width scaling of vector strokes.
enum class WidthMode { Thicken, Thin, Set };

struct WidthBrush {
    WidthMode mode = WidthMode::Thicken;
    double radius = 10.0; // Drawing units
    double strength = 0.3; // Thicken / Thin: relative width change per dab at full weight (0..1)
    double targetWidth = 3.0; // Set: width the dab pulls the line towards (drawing units)
    double falloff = 0.5; // 0 = full effect over the whole radius, 1 = linear fade to the edge
    double pressure = 1.0; // 0..1 scales the effect of this dab
};

// Weight (0..1) of a dab at distance `d` from its centre.
double dabWeight(double d, double radius, double falloff);

// One dab at `center`: scales the width of every point of Brush and Pencil
// strokes inside the radius. Strokes whose points are far apart gain points
// where the dab touches them so the change can be local. Returns the number
// of strokes changed.
int applyWidthDab(ArtContent &art, const QPointF &center, const WidthBrush &brush);

// The width of each point of the stroke (drawing units).
QVector<double> pointWidths(const VectorStroke &stroke);

} // namespace wp::geom
