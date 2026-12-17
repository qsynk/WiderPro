#pragma once

// Scan clean-up (roadmap G120, G121, G122): peg-hole autocentering, raster line
// clean-up and colour line separation for scanned drawings. The pixel
// functions are pure; the document operations run over the current drawing or
// a cell range through the fill machinery (worker thread, one undo step).

#include "core/Document.h"
#include "tools/inkpaint/FillOps.h"

#include <QColor>
#include <QImage>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QTransform>
#include <QVariantMap>
#include <QVector>

#include <functional>
#include <optional>

namespace wp::scan {

// What a scan operation over drawings did.
struct ScanReport {
    bool applied = false; // An undo step was recorded
    int done = 0; // Drawings changed
    int skipped = 0; // Drawings that could not be processed
    QStringList skippedNames;
    int primary = 0; // Operation specific count (colour pixels, ...)
    QString message;
};
using DoneFn = std::function<void(const ScanReport &)>;

// ---- G120 Peg holes ------------------------------------------------------------------

enum class PegLayout { ThreeHole, TwoHole };
enum class PegShape { Round, Acme }; // Acme holes are slots (wider than tall)
enum class PegEdge { Top, Bottom };
enum class HoleLook { Dark, Transparent, Light }; // How a hole shows in the scan

struct PegOptions {
    PegLayout layout = PegLayout::ThreeHole;
    PegShape shape = PegShape::Round;
    PegEdge edge = PegEdge::Top;
    HoleLook look = HoleLook::Dark;
    double bandFraction = 0.25; // Share of the image height searched at the edge
    int minSize = 10; // Hole width and height range, pixels
    int maxSize = 160;
    int darkThreshold = 90; // Luminance below which a pixel is dark
};

struct PegDetection {
    bool found = false;
    QVector<QPointF> holes; // Pixel coordinates, left to right
    QPointF centre; // Middle between the outer holes
    double angleDeg = 0; // Tilt of the hole line (positive = right side lower)
    QString error;
};
PegDetection detectPegHoles(const QImage &image, const PegOptions &options);

// Pixel-space transform that moves the holes' centre to `reference` and turns
// the hole line to `referenceAngle`.
QTransform pegAlignTransform(
    const PegDetection &d, const QPointF &reference, double referenceAngle = 0.0);

// A copy of `image` with the detected holes (or the search band) marked.
QImage pegPreview(const QImage &image, const PegOptions &options, const PegDetection &detection,
    const std::optional<QPointF> &referencePx = {});

struct PegAlignOptions {
    PegOptions peg;
    QPointF reference; // Drawing coordinates the hole centre moves to
    double referenceAngle = 0.0;
};
// The holes of the current drawing, as reference for a batch.
std::optional<PegDetection> detectCurrent(const Document &doc, const PegOptions &options);
// Drawing coordinates of the detection's centre in the current drawing.
std::optional<QPointF> currentCentreLocal(const Document &doc, const PegOptions &options);
// Aligns every target drawing's art so its holes land on the reference.
ScanReport alignPegHoles(Document &doc, fillops::ApplyTo to, const PegAlignOptions &options);
bool alignPegHolesAsync(
    Document &doc, fillops::ApplyTo to, const PegAlignOptions &options, const DoneFn &done);

// ---- G121 Scan line clean-up ---------------------------------------------------------

struct CleanOptions {
    bool removePaper = true; // Paper becomes transparent
    int blackPoint = 40; // Luminance at or below is fully opaque
    int whitePoint = 225; // Luminance at or above is paper
    int darkness = 0; // -100..100: darker lines (+) or lighter (-)
    int sharpen = 0; // Unsharp amount, percent (0 = off)
    int sharpenRadius = 1; // Pixels
    int despeckle = 0; // Remove specks up to this size (0 = off)
    bool binarise = false;
    int threshold = 128; // Alpha threshold of the binarisation
    int softness = 24; // Anti-aliasing kept around the threshold (0 = hard edge)
    bool keepColour = false; // Else the lines are drawn in lineColour
    QColor lineColour = Qt::black;
    bool toLineArt = true; // Output to the Line art layer (else back to the source layer)
};
QImage cleanScan(const QImage &source, const CleanOptions &options);
QVariantMap cleanOptionsToMap(const CleanOptions &o);
CleanOptions cleanOptionsFromMap(const QVariantMap &m);
// Presets, saved in the application settings.
QStringList cleanPresetNames();
bool saveCleanPreset(const QString &name, const CleanOptions &o);
std::optional<CleanOptions> loadCleanPreset(const QString &name);
void deleteCleanPreset(const QString &name);

ScanReport cleanScans(Document &doc, fillops::ApplyTo to, const CleanOptions &options);
bool cleanScansAsync(
    Document &doc, fillops::ApplyTo to, const CleanOptions &options, const DoneFn &done);

// ---- G122 Colour line separation -----------------------------------------------------

struct HueRule {
    bool enabled = true;
    int hue = 0; // Degrees, 0..359
    int tolerance = 30; // Degrees either side
};
struct SeparateOptions {
    HueRule red { true, 0, 30 };
    HueRule blue { true, 225, 30 };
    HueRule green { true, 120, 30 };
    int minSaturation = 70; // 0..255: less saturated pixels are black/grey lines
    int whitePoint = 235; // Paper level
    bool keepOther = true; // Unmatched colours go to the line art as grey (else dropped)
};
enum class LineClass { None = 0, Red = 1, Blue = 2, Green = 3, Line = 4 };
// Classifies one unpremultiplied pixel and gives its line strength (0..255).
LineClass classifyLinePixel(QRgb rgb, const SeparateOptions &o, int *strength);
struct SeparatedImages {
    QImage line; // Black/grey line art (premultiplied ARGB)
    QImage trace; // Coloured lines in the trace colours
    int colourPixels = 0;
    int linePixels = 0;
};
SeparatedImages separateColourLines(
    const QImage &source, const SeparateOptions &o, const QColor traceColours[3]);

// Separates the lines of every target drawing: the coloured ones into the
// Colour Trace sub-layer (created on demand), the black and grey ones into the
// Line art layer. One undo step.
ScanReport separateColourLinesInDocument(
    Document &doc, fillops::ApplyTo to, const SeparateOptions &options);
bool separateColourLinesAsync(
    Document &doc, fillops::ApplyTo to, const SeparateOptions &options, const DoneFn &done);

} // namespace wp::scan
