#pragma once

#include "core/Drawing.h"
#include "core/Palette.h"

#include <QColor>
#include <QPainterPath>

namespace wp::eraseops {

// What the selective eraser may touch.
struct Filter {
    enum Only {
        All = 0, // Every colour, lines and areas
        CurrentColour = 1, // Strokes/fills of `color`; bitmap pixels close to `colour`
        LinesOnly = 2, // Strokes only (vector)
        AreasOnly = 3, // Fills only (vector)
    };
    int only = All;
    ColorId color = 0; // Vector: the colour id to match
    QColor colour; // Bitmap: the colour to match
    int tolerance = 40; // Bitmap: largest per-channel difference (0..255)

    bool acceptsStroke(const VectorStroke &s) const;
    bool acceptsFill(const FillRegion &f) const;
    // `premultiplied` is a QImage::Format_ARGB32_Premultiplied pixel.
    bool acceptsPixel(QRgb premultiplied) const;
};

// Removes the parts of the art inside `area` (drawing-local) that pass the
// filter. Protected colours and hidden invisible strokes are never touched.
bool eraseVectorArea(ArtContent &art, const QPainterPath &area, const Filter &filter,
    const PaletteList &palettes, bool showInvisible);

// Removes every whole stroke that `area` would cut.
bool eraseWholeStrokes(ArtContent &art, const QPainterPath &area, const Filter &filter,
    const PaletteList &palettes, bool showInvisible);

// Soft round dab on the bitmap that only affects pixels passing the filter.
bool eraseBitmapDab(BitmapCanvas &bm, const QPointF &localCentre, double localRadius,
    double hardness, const Filter &filter);
// Erases all matching pixels inside `area` (drawing-local).
bool eraseBitmapArea(BitmapCanvas &bm, const QPainterPath &area, const Filter &filter);

// Segment eraser: removes the part of the stroke nearest to `local` that lies
// between two intersections (with other strokes, itself, or its ends). Returns
// true when something was removed. `tolerance` is the pick distance in
// drawing units.
bool eraseSegment(ArtContent &art, const QPointF &local, double tolerance, const Filter &filter,
    const PaletteList &palettes, bool showInvisible);

} // namespace wp::eraseops
