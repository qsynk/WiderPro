#pragma once

// Pictures of 3D scenes: for layers (with their animated values and a small
// cache) and for a viewport with a camera of its own.

#include "core/Layer.h"
#include "core/Scene3D.h"
#include "widerpro_rs.h"

#include <QImage>
#include <QPainter>

namespace wp {

// A view of `size` with the camera of the scene, lines as set there.
WpSpaceView space3dView(const QSize &size);

// The finished picture; transparent where nothing is. Null when it cannot be
// drawn (`error` says why). Kept for the next call with the same arguments.
QImage renderSpace3D(const Scene3D &space, const WpSpaceView &view, const QString &values = {},
    QString *error = nullptr);

// The animated values of a layer at `frame`, as "path value" lines.
QString space3dValues(const GeneratorSettings &settings, double frame);

// Draws a 3D layer into the camera frame. The painter is in camera
// coordinates (origin at the centre) with the layer's transform applied.
void drawSpace3D(QPainter &p, const GeneratorSettings &settings, int frame, const QSize &camera);

} // namespace wp
