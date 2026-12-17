#pragma once

#include "core/Drawing.h"

#include <QVector>

#include <optional>

namespace wp::geom {

// Vector magnet and post correction for the Pencil and Brush tools (G20).
struct MagnetSettings {
    bool snapEnds = false; // Start and end of a stroke snap to nearby lines
    double snapRadius = 10.0; // Screen pixels
    bool postCorrection = false; // Simplify + smooth the finished stroke
    double correctionStrength = 0.5; // 0..1
};

// Nearest point of the centrelines of `strokes` to `p` within `radius`
// (drawing units); none when no line is that close. Strokes with uid
// `ignoreUid` are skipped.
std::optional<QPointF> nearestOnStrokes(
    const QVector<VectorStroke> &strokes, const QPointF &p, double radius, Uid ignoreUid = 0);

// Snaps the first and last point of `points` onto the nearest line of
// `strokes` (radius in drawing units). Returns how many ends moved (0..2).
int snapEndsToLines(QVector<StrokePoint> &points, const QVector<VectorStroke> &strokes, double radius);

// Simplifies and smooths a finished stroke; end points stay put. `unitsPerPixel`
// converts the tolerance (about one screen pixel at full strength) to drawing units.
QVector<StrokePoint> postCorrect(
    const QVector<StrokePoint> &points, double strength, double unitsPerPixel);

// Applies the enabled parts of `s` (correction first, then snapping).
// `viewScale` = screen pixels per stage unit, `drawingScale` = stage units per drawing unit.
void applyMagnet(QVector<StrokePoint> &points, const QVector<VectorStroke> &others,
    const MagnetSettings &s, double viewScale, double drawingScale);

} // namespace wp::geom
