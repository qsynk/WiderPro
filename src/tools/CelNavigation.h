#pragma once
#include "core/Types.h"

namespace wp {
class Tool;
struct PinnedCel {
    Uid layer = 0;
    int frame = -1;
};
PinnedCel pinnedCel(const Tool *tool);
} // namespace wp
