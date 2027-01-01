#pragma once

#include "agent/Wpl.h"

namespace wp::agent {

// The camera for connected clients: cam look X Y ZOOM, cam follow ID|off,
// cam preset NAME. The older "cam FRAME channel value" stays in Controls.
bool isCameraOperation(const QString &line);
// `frame` is the one that "look" keys (from 0).
Reply cameraOperation(const AppContext &ctx, const QString &line, int frame);
// `wp_get cam`.
Reply describeCamera(Document &doc);

} // namespace wp::agent
