#pragma once

// Where something new in 3D belongs: in the part of the page the person is
// looking at, inside the comic panel they work in.

#include "core/Layer.h"

#include <QRectF>

namespace wp {
class Document;
}

namespace wp::space {

// That part in pixels of the camera frame, for the 3D layer `layer` (0: a new
// one). The whole frame when nothing narrows it down (no window, or the page
// is seen in full and has no panels).
QRectF targetArea(const Document &doc, Uid layer);
// The panel new things go into: the one around the current layer, else the one
// under the middle of the view. 0: none.
Uid targetPanel(const Document &doc);
// The 3D layer for something new. The active one, unless it belongs to another
// panel or none of it is seen where one is looking: then a new one there.
Uid layerForNew(Document &doc);

} // namespace wp::space
