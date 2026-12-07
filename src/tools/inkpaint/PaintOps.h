#pragma once

#include "core/Document.h"

#include <QPen>
#include <QPolygonF>
#include <QString>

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
void collectBoundaries(const Drawing &d, QVector<QPainterPath> &shapes, QVector<QPolygonF> &thin);

// Vector painting. `current` is the active art layer, `local` a point in drawing coordinates.
Result paintPoint(Drawing &d, ArtLayer current, const PaletteList &palettes, const QPointF &local,
    const Params &params);
// Paints every closed zone found inside the lasso polygon (drawing coordinates).
Result paintLasso(Drawing &d, ArtLayer current, const PaletteList &palettes,
    const QPolygonF &lasso, const Params &params, int timeBudgetMs = 4000);
// Recolours the stroke under `local` (non-invisible, non-protected). True if a stroke was hit.
bool recolourStrokeAt(ArtContent &art, const PaletteList &palettes, const QPointF &local,
    double tolerance, ColorId color, bool *protectedHit = nullptr);

// Bitmap painting through a flood-fill mask. Unpaint erases the masked pixels.
Result bitmapFill(
    ArtContent &art, const QPointF &local, const Params &params, const PaletteList &palettes);
// Paints a vector shape path (drawing coordinates) into the bitmap.
void paintPathIntoBitmap(ArtContent &art, const QPainterPath &path, const QColor &color);
void strokePathIntoBitmap(
    ArtContent &art, const QPainterPath &path, const QPen &pen, const QColor &color, bool behind);

} // namespace wp::paintops
