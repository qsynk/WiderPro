#pragma once
#include <QString>

namespace wp {
class Scene;
class Layer;
QString celPreview(const Scene &scene, const Layer *layer, int frame);
} // namespace wp
