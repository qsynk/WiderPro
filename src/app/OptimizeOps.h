#pragma once

// Scene optimization (G138): remove unused swatches, merge duplicate swatches
// (remapping all vector strokes, fills and ColourOverride effects), remove
// unexposed drawings, and merge identical drawings on the same layer.

#include "core/Scene.h"

namespace wp {

class Document;

struct OptimizeOptions {
    bool removeUnusedSwatches = true;
    bool keepProtectedSwatches = true;
    bool mergeDuplicateSwatches = true;
    bool removeUnusedDrawings = true;
    bool mergeIdenticalDrawings = true;
};

struct OptimizeReport {
    int unusedSwatches = 0;
    int mergedSwatches = 0;
    int remappedColorRefs = 0;
    int unusedDrawings = 0;
    int mergedDrawings = 0;
    int remappedCells = 0;

    bool hasChanges() const
    {
        return unusedSwatches > 0 || mergedSwatches > 0 || unusedDrawings > 0
            || mergedDrawings > 0;
    }
};

// Dry-run analysis without mutating the scene.
OptimizeReport analyzeScene(const Scene &scene, const OptimizeOptions &options = {});

// Applies the selected optimizations as a single undoable macro on `doc`.
OptimizeReport optimizeScene(Document *doc, const OptimizeOptions &options = {});

// Exact structural + pixel equality check for two drawings.
bool drawingsAreIdentical(const Drawing &a, const Drawing &b);

} // namespace wp
