#pragma once

#include "core/BrushPreset.h"

#include <QColor>
#include <QImage>
#include <QSize>

namespace wp {

// A sample stroke of the preset on a transparent image: an S-curve whose
// pressure rises then falls, as brush lists and the brush editor show it.
// The preset's size is scaled to fit the height. `size` is in logical
// pixels; the image is size * dpr with that device pixel ratio.
QImage renderBrushPreview(
    const BrushPreset &preset, const QSize &size, const QColor &color, qreal dpr = 1.0);

} // namespace wp
