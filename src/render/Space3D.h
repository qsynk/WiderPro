#pragma once

// Pictures of 3D scenes: for layers (with their animated values and a small
// cache) and for a viewport with a camera of its own.

#include "core/Layer.h"
#include "core/Scene3D.h"
#include "widerpro_rs.h"

#include <QImage>
#include <QVector>

#include <memory>
#include <QPainter>

namespace wp {

// A view of `size` with the camera of the scene, lines as set there.
WpSpaceView space3dView(const QSize &size);

// The separate passes of one picture, for the node graph (docs/3D.md).
struct Space3DPasses {
    QImage colour, flat, shade, lines; // Premultiplied; clear where nothing is
    QVector<float> depth; // Metres; infinity where nothing is
    QVector<uint32_t> ids; // Object numbers
};
// Null when it cannot be drawn. The last two are kept.
std::shared_ptr<const Space3DPasses> space3dPasses(const GeneratorSettings &settings, int frame, const QSize &size, double lineScale);

// The finished picture; transparent where nothing is. Null when it cannot be
// drawn (`error` says why). Kept for the next call with the same arguments.
QImage renderSpace3D(const Scene3D &space, const WpSpaceView &view, const QString &values = {},
    QString *error = nullptr);

// The animated values of a layer at `frame`, as "path value" lines.
QString space3dValues(const GeneratorSettings &settings, double frame);

// While a 3D scene is being dragged its pictures are made on a thread of
// their own: the canvas shows the one handed in here for the scene of this
// revision and these values, instead of drawing it itself. A draft stands in
// at any size, a full picture only while it is large enough. Only the thread
// of the interface sees them.
void setSpace3DStandIn(
    quint64 revision, const QString &values, const QImage &image, bool draft);
void clearSpace3DStandIn(quint64 revision = 0); // 0: all

// Draws a 3D layer into the camera frame. The painter is in camera
// coordinates (origin at the centre) with the layer's transform applied.
void drawSpace3D(QPainter &p, const GeneratorSettings &settings, int frame, const QSize &camera);

} // namespace wp
