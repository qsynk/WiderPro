#pragma once
#include "core/Drawing.h"

#include <optional>
namespace wp {
class Layer;
namespace rig {
    std::optional<Drawing> bend(
        const Layer &layer, const Drawing &drawing, int frame, const QRectF &clip = { });
}
}
