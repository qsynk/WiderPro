#pragma once

// Wrap-around (seamless tiling) canvas, roadmap G159.
//
// A layer with Layer::wrapAround treats its drawing space as a repeating tile.
// Bitmap tools paint into a copy of the bitmap that is padded with the
// neighbouring tiles (padForWrap); when the edit ends, foldToTile writes every
// changed pixel back into the tile at its position modulo the tile size, so a
// dab that crosses the right edge also appears at the left edge.

#include "core/Drawing.h"
#include "core/Layer.h"
#include "core/Scene.h"

#include <QRectF>

namespace wp::wrap {

// Tile of `layer` in drawing coordinates (centred on the origin); camera size
// unless the layer sets its own. Null when the layer does not wrap.
QRectF tileRect(const Layer &layer, const Scene &scene);

// Tile size in pixels of a bitmap with the given scale (at least 1x1).
QSize tilePixels(const QRectF &tile, double scale);

// Replaces `bc` by an image covering the tile plus `marginPx` on every side,
// holding the old content folded into the tile and repeated around it. The
// image grid is aligned with the tile. Returns false (bitmap untouched) when
// the result would be too large.
bool padForWrap(BitmapCanvas &bc, const QRectF &tile, int marginPx);

// The old content of `before` folded into one tile-sized image (source-over
// of every pixel at its position modulo the tile). Null when `before` is null.
QImage foldedTile(const BitmapCanvas &before, const QRectF &tile);

// Folds `now` back into a tile-sized bitmap. `before` is the bitmap as it was
// before the edit (may be null). Pixels of `now` that differ from the tiled
// `before` are written at their position modulo the tile; pixels inside the
// tile win over their copies in the padding. No-op if nothing changed.
void foldToTile(BitmapCanvas &now, const BitmapCanvas &before, const QRectF &tile);

} // namespace wp::wrap
