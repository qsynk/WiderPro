#pragma once

#include "core/Scene.h"

#include <QPainter>

namespace wp {

// Renders a Generator layer's procedural content at `frame`. The painter is
// in stage coordinates; generators fill the camera frame (`area`, stage
// coordinates) and their positional params are relative to the camera centre.
void renderGenerator(
    QPainter &p, const Scene &scene, const Layer &layer, int frame, const QPolygonF &area);

} // namespace wp
