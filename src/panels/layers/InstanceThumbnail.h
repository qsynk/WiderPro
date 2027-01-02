#pragma once

#include <QImage>
#include <QSize>
#include <QString>

namespace wp {

class Layer;
class Scene;

// What a thumbnail of `layer` shows at `frame`: its drawing's name, or for an
// instance of a symbol the frame of the symbol.
QString thumbnailName(const Scene &scene, const Layer &layer, int frame);

// The picture of an instance of a symbol on `paper`, as large as `size` allows.
// Null when there is nothing to see.
QImage instanceThumbnail(
    const Scene &scene, const Layer &layer, int frame, const QSize &size, const QColor &paper);

} // namespace wp
