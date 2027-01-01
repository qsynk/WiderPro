#pragma once

#include "core/BrushPreset.h"
#include "core/Drawing.h"

#include <QColor>
#include <QPainterPath>
#include <QString>
#include <QTransform>
#include <QVector>

#include <functional>
#include <memory>

namespace wp::agent {

// How something is drawn. Lengths are stage pixels, places are grid units.
struct Style {
    enum class Mode { Normal, Behind, Erase };

    QColor ink; // Invalid: the current colour of the document
    double width = 3;
    double thinnest = -1; // Width of a plain line at no pressure; -1: as the desktop pencil
    double opacity = 1;
    Mode mode = Mode::Normal;
    Qt::PenCapStyle cap = Qt::RoundCap;
    Qt::PenJoinStyle join = Qt::RoundJoin;
    // Shapes
    bool filled = true;
    bool evenOdd = false;
    QColor outline; // Invalid: none
    double outlineWidth = 3;
    double soft = 0; // Blurs the edge, bitmap only
    // A ramp instead of the ink: its stops, and where it runs.
    bool radial = false;
    QPointF from, to;
    QGradientStops stops;
    // Lines: a brush instead of the plain pencil. Bitmap shapes: only inside this.
    std::shared_ptr<const BrushPreset> brush;
    std::shared_ptr<const QPainterPath> clip;

    bool operator==(const Style &o) const;
};

// One thing to draw, in grid units.
struct Mark {
    enum class Kind { Line, Curve, Shape };
    Kind kind = Kind::Line;
    // Line: the pen's way. Curve: start, then two handles and the next point,
    // and so on. Shape: the points of a path, whose kinds are in `verbs`.
    QVector<QPointF> points;
    QVector<double> pressure; // 0..1 for each point of a line or curve
    QVector<quint8> verbs; // QPainterPath::ElementType
    Style style;
    int duration = 0; // Of the gesture, ms; 0: 8 ms for each sample
    QString tag;

    QPainterPath path() const; // Shapes
    void setPath(const QPainterPath &path);
    int sampleCount() const;
};

// Where marks go: one art layer of one drawing.
struct Place {
    QTransform toStage; // Grid to stage
    QTransform toLocal; // Stage to drawing
    double stageScale = 1; // Stage pixels in one drawing unit
    ArtMode mode = ArtMode::Vector;
    double pixelsPerUnit = 1; // Of a new bitmap
    bool lockAlpha = false;
};

struct Placed {
    Uid uid = 0; // 0 on bitmap art
    bool fill = false;
    QRectF bounds; // Drawing units
};

// Draws marks into art, a little at a time so that nobody has to wait for a
// large brush. Knows nothing of the document.
class Marker {
public:
    // `colour` gives the id for a colour (a swatch when one has it).
    using ColourId = std::function<ColorId(const QColor &)>;
    Marker(const Place &place, ColourId colour, const QColor &defaultInk);
    ~Marker();

    void start(ArtContent &art, const Mark &mark);
    // Works for up to about `ms`. True when the mark is finished.
    bool step(ArtContent &art, int ms);
    // Start and all steps at once.
    void draw(ArtContent &art, const Mark &mark);

    const QVector<Placed> &placed() const { return m_placed; }

private:
    struct Brush;
    void drawLine(ArtContent &art, const Mark &mark);
    void drawShape(ArtContent &art, const Mark &mark);
    // Bitmap: `paint` draws into a clear picture over `area` (drawing units),
    // which then gets the soft edge, the clip and the opacity of the style.
    void viaLayer(ArtContent &art, const Style &style, const QRectF &area,
        const std::function<void(QPainter &)> &paint);
    QVector<StrokePoint> samples(const Mark &mark) const; // Drawing units

    Place m_place;
    ColourId m_colour;
    QColor m_ink;
    QVector<Placed> m_placed;
    std::unique_ptr<Brush> m_brush; // While a brush stroke is on its way
};

} // namespace wp::agent
