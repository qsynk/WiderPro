#pragma once

#include "core/Document.h"

#include <QColor>

// Editing all drawings near the playhead at once. Which frames those are is
// kept in ViewOptions; the canvas shows them and these edits change them.
namespace wp::multiframe {

bool isOn(const Document &doc);
void setOn(Document &doc, bool on);
// How far the range reaches before and after the playhead.
void setReach(Document &doc, int before, int after);
// The current layer's frames in the range; empty when it is off or the layer
// has no drawings to change.
CellSelection cells(const Document &doc);
// Every drawing of the range in one undo step each. They return how many
// drawings changed.
int clear(Document &doc);
int recolour(Document &doc);

} // namespace wp::multiframe
