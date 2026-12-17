#pragma once

#include "core/Document.h"

namespace wp::selectionlayer {

// Selection layers (G12): a selection saved in a hidden drawing layer flagged
// Layer::selectionStore. Its bitmap alpha is the selection (stage
// coordinates); it is listed in the Layers panel, never rendered, and saved in
// project files.

// Saves the current selection as a new selection layer (one undo step; the
// current layer stays). Returns the layer, or null when nothing is selected.
Layer *save(Document &doc, const QString &name = {});
// Loads a selection layer into the selection (one undo step). `op` combines
// it with the existing selection. False when `uid` is not a selection layer.
bool load(Document &doc, Uid uid, SelectionMask::Op op = SelectionMask::Op::Replace);
// Selection layers of the scene, top to bottom.
QVector<Uid> layers(const Document &doc);

} // namespace wp::selectionlayer
