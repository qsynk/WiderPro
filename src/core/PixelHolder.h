#pragma once

#include <functional>

namespace wp {

class Pixels;

// Implemented by undo commands that keep pictures, so that those can be packed
// like the ones in the scene. Only for the thread that owns the command.
struct PixelHolder {
    virtual ~PixelHolder() = default;
    virtual void visitPixels(const std::function<void(Pixels &)> &visit) = 0;
};

} // namespace wp
