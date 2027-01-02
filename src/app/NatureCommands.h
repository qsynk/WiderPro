#pragma once

// Insert > Nature: a ready one as a layer of its own, and the same turned into
// ordinary drawings.

#include "core/Layer.h"
#include "panels/PanelRegistry.h"

#include <QString>

namespace wp {

// On top of the current layer's group; one undo step. 0 for an unknown id.
Uid addNature(Document &doc, const QString &id);
// Frames from..to (0 based) of a nature layer as cels of a new vector layer
// above it, which takes its place. One undo step. `done` gets the new layer,
// or 0 when cancelled. With `wait` all is done before it returns.
void natureToDrawings(const AppContext &ctx, Uid layer, int from, int to, bool wait,
    const std::function<void(Uid)> &done = {});

} // namespace wp
