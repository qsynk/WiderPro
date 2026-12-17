#pragma once

// Render-cost profiler per layer and effect (G198). Measures full-frame render
// time, per-layer base rendering time, per-effect timing, complexity counts,
// and whether each layer blocks parallel band rendering.

#include "core/Layer.h"
#include "core/Scene.h"

#include <QString>
#include <QVector>

namespace wp {

struct EffectProfile {
    int effectIndex = 0;
    LayerEffect::Type type = LayerEffect::Type::Blur;
    QString name;
    double ms = 0.0;
    bool sceneDriven = false; // MatteTone / ColourOverride (measured via layer diff)
};

struct LayerProfile {
    Uid layerUid = 0;
    QString name;
    LayerType type = LayerType::Drawing;
    double baseMs = 0.0;
    double effectsMs = 0.0;
    double totalMs = 0.0;
    double sharePercent = 0.0;
    int strokes = 0;
    int fills = 0;
    qint64 bitmapPixels = 0;
    bool blocksParallelBands = false;
    QVector<EffectProfile> effects;
};

struct FrameProfile {
    int frame = 0;
    int width = 0;
    int height = 0;
    double scale = 1.0;
    bool canRenderInBands = true;
    double fullFrameMs = 0.0;
    double sumLayerMs = 0.0;
    QVector<LayerProfile> layers; // Sorted descending by totalMs
};

// Profiles the current frame at `scale` (0.125..1.0 of scene output size).
FrameProfile profileFrame(const Scene &scene, int frame, double scale = 0.5);

// Formats a human-readable plain-text summary suitable for clipboard copying.
QString formatProfileReport(const FrameProfile &profile);

} // namespace wp
