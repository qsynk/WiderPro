#pragma once

#include "core/Drawing.h"

#include <QVector>

#include <functional>
#include <utility>

// The drawings between two key drawings of vector lines and fills: each line of
// the first is paired with one of the second by where it lies, its shape and its
// place in the order, and the pairs move, turn and change into each other.
namespace wp::geom {

// One line or fill of a key drawing.
struct ShapeRef {
    int art = 0; // ArtLayer
    bool fill = false;
    int index = 0;
    bool operator==(const ShapeRef &) const = default;
};

struct ShapePair {
    ShapeRef from, to;
    bool operator==(const ShapePair &) const = default;
};

// The middle of a line or fill and points along it, for pairing and for marks.
QPolygonF shapeSamples(const Drawing &drawing, const ShapeRef &ref, int count);
QVector<ShapeRef> shapesOf(const Drawing &drawing);

// Pairs of lines with lines and fills with fills of the same art layer. The
// pairs in `fixed` are kept; each shape is in one pair at most.
QVector<ShapePair> pairShapes(const Drawing &a, const Drawing &b, const QVector<ShapePair> &fixed = {});

// Where the lines of `a` are in `b`: `count` places along each pair of lines, the
// place in `a` first.
QVector<std::pair<QPointF, QPointF>> partners(
    const Drawing &a, const Drawing &b, const QVector<ShapePair> &pairs, int count);

// The drawing at `t` between a (0) and b (1). What has no partner is there in
// the half of its own key. Painted pixels are not changed: the picture of the
// nearer key is used.
Drawing between(const Drawing &a, const Drawing &b, const QVector<ShapePair> &pairs, double t);

enum class Ease { Even, SlowIn, SlowOut, Both }; // Both: slow out of a and into b
double eased(Ease ease, double t);

} // namespace wp::geom
