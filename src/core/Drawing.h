#pragma once

#include "core/Pixels.h"
#include "core/Types.h"

#include <QBrush>
#include <QImage>
#include <QJsonObject>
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

// Non-destructive vector styling. Time is relative to the start of a held cel.
struct StrokeModifiers {
    int buildFrames = 0;
    double boil = 0;
    int boilStep = 2;
    double thickness = 1;
    double dash = 0;
    double gap = 0;

    double grain = 0;
    int grainStep = 2;
    double grainScale = 1;

    bool animated() const { return buildFrames > 1 || boil > 0 || grain > 0; }
    bool changesOutline() const
    {
        return buildFrames > 1 || boil > 0 || thickness != 1 || (dash > 0 && gap > 0);
    }
    bool enabled() const { return changesOutline() || grain > 0; }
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
    StrokeModifiers modifiers;

    QRectF bounds() const; // Includes half the width
    bool isValid() const { return !points.isEmpty(); }
};

// A colour ramp across one fill. The places are in the box around the path
// (0..1 each way), so the ramp follows when the fill is moved or scaled.
struct FillGradient {
    bool radial = false; // `from` is the centre and `to` lies on the rim
    QPointF from { 0, 0 }, to { 1, 0 };
    QGradientStops stops; // Empty: no gradient, the fill has one colour

    bool isNull() const { return stops.isEmpty(); }
    QBrush brush(const QRectF &box) const;
    // The same ramp given in the coordinates of the path.
    static FillGradient across(
        const QRectF &box, bool radial, const QPointF &from, const QPointF &to, QGradientStops stops);
};

struct FillRegion {
    Uid uid = 0;
    QPainterPath path; // Filled area, drawing-local coordinates
    ColorId color = 0;
    FillGradient gradient; // Instead of the colour
    // Optional editable typesetting source. The path remains the portable render fallback.
    QJsonObject textSource {};
};

// Raster art for one art layer. The image is placed at `origin` in drawing
// coordinates; one pixel covers `scale` drawing units.
struct BitmapCanvas {
    Pixels pixels; // Format_ARGB32_Premultiplied; null = no pixels yet
    QPointF origin;
    double scale = 1.0;

    // Read with image(), write through edit(), replace with setImage().
    // Ask for the size here: it never needs the pixels themselves.
    const QImage &image() const { return pixels.image(); }
    QImage &edit() { return pixels.edit(); }
    void setImage(QImage image) { pixels.set(std::move(image)); }
    qint64 key() const { return pixels.key(); } // Changes with the pixels
    // False: the picture is packed and there is no memory to unpack it.
    bool load() const { return pixels.load(); }
    bool isNull() const { return pixels.isNull(); }
    QSize size() const { return pixels.size(); }
    int width() const { return size().width(); }
    int height() const { return size().height(); }
    QRect rect() const { return QRect(QPoint(0, 0), size()); }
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

struct Drawing;
// True when `d` passes a mark filter (flip, roll, onion skin, playback).
bool drawingPassesMarkFilter(const Drawing &d, MarkFilter filter);

// A view-only camera snapshot or imported reference pinned to a drawing.
// Images are embedded so the reference survives moving the project.
struct CelReference {
    QString label;
    QImage image;
    double opacity = .35;
    bool visible = true;
};

// One drawing (cel) of a drawing layer, with its four art sub-layers.
struct Drawing {
    QString name;
    DrawingMark mark = DrawingMark::None;
    // Retake (G115): a separate flag so the original K/B/I mark stays. The
    // round counts the retakes of this drawing (1 = first retake).
    bool retake = false;
    int retakeRound = 0;
    std::array<ArtContent, kArtLayerCount> art;
    // Content of the layer's extra sub-layers (see Layer::subLayers), by
    // sub-layer uid. Missing entry = empty.
    std::map<Uid, ArtContent> subArt;
    QPointF pivot; // Embedded pivot, drawing coordinates
    QVector<CelReference> references;

    ArtContent &layer(ArtLayer a) { return art[int(a)]; }
    const ArtContent &layer(ArtLayer a) const { return art[int(a)]; }
    bool isEmpty() const;
    QRectF bounds() const;
};

inline bool drawingPassesMarkFilter(const Drawing &d, MarkFilter filter)
{
    switch (filter) {
    case MarkFilter::All:
        return true;
    case MarkFilter::Keys:
        return d.mark == DrawingMark::Key;
    case MarkFilter::KeysAndBreakdowns:
        return d.mark == DrawingMark::Key || d.mark == DrawingMark::Breakdown;
    case MarkFilter::InBetweens:
        return d.mark == DrawingMark::InBetween;
    case MarkFilter::Retakes:
        return d.retake;
    case MarkFilter::Breakdowns:
        return d.mark == DrawingMark::Breakdown;
    }
    return true;
}

} // namespace wp
