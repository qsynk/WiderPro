#pragma once

// Picking untinted fill colours from active onion-skinned drawings (G141).
//
// Follows the exact frame, hold-skipping, mark-filter, cel-playback, opacity,
// layer-scope and registered-transform rules of Renderer::drawOnionSkins, but
// returns the source drawing's original palette swatch / pixel colour rather
// than the translucent wash or key-colour tint shown on screen.

#include "core/Document.h"

#include <QColor>
#include <QPointF>
#include <QString>
#include <QVector>

namespace wp::onionskin {

struct SkinTarget {
    Uid layerUid = 0;
    int frame = 0; // Timeline frame where this skin appears
    int sourceFrame = 0; // Layer::sourceFrame(frame)
    int distance = 1; // 1 = nearest
    bool before = true; // Previous vs next
    QString drawingName;
};

struct Sample {
    bool valid = false;
    ColorId id = 0; // Non-zero when matched to a palette swatch
    QColor color; // Original untinted colour (opaque RGB + alpha)
    bool fromFill = false; // True when sampled from a vector fill or painted bitmap
    bool fromCut = false; // True when sampled from previousCut / nextCut
    Uid layerUid = 0;
    int frame = -1; // Timeline frame of the sampled onion skin (-1 for adjacent cut)
    QString drawingName;
};

// Collects the onion-skinned frames visible for `layer` at `frame`, sorted
// nearest first (previous before next on equal distance), matching
// Renderer::drawOnionSkins (byDrawings, markFilter, sourceFrame, per-offset opacity).
QVector<SkinTarget> visibleSkins(
    const Layer &layer, int frame, const OnionSkinSettings &settings);

// Samples the original fill colour under `stage` from the active onion skins.
// - `allLayersOverride`: when true, searches all visible drawing layers even if
//   `onionSkin().allLayers` is false (e.g. Dropper "All layers" / Paint "Refer to all").
// - `includeStrokes`: when true, falls back to hitting vector strokes on the
//   onion-skinned drawing if no fill or bitmap paint was found at `stage`.
Sample sampleFillColor(const Document &doc, const QPointF &stage, bool allLayersOverride = false,
    double viewScale = 1.0, bool includeStrokes = false);

} // namespace wp::onionskin
