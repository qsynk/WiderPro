#pragma once

#include "core/Layer.h"

namespace wp {

// Full-device, premultiplied images. The caller has reset the painter transform.
void compositeLayer(QPainter &p, QImage source, BlendMode mode);
// A full-strength pass-through group does not itself require a surface.
// The caller still checks masks, effects, clipping and adjustments.
bool directGroupBlend(const Layer &layer);
bool isolatesChildBlends(const Layer &layer);
void thresholdMonochrome(QImage &image);

} // namespace wp
