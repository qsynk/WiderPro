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
// `stageToPixel`, when given, maps stage units to image pixels (blur centres);
// without it the stage origin is the image centre. With `keepAlpha`, vignette
// and film grain stay inside the image's own alpha.
bool applyExtendedEffect(QImage &image, const LayerEffect &effect, double pixelsPerUnit, int frame,
    const QTransform *stageToPixel = nullptr, bool keepAlpha = false, double fps = 24.0);

// How many pixels the effect can carry colour away from the art, or -1 when
// that is not limited. Only for effects drawn by the Rust library.
double rustEffectReach(const LayerEffect &effect, double pixelsPerUnit);

// MatteTone: darkens (tone) or lightens (highlight) `image` where `matte`
// (same size, premultiplied; only its alpha is used) is opaque. The result
// stays inside the image's own alpha. `matteOpacity` scales the matte (the
// matte layer's own opacity).
void applyMatteTone(QImage &image, const QImage &matte, const LayerEffect &effect,
    double pixelsPerUnit, double matteOpacity = 1.0);

// True when the effect's result depends on the frame (e.g. animated film
// grain), so a layer using it never looks the same on every frame. Unknown
// types count as changing, to stay safe for caches.
bool effectChangesOverTime(const LayerEffect &effect);

} // namespace wp
