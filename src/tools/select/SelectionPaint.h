#pragma once

#include "tools/SelectionOps.h"

namespace wp::selops {

enum class Alignment { Inside, Centre, Outside };

// Match disconnected pixels, including their alpha. Transparent pixels are
// compared in premultiplied space so unused RGB never affects the selection.
SelectionMask colourGamut(const QImage &image, QPoint seed, int tolerance, QPointF origin);
bool selectGamut(Document &doc, QPointF point, Refer refer, int tolerance, SelectionMask::Op op);

// The outline is independent artwork in stage coordinates on the current frame.
BitmapCanvas selectionOutline(
    const SelectionMask &mask, double width, Alignment side, QColor color);
bool addOutline(Document &doc, double width, Alignment side);

} // namespace wp::selops
