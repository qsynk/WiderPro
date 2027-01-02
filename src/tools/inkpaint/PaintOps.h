#pragma once

#include "core/Document.h"
#include "tools/inkpaint/ColourFill.h"

#include <QPen>
#include <QPolygonF>
#include <QString>
#include <QVector>

#include <atomic>

namespace wp::paintops {

enum class PaintMode {
    Paint, // Recolour the fill under the cursor or create one
    PaintUnpainted, // Only create fills where there is none
    Repaint, // Only recolour existing fills
    Unpaint, // Remove fills
};

struct Params {
    PaintMode mode = PaintMode::Paint;
    ColorId color = 0;
    double gapClose = 0.0; // Drawing units
    int tolerance = 24; // Bitmap flood fill tolerance (0..255)
    int maxResolution = 2048;
    // Area scaling: grows (+) or shrinks (-) a vector fill (drawing units) or a
    // bitmap fill (bitmap pixels) so it tucks under, or stays off, the lines.
    double areaScale = 0.0;
    int bitmapAreaScale = 0;
    // Bitmap: also fill transparent gaps narrower than this many pixels (0 = off).
    int narrowPx = 0;
    // Boundaries from other layers (drawing coordinates), added to or, with
    // ownBoundaries off, used instead of the drawing's own Line and Colour strokes.
    const QVector<QPainterPath> *extraShapes = nullptr;
    const QVector<QPolygonF> *extraThin = nullptr;
    bool ownBoundaries = true;
    // Set from another thread to stop a long lasso early.
    const std::atomic<bool> *cancel = nullptr;
    RegionOptions region;
    QTransform toStage;
    QPolygonF frame;
};

struct Result {
    int created = 0;
    int recoloured = 0;
    int removed = 0;
    int protectedSkipped = 0;
    QString error; // Set when nothing could be done: why
    int changes() const { return created + recoloured + removed; }
};

// Layer that receives new fills when painting while `current` is the active art layer.
ArtLayer fillTargetLayer(ArtLayer current);

// Strokes of the Line and Colour art (invisible strokes included) as fill boundaries.
// With a sub-layer (`subLayer` != 0) the strokes of that sub-layer's own art are added.
void collectBoundaries(const Drawing &d, QVector<QPainterPath> &shapes, QVector<QPolygonF> &thin,
    Uid subLayer = 0);

// Vector painting. `current` is the active art layer, `local` a point in drawing coordinates.
// With `subLayer` != 0 the fills are read from and written to that sub-layer's art, and the
// fill boundaries are the Line/Colour strokes plus the sub-layer's own strokes.
Result paintPoint(Drawing &d, ArtLayer current, const PaletteList &palettes, const QPointF &local,
    const Params &params, Uid subLayer = 0);
// Paints every closed zone found inside the lasso polygon (drawing coordinates).
Result paintLasso(Drawing &d, ArtLayer current, const PaletteList &palettes,
    const QPolygonF &lasso, const Params &params, Uid subLayer = 0);
// Grows (+) or shrinks (-) a fill region by `amount` drawing units.
QPainterPath scaleRegionPath(const QPainterPath &path, double amount);
// Recolours the stroke under `local` (non-invisible, non-protected). True if a stroke was hit.
bool recolourStrokeAt(ArtContent &art, const PaletteList &palettes, const QPointF &local,
    double tolerance, ColorId color, bool *protectedHit = nullptr);

// Bitmap painting through a flood-fill mask. Unpaint erases the masked pixels.
Result bitmapFill(
    ArtContent &art, const QPointF &local, const Params &params, const PaletteList &palettes);
// Paints a vector shape path (drawing coordinates) into the bitmap.
// `erase` removes the shape instead (a brush on a reveal-all mask: DrawingEdit::maskInvertsPaint()).
void paintPathIntoBitmap(
    ArtContent &art, const QPainterPath &path, const QColor &color, bool erase = false);
void strokePathIntoBitmap(
    ArtContent &art, const QPainterPath &path, const QPen &pen, const QColor &color, bool behind, bool erase = false);

} // namespace wp::paintops
