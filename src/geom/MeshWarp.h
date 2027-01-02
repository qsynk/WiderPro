#pragma once

#include "core/Drawing.h"

#include <QPointF>
#include <QRectF>
#include <QVector>

#include <functional>

namespace wp::geom {

// A control mesh for the Mesh Transformation tool (G14): `rect` is split into
// cols x rows cells; `points` ((cols+1) * (rows+1), row-major) are the dragged
// positions of the grid points. Every cell maps its original rectangle onto
// the quad of its four moved corners with a bilinear patch, so the warp is
// continuous across cells. Coordinates are the drawing's local ones.
struct MeshGrid {
    QRectF rect;
    int cols = 4;
    int rows = 4;
    QVector<QPointF> points;
    // Dense whole-cel meshes split each cell on its top-left to bottom-right
    // diagonal. The selection tool keeps its bilinear patches by default.
    bool triangles = false;

    static MeshGrid regular(const QRectF &rect, int cols, int rows);
    bool isValid() const;
    QPointF original(int c, int r) const;
    const QPointF &at(int c, int r) const { return points[r * (cols + 1) + c]; }
    QPointF &at(int c, int r) { return points[r * (cols + 1) + c]; }
    bool isIdentity() const;
    // Forward map of a point of the source art; points outside `rect` stay.
    QPointF map(const QPointF &p) const;
    // Bounds of every moved cell.
    QRectF warpedBounds() const;
};

enum class Sampling { Bilinear, Bicubic };

// Warps the bitmap through the mesh: pixels of `src` whose centre lies inside
// `grid.rect` are lifted (weighted by `coverage`, a 0..1 function of a local
// point, e.g. a selection), moved cell by cell and drawn over the rest. The
// canvas grows to hold the result (null result and false when it would be
// absurdly large). The pixel grid (scale and phase) is kept.
bool warpBitmap(const BitmapCanvas &src, const MeshGrid &grid, Sampling sampling, BitmapCanvas &out,
    const std::function<double(const QPointF &)> &coverage = {}, const QRectF &clip = {});

// Maps stroke points and fill paths of `art` through the mesh (stroke widths
// are kept; long fill segments are subdivided so they bend with the mesh).
void warpVector(ArtContent &art, const MeshGrid &grid);

} // namespace wp::geom
