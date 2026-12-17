#pragma once

#include "core/Document.h"

#include <functional>

namespace wp::canvasSize {
// Anchor is the fixed point, from (0,0) top left to (1,1) bottom right.
QString resize(Document &doc, QSize size, QPointF anchor);
QString crop(Document &doc);
// Return false from progress to cancel before the undo transaction starts.
using Progress = std::function<bool(int completed, int total)>;
QString resample(Document &doc, int width, const Progress &progress = { });
} // namespace wp::canvasSize
