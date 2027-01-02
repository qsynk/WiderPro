#pragma once

// A 3D scene turned into a drawing one can go on with: the ink lines as vector
// strokes, and flat colours, shade and cast shadow as paint, each on a layer of
// its own. And perspective guides that agree with the camera.

#include "app/space/SpaceBeside.h"
#include "core/Types.h"
#include "panels/PanelRegistry.h"

#include <QString>

namespace wp::space {

// Makes the layers over the 3D layer, as one undo step, and hides it. Returns
// the uid of the folder, 0 with `error` on failure.
Uid turnIntoDrawing(Document &doc, Uid layer, QString *error = nullptr);
// The same on a thread of its own, with the window staying in use. `done` is
// told why nothing came of it (empty: the layers are there).
Cancel turnIntoDrawingLater(const AppContext &ctx, std::function<void(const QString &error)> done = {});
// One guide with the vanishing points of the scene's camera.
bool perspectiveGuides(Document &doc, Uid layer, QString *error = nullptr);

} // namespace wp::space
