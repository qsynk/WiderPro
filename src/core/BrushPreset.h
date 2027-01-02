#pragma once

// Brush presets: what a brush is made of (tip, texture, ink, dynamics), how
// it reacts to the pen, and how it is stored (.wpbrush JSON). Shared by the
// raster brush engine (render/brush), vector strokes, the brush library and
// the brush UI. See docs/BRUSHES.md.

#include "core/Types.h"

#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointF>
#include <QString>
#include <QVector>

#include <optional>

namespace wp {

// Maps 0..1 to 0..1 through control points with a smooth curve that never
// overshoots (monotone cubic). Used for the user's pen pressure curve and
// for every brush dynamic. Linear (identity) by default.
class ResponseCurve {
public:
    ResponseCurve();
    // Points are clamped to 0..1, sorted by x; duplicate x keep the last.
    // Fewer than two points give the linear curve.
    explicit ResponseCurve(QVector<QPointF> points);

    static ResponseCurve linear() { return {}; }
    // y = x^exponent, sampled (exponent < 1 is "soft": light touches count more).
    static ResponseCurve power(double exponent, int samples = 9);

    double map(double x) const;
    const QVector<QPointF> &points() const { return m_points; }
    bool isLinear() const;

    QJsonArray toJson() const; // [[x, y], ...]
    static ResponseCurve fromJson(const QJsonArray &array);

    bool operator==(const ResponseCurve &other) const { return m_points == other.m_points; }
    bool operator!=(const ResponseCurve &other) const { return !(*this == other); }

private:
    void computeTangents();

    QVector<QPointF> m_points;
    QVector<double> m_tangents;
};

// What a brush setting can follow, per dab.
enum class PenInput {
    None,
    Pressure, // After the user's global pressure curve
    Velocity, // Pen speed, 0 = still, 1 = BrushPreset::velocityRange
    TiltAltitude, // 1 = pen upright, 0 = lying flat
    TiltDirection, // Direction the pen leans, 0..1 = 0..360 degrees
    Rotation, // Barrel rotation (art pens), 0..1 = 0..360 degrees
    StrokeDirection, // Direction of travel, 0..1 = 0..360 degrees
    Random, // A fresh random value per dab
    Fade, // 0 at the stroke start, 1 after BrushPreset::fadeLength
};
QString penInputName(PenInput input); // Translated, for the UI
QString penInputKey(PenInput input); // Stable, for files
PenInput penInputFromKey(const QString &key);

// Pen state of one dab, every value normalised to 0..1.
struct PenState {
    double pressure = 1.0;
    double velocity = 0.0;
    double tiltAltitude = 1.0;
    double tiltDirection = 0.0;
    double rotation = 0.0;
    double strokeDirection = 0.0;
    double random = 0.0;
    double fade = 1.0;

    double value(PenInput input) const;

    // Tilt (degrees, -60..60 per axis, as from QTabletEvent) to altitude and direction.
    static double altitudeFromTilt(double tiltX, double tiltY);
    static double directionFromTilt(double tiltX, double tiltY);
};

// One pen sample, in drawing-local units (the coordinates of the art).
struct PenSample {
    QPointF pos;
    double pressure = 1.0; // 0..1, after the user's global pressure curve
    double tiltX = 0.0; // Degrees, as from QTabletEvent (-60..60)
    double tiltY = 0.0;
    double rotation = 0.0; // Pen barrel rotation, degrees
    qint64 timeMs = 0; // For speed (0 for all samples: speed stays 0)
};

// How one brush setting follows pen input:
//   factor = minimum + (1 - minimum) * curve(input),   1 when input is None.
struct BrushDynamic {
    PenInput input = PenInput::None;
    ResponseCurve curve;
    double minimum = 0.0;

    bool enabled() const { return input != PenInput::None; }
    double factor(const PenState &pen) const;

    QJsonObject toJson() const;
    static BrushDynamic fromJson(const QJsonObject &o);
    bool operator==(const BrushDynamic &o) const
    {
        return input == o.input && curve == o.curve && minimum == o.minimum;
    }
};

struct BrushTip {
    enum class Shape { Round, Image };
    Shape shape = Shape::Round;
    double hardness = 0.8; // Round: 0 = soft airbrush edge, 1 = hard edge
    double roundness = 1.0; // 0.05..1: squashes the tip (flat brushes, calligraphy)
    double angle = 0.0; // Degrees, counter-clockwise
    QImage image; // Image tips: Format_Grayscale8, white = paint
    // The tip turns with the stroke direction, the pen's lean or its barrel.
    PenInput angleInput = PenInput::None;
    double angleJitter = 0.0; // Degrees of random turn per dab (0..180)
    BrushDynamic roundnessDynamic; // E.g. tilt altitude: a pencil on its side

    // Image tips: further shapes besides `image`, and which one a stamp takes
    // (leaves, bushes: every stamp another one).
    enum class Pick { Random, InOrder, Pressure };
    QVector<QImage> moreImages;
    Pick pick = Pick::Random;
    bool flipXByChance = false; // Each stamp mirrored or not
    bool flipYByChance = false;
    // The picture runs on without a break along the stroke (lace, chain, rope):
    // its width lies along the line, its height across it.
    bool ribbon = false;

    static constexpr int kMaxImages = 16;
    int imageCount() const { return image.isNull() ? 0 : 1 + int(moreImages.size()); }
};

// Paper grain: a tile in canvas space, so repeated strokes rub into the same
// tooth like graphite or chalk on paper.
struct BrushTexture {
    QImage image; // Format_Grayscale8 tile, white = paint passes
    double scale = 1.0; // Tile pixels per canvas pixel
    double strength = 1.0; // 0..1: how much the grain holds paint back
    bool invert = false;
    BrushDynamic strengthDynamic; // E.g. pressure: pressing hard fills the grain
    // How the grain holds paint back: a share of it (Multiply), its depth taken
    // off the paint (Subtract), or all or nothing (Hard).
    enum class Mode { Multiply, Subtract, Hard };
    Mode mode = Mode::Multiply;
    double contrast = 0.0; // -1 flat .. 1 black and white
    bool moving = false; // The grain travels with the stroke, not fixed to the page

    bool isNull() const { return image.isNull(); }
};

enum class BrushBlend {
    Normal,
    Behind, // Paints under the existing pixels
    Erase, // Removes paint (eraser presets)
    Smudge, // Drags the colour under the tip (finger tip, blenders)
    Blur, // Softens what is under the tip
};
QString brushBlendKey(BrushBlend blend);
BrushBlend brushBlendFromKey(const QString &key);

// Built-in group ids (sub-tool groups in the UI). Presets may use others.
namespace brushgroup {
    inline constexpr const char *Pen = "pen";
    inline constexpr const char *Pencil = "pencil";
    inline constexpr const char *Ink = "ink"; // Markers, brush pens
    inline constexpr const char *Paint = "paint"; // Oil, gouache, thick paint
    inline constexpr const char *Watercolor = "watercolor";
    inline constexpr const char *Airbrush = "airbrush";
    inline constexpr const char *Blend = "blend";
    inline constexpr const char *Eraser = "eraser";
    inline constexpr const char *Decoration = "decoration";
} // namespace brushgroup

enum class InkMixMode { Running, Blend, Smear };

struct BrushPreset {
    QString id; // Stable and unique ("builtin.g-pen", or a UUID for user presets)
    QString name;
    QString group = QString::fromLatin1(brushgroup::Pen);
    bool builtin = false;

    // Tip and size
    BrushTip tip;
    double size = 8.0; // Stage pixels at full size
    BrushDynamic sizeDynamic; // Default: pressure, minimum 0.15
    double spacing = 0.12; // Distance between dabs, fraction of the current size
    double scatter = 0.0; // Random offset of each dab, fraction of the size
    BrushDynamic scatterDynamic;
    bool scatterAlong = false; // Also along the stroke, not only across it
    BrushDynamic spacingDynamic;
    int count = 1; // Stamps at every step
    double countJitter = 0.0; // 0..1: by chance fewer
    BrushDynamic countDynamic;
    double sizeJitter = 0.0; // 0..1: by chance smaller, each stamp for itself
    double opacityJitter = 0.0; // 0..1: by chance fainter

    // A second colour of the brush's own, mixed into the chosen one.
    QRgb secondColor = 0xffffffffu;
    double secondMix = 0.0; // 0..1, for every stamp
    double secondJitter = 0.0; // 0..1, up to this much more by chance
    BrushDynamic secondDynamic; // Scales secondMix

    // Whether stamps of one stroke can differ in colour.
    bool variesColour() const
    {
        return hueJitter > 0 || saturationJitter > 0 || valueJitter > 0 || secondMix > 0
            || secondJitter > 0;
    }

    // Ink
    double opacity = 1.0; // Ceiling of the whole stroke: overlapping dabs never exceed it
    BrushDynamic opacityDynamic;
    double flow = 1.0; // Coverage of each dab (build-up inside a stroke)
    BrushDynamic flowDynamic;
    BrushBlend blend = BrushBlend::Normal;
    // How stamps of one stroke build on each other. Glaze: up to the opacity
    // and no further, slowly. Strong glaze: there at once. Build up: crossing
    // its own line makes it darker.
    enum class Build { Glaze, StrongGlaze, BuildUp };
    Build build = Build::Glaze;
    // Darker rim where the paint of a stroke ends, as water leaves it (0..1),
    // and how wide in stage pixels.
    double wetEdge = 0.0;
    double wetEdgeWidth = 6.0;
    double mixing = 0.0; // Smudge/paint: colour picked up from the canvas, 0..1
    InkMixMode inkMix = InkMixMode::Running;
    double paintAmount = 0; // Fresh pigment replenishing the loaded colour per dab
    double paintDensity = 1; // Fraction of normal opacity deposited while mixing
    bool perceptualMix = false;
    double hueJitter = 0.0; // Per dab, fraction of the colour wheel (0..0.5)
    double saturationJitter = 0.0; // 0..1
    double valueJitter = 0.0; // 0..1

    // Texture
    BrushTexture texture;

    // Stroke shape
    double taperStart = 0.0; // Stage pixels over which the stroke starts thin
    double taperEnd = 0.0; // Stage pixels over which it ends thin (vector strokes)
    double velocityRange = 2500.0; // Stage pixels per second that count as full speed
    double fadeLength = 300.0; // Stage pixels for the Fade input

    // Correction
    int stabilizerMode = 1; // Stabilizer::Mode
    double stabilizerAmount = 0.25;
    bool stabilizerCatchUp = true; // The line ends where the pen ends
    double smoothing = 0.3; // Post-stroke smoothing of vector strokes
    bool antialias = true;

    // A preset with the defaults of a plain pressure-sensitive round pen.
    static BrushPreset defaultPen();

    QJsonObject toJson() const; // Images embedded as base64 PNG
    static std::optional<BrushPreset> fromJson(const QJsonObject &o, QString *error = nullptr);
    // A copy with a new unique id that is not built-in.
    BrushPreset duplicate(const QString &newName) const;
};

// The values of one dab, from a preset and the pen state.
struct BrushDab {
    QPointF pos; // Same units as the input position
    double size = 1.0; // Diameter, stage pixels
    double opacity = 1.0; // Stroke ceiling for this dab, 0..1
    double flow = 1.0; // 0..1
    double angle = 0.0; // Degrees
    double roundness = 1.0;
    double textureStrength = 0.0; // 0..1
};

// `distance` is the stroke length so far in stage pixels (for tapers).
BrushDab evaluateDab(const BrushPreset &preset, const PenState &pen, const QPointF &pos,
    double distance);

} // namespace wp
