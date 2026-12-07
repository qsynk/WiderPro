#pragma once

#include "core/Drawing.h"

#include <QImage>
#include <QPainterPath>
#include <QVector>

namespace wp::geom {

struct FillResult {
    QPainterPath path; // Filled region, drawing coordinates (odd-even rule)
    bool ok = false;
    QString error;
};

// Finds the closed region around `seed` that is bounded by `boundaries`
// (stroke outlines and invisible strokes, drawing coordinates).
//  - gapClose: gaps in the line art up to this size (drawing units) are
//    treated as closed.
//  - The returned region is grown slightly so it tucks under the lines.
// Fails when the seed is not enclosed (the region reaches the search limits).
FillResult computeFillRegion(const QVector<QPainterPath> &boundaries,
    const QVector<QPolygonF> &thinBoundaries, const QPointF &seed, double gapClose,
    int maxResolution = 2048);

// Convenience: boundaries from the strokes of several art contents.
FillResult computeFillRegion(
    const QVector<const ArtContent *> &arts, const QPointF &seed, double gapClose);

// Pixel flood fill for bitmap art. Returns an 8-bit mask (255 = fill) the size
// of `image`. tolerance 0..255 compares premultiplied RGBA distance.
QImage floodFillMask(const QImage &image, const QPoint &seed, int tolerance);

// Traces the outlines of a binary mask (non-zero = inside) as polygons in
// mask pixel coordinates (marching squares, simplified).
QVector<QPolygonF> traceMask(const QImage &mask, double simplifyTolerance = 0.6);

} // namespace wp::geom
