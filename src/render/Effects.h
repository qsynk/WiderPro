#pragma once

#include "core/Layer.h"

#include <QImage>

namespace wp {

// Compositing ("satsuei") effects beyond the basic set handled in Renderer:
// diffusion, bloom, chromatic aberration, film grain, paper texture,
// vignette, motion blur, colour grade, outline, posterize.
// `image` is premultiplied ARGB in device pixels; `pixelsPerUnit` converts
// effect sizes from scene units to pixels; `frame` drives animated effects.
// Returns false when the effect type isn't handled here.
bool applyExtendedEffect(QImage &image, const LayerEffect &effect, double pixelsPerUnit, int frame);

} // namespace wp
