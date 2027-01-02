#pragma once

#include "core/Animation.h"

#include <QVector>

// Curves that one pair of handles cannot make, written out as ordinary keys
// between two keys, so that every one of them can still be moved.
namespace wp::ease {

enum class Shape {
    Bounce, // Falls to the second value, hits it and hops back, ever lower
    Elastic, // Shoots past the second value and swings back to rest
};

// The keys from `a` to `b`, both included (their frames and values are kept).
// Only `a` and `b` themselves when the stretch is too short.
QVector<Keyframe> keys(const Keyframe &a, const Keyframe &b, Shape shape);

} // namespace wp::ease
