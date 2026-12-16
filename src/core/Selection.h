#pragma once

#include <QImage>
#include <QPainterPath>
#include <QPointF>
#include <QRectF>
#include <QTransform>

namespace wp {

struct BitmapCanvas;

// A raster selection area (Clip Studio's "selection area") in STAGE
// coordinates. `alpha` is Format_Alpha8 (255 = selected, soft edges in
// between); pixel (x, y) covers the stage rectangle starting at
// origin + (x, y) * scale and `scale` stage units wide.
//
// Operations return masks cropped to their selected pixels; a mask with no
// selected pixel is the null (empty) mask, so isEmpty() is a cheap check.
struct SelectionMask {
    enum class Op {
        Replace,
        Add, // Union (larger value of the two)
        Subtract, // this * (1 - other)
        Intersect, // Smaller value of the two
    };

    QImage alpha;
    QPointF origin;
    double scale = 1.0;
    // Everything outside `alpha`'s rectangle is selected (Select All and
    // Invert Selection cover the whole stage, not only the camera). Grow,
    // Shrink and Feather work on the finite image and drop the flag.
    bool outsideSelected = false;

    bool isEmpty() const { return alpha.isNull(); }
    // Stage rectangle of the selected (non-zero) pixels; null when empty.
    QRectF bounds() const;
    // Selected fraction (0..1) of the pixel under a stage point.
    double coverageAt(const QPointF &stagePos) const;
    // The same, 0..255.
    int valueAt(const QPointF &stagePos) const;
    // Edge of the selected area (alpha >= 128) as closed paths in stage
    // coordinates (odd-even fill), for marching ants.
    QPainterPath outline() const;

    // The area covered by `stagePath`, one pixel per `pixelSize` stage units.
    static SelectionMask fromPath(
        const QPainterPath &stagePath, bool antialias = true, double pixelSize = 1.0);
    // Any image whose alpha channel is the selection.
    static SelectionMask fromImage(const QImage &image, const QPointF &origin, double scale = 1.0);

    // Combines `other` into this mask on this mask's pixel grid.
    SelectionMask combine(const SelectionMask &other, Op op) const;
    // Round growth / shrinkage by `px` mask pixels (disc of radius px).
    // Shrinking also pulls the selection in from the image border.
    // `square`: a square of half side px instead of a disc (sharp corners).
    SelectionMask grown(int px, bool square = false) const;
    SelectionMask shrunk(int px) const;
    // Soft edge: Gaussian blur of the alpha (sigma = radius / 2, support
    // `radius` pixels each way); the selection spreads outward.
    SelectionMask feathered(double radius) const;
    // Everything inside `area` (stage) that is not selected.
    SelectionMask inverted(const QRectF &area) const;
    // The complement over the whole plane: `alpha` is computed over `area`
    // and the outside flips. Never empty.
    SelectionMask invertedAll(const QRectF &area) const;
    // Cropped to the non-zero pixels (the null mask when there are none).
    SelectionMask trimmed() const;
};

// Clips an edit of a bitmap to a selection: each pixel of `now` becomes
// was + (now - was) * coverage, where `was` is the bitmap before the edit
// (null = transparent) and the coverage is read at the pixel centre mapped
// through `localToStage`. Pixels that did not change are left alone.
void clipBitmapToSelection(BitmapCanvas &now, const BitmapCanvas *was, const SelectionMask &selection,
    const QTransform &localToStage);

} // namespace wp
