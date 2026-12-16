#pragma once

#include "core/Document.h"

#include <QPointF>
#include <QStringList>

namespace wp {

// Operations on many cels at once ("Apply Filter to Cels", "Transform
// Cels"). Both act on every distinct drawing exposed in frames [from, to] of
// the given drawing layers (all the layer's drawings when from < 0) and
// record one undo step for the whole operation. Locked layers are skipped.

// What a cel range operation touched.
struct CelRangeResult {
    int drawings = 0; // Distinct drawings changed
    int layers = 0; // Layers with at least one changed drawing
    QString error; // Set when nothing could be done (e.g. unsupported effect)
};

// The distinct drawings of `layer` exposed in [from, to] (all when from < 0),
// in order of first appearance.
QStringList drawingsInRange(const Layer &layer, int from, int to);

// Bakes an image effect into the bitmap art (every art layer and sub-layer)
// of the drawings. Vector art is left alone. Sizes are in drawing units;
// bitmaps grow by the effect's reach so blurs and outlines are not cut off.
// MatteTone and ColourOverride are not image filters and are refused.
CelRangeResult applyFilterToCels(
    Document &doc, const QVector<Uid> &layers, int from, int to, const LayerEffect &effect);

struct CelTransform {
    QPointF offset; // Drawing units
    double scaleX = 1.0;
    double scaleY = 1.0;
    double rotation = 0.0; // Degrees, clockwise on screen
    // True when this changes nothing.
    bool isIdentity() const
    {
        return offset.isNull() && scaleX == 1.0 && scaleY == 1.0 && rotation == 0.0;
    }
    // Maps a drawing's coordinates: scale and rotate about `pivot`, then offset.
    QTransform matrix(const QPointF &pivot) const;
};

// Transforms the vector strokes and fills and the bitmaps of the drawings
// (stroke widths follow the scale). Bitmaps that only move or scale uniformly
// keep their pixels; others are resampled.
CelRangeResult transformCels(
    Document &doc, const QVector<Uid> &layers, int from, int to, const CelTransform &transform);

// Transforms one art content (used by transformCels).
void transformArt(ArtContent &art, const QTransform &t);

} // namespace wp
