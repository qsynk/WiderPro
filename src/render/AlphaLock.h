#pragma once

#include <QImage>
#include <QRect>

namespace wp {

// Gives the pixels of `target` inside `rect` (target pixel coordinates) the
// alpha of `reference` at the same place, keeping their colour: reference
// pixel = target pixel + `refOffset`. Pixels outside `reference` become
// transparent; a pixel whose alpha fell to zero gets the reference pixel
// back. Both images are Format_ARGB32_Premultiplied.
//
// Used for "lock transparent pixels" (painting cannot change alpha) and for
// clip groups (layers clipped to a base never extend past its pixels).
void restoreAlpha(QImage &target, const QRect &rect, const QImage &reference, const QPoint &refOffset);

// Whole-image form: both images have the same size.
void restoreAlpha(QImage &target, const QImage &reference);

} // namespace wp
