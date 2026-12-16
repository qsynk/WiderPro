#pragma once

#include "core/Types.h"

#include <QImage>
#include <QPainterPath>
#include <QPointF>
#include <QRectF>
#include <QVector>

#include <array>
#include <map>

namespace wp {

// One sampled point of a stroke centreline, in drawing-local coordinates.
struct StrokePoint {
    QPointF pos;
    float pressure = 1.0f; // 0..1, already mapped through the user's pressure curve
    float tiltX = 0.0f; // degrees, -60..60
    float tiltY = 0.0f;
};

enum class StrokeType {
    Brush, // Filled variable-width outline (width follows pressure)
    Pencil, // Centreline line with caps/joins; width may follow pressure
    Invisible, // Zero-width paint boundary (Stroke / Close Gap tools); never rendered
};

struct VectorStroke {
    Uid uid = 0;
    StrokeType type = StrokeType::Brush;
    QVector<StrokePoint> points;
    ColorId color = 0;
    float width = 4.0f; // Maximum width, drawing units
    float minWidth = 0.0f; // Width at zero pressure
    bool closed = false; // Closed outline (rectangles, ellipses)
    bool smooth = true; // Curve through the points; false = straight segments (shapes)
    Qt::PenCapStyle cap = Qt::RoundCap;
    Qt::PenJoinStyle join = Qt::RoundJoin;
    float opacity = 1.0f;

    QRectF bounds() const; // Includes half the width
    bool isValid() const { return !points.isEmpty(); }
};

struct FillRegion {
    Uid uid = 0;
    QPainterPath path; // Filled area, drawing-local coordinates
    ColorId color = 0;
};

// Raster art for one art layer. The image is placed at `origin` in drawing
// coordinates; one pixel covers `scale` drawing units.
struct BitmapCanvas {
    QImage image; // Format_ARGB32_Premultiplied; null = no pixels yet
    QPointF origin;
    double scale = 1.0;

    bool isNull() const { return image.isNull(); }
    QRectF bounds() const;
    QPointF toPixel(const QPointF &local) const { return (local - origin) / scale; }
    QPointF toLocal(const QPointF &pixel) const { return pixel * scale + origin; }
    // Make sure the canvas covers `area` (drawing coordinates), growing it if needed.
    // Returns false (leaving the canvas unchanged) when growing would need an absurdly
    // large image or the allocation fails; callers must then skip painting.
    bool ensureCovers(const QRectF &area);
};

struct ArtContent {
    QVector<FillRegion> fills; // Drawn first (under the strokes)
    QVector<VectorStroke> strokes; // Drawn in order
    BitmapCanvas bitmap; // Drawn under fills and strokes

    bool isEmpty() const;
    QRectF bounds() const;
    void clear();

    VectorStroke *findStroke(Uid uid);
    FillRegion *findFill(Uid uid);
};

enum class DrawingMark {
    None,
    Key, // K
    Breakdown, // B
    InBetween, // I
};
QString drawingMarkShortName(DrawingMark mark);

// One drawing (cel) of a drawing layer, with its four art sub-layers.
struct Drawing {
    QString name;
    DrawingMark mark = DrawingMark::None;
    std::array<ArtContent, kArtLayerCount> art;
    // Content of the layer's extra sub-layers (see Layer::subLayers), by
    // sub-layer uid. Missing entry = empty.
    std::map<Uid, ArtContent> subArt;
    QPointF pivot; // Embedded pivot, drawing coordinates

    ArtContent &layer(ArtLayer a) { return art[int(a)]; }
    const ArtContent &layer(ArtLayer a) const { return art[int(a)]; }
    bool isEmpty() const;
    QRectF bounds() const;
};

} // namespace wp
