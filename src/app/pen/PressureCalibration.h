#pragma once

// Pen pressure helpers that need no GUI: presets, fitting a curve to the
// pressures a user actually produces ("Adjust by drawing"), blending curves,
// and the tablet-event to ToolEvent mapping. Tested in tests/tst_pen_input.cpp.

#include "core/BrushPreset.h"

#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVector>

namespace wp {

// ---- Presets ----------------------------------------------------------------
enum class PressurePreset { Soft = 0, Linear = 1, Firm = 2 };
constexpr int kPressurePresetCount = 3;

ResponseCurve pressurePresetCurve(PressurePreset preset);
QString pressurePresetName(PressurePreset preset); // Translated
QStringList pressurePresetNames(); // Soft, Linear, Firm (translated)
// Index of the preset the curve equals, or -1 for a custom curve.
int pressurePresetIndex(const ResponseCurve &curve);
// Translated name of the preset, or "Custom".
QString pressureCurveName(const ResponseCurve &curve);

// Samples the cubic Bezier (0,0) c1 c2 (1,1) used by older versions into a
// ResponseCurve (settings migration, presets).
ResponseCurve pressureCurveFromBezier(const QPointF &c1, const QPointF &c2, int samples = 9);

// ---- Fitting ----------------------------------------------------------------
struct PressureFitOptions {
    double lightPercentile = 0.05;
    double typicalPercentile = 0.50;
    double heavyPercentile = 0.95;
    double lightTarget = 0.08; // Mapped value of the light pressure
    double typicalTarget = 0.50;
    double heavyTarget = 1.0;
    int minSamples = 24; // Fewer samples than this are not trusted
    double minSpread = 0.06; // Heavy - light below this means "constant pressure"
};

struct PressureFitResult {
    enum class Status { Ok, TooFewSamples, ConstantPressure };
    Status status = Status::TooFewSamples;
    ResponseCurve curve; // Linear unless Ok
    double light = 0, typical = 0, heavy = 0; // The measured raw percentiles
    int sampleCount = 0; // Usable samples
    bool ok() const { return status == Status::Ok; }
};

// Drops NaN/inf, clamps to 0..1 and drops zero pressure (hovering, not drawing).
QVector<double> sanitizePressureSamples(const QVector<double> &raw);
// Removes the first/last `trim` samples of one stroke (pen landing and lifting
// give unrepresentative pressures). Empty when nothing is left.
QVector<double> trimStrokeSamples(const QVector<double> &stroke, int trim = 3);
// Normalised histogram (bin counts as a share of the largest bin is up to the
// painter; these are plain counts) over 0..1.
QVector<double> pressureHistogram(const QVector<double> &samples, int bins = 32);
// Linear-interpolated percentile of unsorted samples; p in 0..1; 0 when empty.
double pressurePercentile(QVector<double> samples, double p);

// Fits a monotone curve through (0,0), light->lightTarget, typical->typicalTarget,
// heavy->heavyTarget and flat (1) after the heavy point.
PressureFitResult fitPressureCurve(
    const QVector<double> &samples, const PressureFitOptions &options = {});

// strength 0 = previous, 1 = fitted, in between a monotone mix of both.
ResponseCurve blendResponseCurves(
    const ResponseCurve &previous, const ResponseCurve &fitted, double strength);

} // namespace wp
