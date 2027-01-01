#pragma once

#include "core/Scene.h"

#include <QPointF>

// The changes a hand makes to a camera, shared by the camera tool and by
// looking through the camera. Each works on the state from before the gesture.

namespace wp::cameraedit {

// Moves where the camera looks at `frame` by `by` stage units. With auto key
// off the whole move of the camera shifts; a followed camera is re-composed.
void move(CameraState &state, const Scene &scene, int camera, int frame, const QPointF &by,
    bool autoKey);
// Makes the frame `factor` times as large (below 1: closer).
void resize(CameraState &state, int camera, int frame, double factor, bool autoKey);
void turn(CameraState &state, int camera, int frame, double degrees, bool autoKey);

} // namespace wp::cameraedit
