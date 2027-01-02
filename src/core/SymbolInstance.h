#pragma once

#include "core/Types.h"

#include <QMap>

#include <algorithm>
#include <cmath>

namespace wp {

// How an instance layer shows its symbol (core/Symbols.h). Where it stands, how
// large, how turned, how strong and in which tint are the layer's own settings.
struct SymbolInstance {
    enum class Play {
        Once, // Then stays on the last frame
        Loop,
        PingPong, // Forwards and back again
        Single, // Stands on one frame, which can have keys
    };
    Uid symbol = 0;
    Play play = Play::Loop;
    int first = 0; // The frame of the symbol it begins with
    double speed = 1.0;
    int frame = 0; // Single: the frame that is shown while there are no keys
    QMap<int, int> keys; // Single: from this frame of the timeline on, that frame of the symbol

    bool operator==(const SymbolInstance &) const = default;

    // The frame of a symbol of `length` frames that is seen at `at`.
    int localFrame(int at, int length) const
    {
        if (length <= 1)
            return 0;
        if (play == Play::Single) {
            int shown = frame;
            if (!keys.isEmpty()) {
                auto it = keys.upperBound(at);
                shown = it == keys.begin() ? it.value() : std::prev(it).value();
            }
            return std::clamp(shown, 0, length - 1);
        }
        const auto moved = static_cast<long long>(std::floor(at * speed + 1e-6)) + first;
        const auto wrap = [moved](long long period) { return int(((moved % period) + period) % period); };
        if (play == Play::Once)
            return int(std::clamp<long long>(moved, 0, length - 1));
        if (play == Play::Loop)
            return wrap(length);
        const int step = wrap(2LL * length - 2);
        return step < length ? step : 2 * length - 2 - step;
    }
};

} // namespace wp
