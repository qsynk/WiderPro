#pragma once

#include "core/Document.h"
#include "geom/MeshWarp.h"
#include "tools/ToolSupport.h"

namespace wp::meshwarp {

// Mesh Transformation (G14) operations shared by the tool and the tests.

// Rectangle (drawing-local) the mesh covers by default: the selection's
// bounds when there is one, else the bounds of the art being edited. Null
// when there is nothing to warp.
QRectF defaultRect(const Document &doc);

// Re-applies the warp to `edit`: `edit.art()` becomes `original` warped
// through `grid` (local coordinates of the edited art): bitmaps are resampled
// (only inside the selection, if any), strokes and fills have their points
// mapped. `previewFactor` > 1 warps a bitmap downscaled by that factor
// (fast live preview). False when the result would be too large.
bool apply(DrawingEdit &edit, const ArtContent &original, const geom::MeshGrid &grid,
    geom::Sampling sampling, int previewFactor = 1);

} // namespace wp::meshwarp
