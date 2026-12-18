#pragma once

// Match lines (roadmap G142): merge a correction line pass (or another drawing
// layer's line art) into a target animation cel layer, respecting world
// transforms, held cels, selection masks, alpha lock, layer locks, and single-step
// undo.

#include "core/Document.h"

#include <QString>
#include <QVector>

namespace wp::matchlines {

enum class Scope {
    CurrentFrame,
    CellSelection,
    AllFrames,
};

enum class Placement {
    Above, // Merged lines drawn above existing target cel art
    Below, // Merged lines drawn beneath existing target cel art
};

enum class ColourMode {
    KeepSource, // Keep source stroke colours and bitmap pixels
    CorrectionTint, // Recolour merged lines to the correction layer's colour
    CurrentColour, // Recolour merged lines to the document's current swatch
};

struct Options {
    Uid sourceLayer = 0; // Correction / line-pass layer to merge from
    Uid targetLayer = 0; // Cel drawing layer to merge into
    ArtLayer targetArtLayer = ArtLayer::Line; // Destination art layer on target
    Uid targetSubLayer = 0; // Optional destination sub-layer (0 = targetArtLayer)
    Scope scope = Scope::CurrentFrame;
    Placement placement = Placement::Above;
    ColourMode colourMode = ColourMode::KeepSource;
    bool includeFills = false; // Also merge vector fills (false = lines + bitmaps only)
    bool includeSubLayers = true; // Include visible non-Notes sub-layers of source
    bool splitHeldCels = true; // Split held target cels when corrections vary or only cover part of a hold
    bool hideSourceLayer = false; // Hide the source correction layer afterwards
    bool clearSourceDrawings = false; // Clear the merged cells from the source layer
};

struct Result {
    bool applied = false;
    int framesProcessed = 0; // Timeline frames where correction lines were merged
    int drawingsUpdated = 0; // Distinct target cels created or modified
    int heldCelsSplit = 0; // New target cels created by splitting held cels
    int strokesMerged = 0;
    int fillsMerged = 0;
    int bitmapsMerged = 0;
    QString error;
    QString message;
};

// Best default source layer: current layer if it is a correction layer, else
// topmost visible correction layer, else current drawing layer when another
// drawing layer exists below it.
Uid defaultSourceLayer(const Document &doc);

// Best default editable target layer for `sourceLayer` (prefers the nearest
// editable non-correction drawing layer below `sourceLayer`).
Uid defaultTargetLayer(const Document &doc, Uid sourceLayer);

// Timeline frames addressed by `scope` (deduplicated, sorted ascending).
QVector<int> scopeFrames(const Document &doc, Scope scope);

// Merges the correction line pass described by `options` into the target cels
// as a single undo step. Returns Result with applied=false and a reason in
// `error` if validation fails or nothing changes.
Result mergeCorrectionLines(Document &doc, const Options &options);

} // namespace wp::matchlines
