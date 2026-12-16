#pragma once

#include "core/Layer.h"
#include "core/Palette.h"

#include <QHash>
#include <QImage>

namespace wp {

// Per-layer remap of palette colours applied while drawing (Harmony "Colour
// Override"): the cels are not edited. Vector strokes and fills are remapped
// by ColorId; bitmap pixels whose colour matches the source swatch (within
// `tolerance` per channel) take the target colour, keeping their alpha.
struct ColorOverrideMap {
    struct Target {
        ColorId toId = 0; // Draw with this swatch (also gradients), or
        QColor color; // this fixed colour when toId is 0
    };
    struct BitmapPair {
        QRgb from = 0; // Straight colour
        QColor to; // Straight colour, alpha scales the pixel's alpha
    };
    QHash<ColorId, Target> byId;
    QVector<BitmapPair> bitmap;
    int tolerance = 0;

    bool isEmpty() const { return byId.isEmpty(); }

    // The map of the enabled ColourOverride effects of `layer` (later effects
    // override earlier ones), empty when there are none.
    static ColorOverrideMap of(const Layer &layer, const PaletteList &palettes);

    // Adds one ColourOverride effect (ignored when disabled or another type).
    void addEffect(const LayerEffect &e, const PaletteList &palettes);

    // Copy of `image` (premultiplied ARGB) with the bitmap pairs applied.
    QImage remapBitmap(const QImage &image) const;
    bool remapsBitmaps() const { return !bitmap.isEmpty(); }
};

} // namespace wp
