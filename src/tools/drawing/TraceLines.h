#pragma once

#include "core/Document.h"

namespace wp::tracelines {

// The three fixed colour-trace swatches (DESIGN-v2: trace red / blue / green).
struct Colours {
    ColorId red = 0; // Highlight
    ColorId blue = 0; // Shadow
    ColorId green = 0; // Secondary
    ColorId byIndex(int i) const { return i == 1 ? red : i == 2 ? blue : i == 3 ? green : 0; }
};

// Colour of trace swatch `index` (0 red, 1 blue, 2 green): the palette's
// "Trace ..." swatch when it exists, else the default the swatch is created with.
QColor traceColour(const PaletteList &palettes, int index);

// Adds the swatches "Trace Red", "Trace Blue" and "Trace Green" to the first
// palette when missing (one undo step) and returns their ids.
Colours ensureSwatches(Document *doc);
// The ColourTrace sub-layer of the layer, created on demand (anchor Colour).
// Returns 0 when the layer is not a drawing layer.
Uid ensureSubLayer(Document *doc, Uid layerUid);
// Makes the trace sub-layer the one drawing tools edit (creates it, shows it).
// Returns its uid or 0.
Uid activateTraceLayer(Document *doc);

struct ConvertOptions {
    bool allDrawings = false; // Else only the current drawing
    bool hideTraceLayer = false; // Hide the trace sub-layer afterwards
};
// Copies the strokes of the ColourTrace sub-layer into the Colour art layer as
// Invisible strokes (paint boundaries). Already converted strokes are not
// copied twice. One undo step. Returns the number of strokes created.
int convertTraceLines(Document *doc, Uid layerUid, const ConvertOptions &options);

} // namespace wp::tracelines
