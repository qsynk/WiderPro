#pragma once

#include <QString>
#include <QtGlobal>

namespace wp {

// Stable 64-bit identifiers for layers, strokes, fills and palettes.
using Uid = quint64;
Uid newUid();

// Palette colour identifier. Art stores a ColorId instead of an RGB value, so
// editing a swatch (or swapping in a cloned palette) recolours every drawing.
using ColorId = quint64;

// The four art sub-layers of every drawing, in render order (back to front).
enum class ArtLayer : int {
    Underlay = 0,
    Colour = 1,
    Line = 2,
    Overlay = 3,
};
constexpr int kArtLayerCount = 4;

QString artLayerName(ArtLayer layer);
QString artLayerShortName(ArtLayer layer); // "U", "C", "L", "O"

enum class ArtMode {
    Vector,
    Bitmap,
};

} // namespace wp
