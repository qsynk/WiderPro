#pragma once

#include "core/Layer.h"

namespace wp {

class Document;
struct SelectionMask;

// Converts a stage-space SelectionMask (including feathered alpha and
// outsideSelected) into a LayerMask in mask coordinates (layer-local when
// `linked`, stage when unlinked).
LayerMask filterMaskFromSelection(
    const SelectionMask &sel, const Layer &layer, int frame, bool linked = true);

// Undoable per-effect filter mask operations (G166). All refuse locked layers
// and return true when a change was applied.
bool addFilterMask(Document &doc, Uid layerUid, int effectIndex, bool revealAll = false,
    bool enterEdit = true);
bool addFilterMaskFromSelection(
    Document &doc, Uid layerUid, int effectIndex, bool enterEdit = true);
bool applySelectionToFilterMask(Document &doc, Uid layerUid, int effectIndex);
bool setFilterMaskEnabled(Document &doc, Uid layerUid, int effectIndex, bool enabled);
bool setFilterMaskLinked(Document &doc, Uid layerUid, int effectIndex, bool linked);
bool invertFilterMask(Document &doc, Uid layerUid, int effectIndex);
bool fillFilterMask(Document &doc, Uid layerUid, int effectIndex, bool visible);
bool deleteFilterMask(Document &doc, Uid layerUid, int effectIndex);

// Adds a new effect with a filter mask in a single undo macro and optionally
// enters mask paint mode for that effect.
bool createFilterMaskEffect(Document &doc, Uid layerUid, LayerEffect::Type type,
    bool revealAll = false, bool fromSelection = false, bool enterEdit = true);

} // namespace wp
