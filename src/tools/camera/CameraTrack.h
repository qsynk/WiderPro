#pragma once

#include "core/Scene.h"

#include <QMap>
#include <QPointF>
#include <QRectF>

#include <functional>

namespace wp {

struct TrackResult {
    QMap<int, QPointF> points; // Where the box was found, by frame
    int lostAt = -1; // The frame where it no longer looked like it
};

// Follows what is in `box` (stage coordinates, at `from`) through the frames up
// to `to` by comparing pictures of the drawing. With `layer` only that layer is
// looked at. `progress` gets each frame and stops the work by returning false.
TrackResult trackDrawing(const Scene &scene, Uid layer, const QRectF &box, int from, int to,
    const std::function<bool(int)> &progress = {});

} // namespace wp
