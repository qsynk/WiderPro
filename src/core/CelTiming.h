#pragma once

#include "core/Document.h"

namespace wp::timing {
bool extendOnDraw();
void setExtendOnDraw(bool on);
// At the playhead, or at the midpoint of each complete hold in the selection.
// Without a range the midpoint operation visits the full selected columns.
int splitHolds(Document &doc, bool midpoints);
QString stretch(Document &doc, CellSelection cells, int length);
QString retime(Document &doc, int frameCount, double fps);
} // namespace wp::timing
