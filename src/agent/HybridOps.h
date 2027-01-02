#pragma once

// A hybrid scene: a 3D set with drawings on top, put together by a node graph
// (docs/NODES.md). Insert > Hybrid Scene, and `hybrid` for connected apps.

#include "core/Types.h"

#include <QString>

namespace wp {
struct AppContext;
}

namespace wp::agent {

struct Reply;

bool isHybridOperation(const QString &verb);
Reply hybridOperation(const AppContext &ctx, const QString &line, int frame);
// A new layer of the scene is taken into a hybrid graph: `behind` the drawn
// character, else on top of the drawn effects. Nothing happens without one.
void hybridTake(const AppContext &ctx, Uid layer, bool behind);

} // namespace wp::agent
