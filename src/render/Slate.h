#pragma once

#include "core/Scene.h"

#include <QPainter>

namespace wp {

// Burns the production slate (title, episode, part, cut, frame, duration,
// artist, memo) into an exported frame of `size` pixels.
void paintSlate(QPainter &p, const Scene &scene, int frame, const QSize &size);

} // namespace wp
