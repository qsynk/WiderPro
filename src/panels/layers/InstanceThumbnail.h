#pragma once

#include <QImage>
#include <QSize>
#include <QString>

namespace wp {

class Layer;
class Scene;

// Whether `layer` has a picture without having drawings: a symbol, a 3D scene,
// a gradient, rain ...
bool hasOwnThumbnail(const Layer &layer);

// What a thumbnail of `layer` shows at `frame`: its drawing's name, or for an
// instance of a symbol the frame of the symbol. A 3D scene or generator keeps
// one picture over time, made when it is changed.
QString thumbnailName(const Scene &scene, const Layer &layer, int frame);

// The picture of such a layer on `paper`, as large as `size` allows.
// Null when there is nothing to see.
QImage ownThumbnail(
    const Scene &scene, const Layer &layer, int frame, const QSize &size, const QColor &paper);

} // namespace wp
