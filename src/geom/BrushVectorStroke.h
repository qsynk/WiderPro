#pragma once

#include "core/BrushPreset.h"
#include "core/Drawing.h"

namespace wp::geom {

// The vector stroke a brush preset draws from pen samples (drawing units):
// per-point widths from the preset's size dynamics (pressure, speed, tilt...),
// start and end tapers, the preset's opacity and post-stroke smoothing. The
// stroke is a Brush stroke whose StrokePoint::pressure holds the final width
// fraction (minWidth 0, width = full size).
VectorStroke buildBrushVectorStroke(const BrushPreset &preset, const QVector<PenSample> &samples,
    ColorId color, double unitsPerStagePixel);

} // namespace wp::geom
