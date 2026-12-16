#pragma once

// Anti-overflow (roadmap G19): while painting on bitmap art, pixels outside
// the closed region under the stroke's start point are not painted. The
// region is computed once, when the stroke starts, from a render of the
// reference layers (or of every other visible layer).

#include "core/Document.h"
#include "core/Selection.h"

#include <functional>

namespace wp::stayinside {

enum class Refer {
    Reference = 0, // Layers marked Layer::reference
    OtherLayers = 1, // Every visible layer except the one being drawn on
};

struct Region {
    bool restrict = false; // False: the stroke is not limited (start on a line, or area not closed)
    SelectionMask mask; // Stage coordinates
};

Region regionAt(const Document &doc, Refer refer, const QPointF &startStage);

// Coverage (0..1) at a point of a drawing, multiplied with `other` when given.
std::function<double(const QPointF &)> coverage(const Region &region, const QTransform &localToStage,
    std::function<double(const QPointF &)> other = {});

} // namespace wp::stayinside
