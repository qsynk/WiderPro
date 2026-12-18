#pragma once

// Autopaint lines (roadmap G143): automatically recolour lines from their
// surrounding painted areas (vector fills, bitmap paint, and optionally other
// visible reference/cel layers), supporting dominant / darker / lighter rules,
// held cels, selection masks, protected colours, locks, transformed layers,
// and single-step undo.

#include "core/Document.h"
#include "tools/inkpaint/FillOps.h"

#include <QString>

namespace wp::autopaintlines {

enum class TargetLines {
    ColourLines, // Coloured (non-black/grey) lines & ColourTrace sub-layer lines
    CurrentSwatchOnly, // Only lines matching the document's current swatch colour
    AllLines, // All visible lines (still skipping protected swatches when enabled)
};

enum class PickRule {
    Dominant, // Most frequent surrounding fill colour
    Darker, // Darkest surrounding fill colour (shadow borders)
    Lighter, // Lightest surrounding fill colour (highlight borders)
};

struct Options {
    fillops::ApplyTo applyTo = fillops::ApplyTo::Current;
    TargetLines targetLines = TargetLines::ColourLines;
    PickRule pickRule = PickRule::Dominant;
    double sampleRadius = 6.0; // Stage/drawing units to probe outward from lines
    bool includeReferLayers = true; // Sample paint from other visible drawing layers
    bool respectProtected = true; // Never recolour protected swatches / matching pixels
    bool createMissingSwatches = true; // Add swatch if winning bitmap colour has none
    bool includeSubLayers = true; // Also process visible unlocked ColourTrace / Normal sub-layers
    int colorTolerance = 32; // RGB tolerance (0..255) for matching bitmap colours
};

struct Result {
    bool applied = false;
    int drawingsUpdated = 0; // Distinct drawings modified (held cels counted once)
    int strokesRepainted = 0;
    int bitmapPixelsRepainted = 0;
    int protectedSkipped = 0;
    int swatchesAdded = 0;
    QString error;
    QString message;
};

// Automatically colours qualifying lines in the drawings selected by `options.applyTo`
// from their surrounding painted areas as a single undo step.
Result autoPaintLines(Document &doc, const Options &options = {});

} // namespace wp::autopaintlines
