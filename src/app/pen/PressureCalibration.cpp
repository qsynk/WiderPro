#include "app/pen/PressureCalibration.h"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {
double bez(double p1, double p2, double t)
{
    const double u = 1 - t;
    return 3 * u * u * t * p1 + 3 * u * t * t * p2 + t * t * t;
}

// y of the Bezier at input x.
double bezierMap(const QPointF &c1, const QPointF &c2, double raw)
{
    raw = std::clamp(raw, 0.0, 1.0);
    const double x1 = std::clamp(c1.x(), 0.0, 1.0), x2 = std::clamp(c2.x(), 0.0, 1.0);
    double lo = 0, hi = 1, t = raw;
    for (int i = 0; i < 40; ++i) {
        const double x = bez(x1, x2, t);
        if (std::abs(x - raw) < 1e-7)
            break;
        (x < raw ? lo : hi) = t;
        t = (lo + hi) / 2;
    }
    return std::clamp(bez(c1.y(), c2.y(), t), 0.0, 1.0);
}
} // namespace

ResponseCurve pressureCurveFromBezier(const QPointF &c1, const QPointF &c2, int samples)
{
    samples = std::max(samples, 2);
    QVector<QPointF> pts;
    for (int i = 0; i < samples; ++i) {
        const double x = double(i) / (samples - 1);
        pts.push_back({ x, bezierMap(c1, c2, x) });
    }
    // Monotone by construction up to rounding; the curve class tolerates it.
    ResponseCurve curve(pts);
    return curve.isLinear() ? ResponseCurve::linear() : curve;
}

ResponseCurve pressurePresetCurve(PressurePreset preset)
{
    switch (preset) {
    case PressurePreset::Soft: // Light pressure already gives a thick line
        return pressureCurveFromBezier({ 0.15, 0.45 }, { 0.5, 0.9 });
    case PressurePreset::Firm: // Needs more pressure
        return pressureCurveFromBezier({ 0.5, 0.1 }, { 0.85, 0.55 });
    case PressurePreset::Linear:
        break;
    }
    return ResponseCurve::linear();
}

QString pressurePresetName(PressurePreset preset)
{
    switch (preset) {
    case PressurePreset::Soft: return QCoreApplication::translate("wp::PressureCurve", "Soft");
    case PressurePreset::Firm: return QCoreApplication::translate("wp::PressureCurve", "Firm");
    case PressurePreset::Linear: break;
    }
    return QCoreApplication::translate("wp::PressureCurve", "Linear");
}

QStringList pressurePresetNames()
{
    QStringList names;
    for (int i = 0; i < kPressurePresetCount; ++i)
        names << pressurePresetName(PressurePreset(i));
    return names;
}

int pressurePresetIndex(const ResponseCurve &curve)
{
    for (int i = 0; i < kPressurePresetCount; ++i)
        if (curve == pressurePresetCurve(PressurePreset(i)))
            return i;
    return -1;
}

QString pressureCurveName(const ResponseCurve &curve)
{
    const int i = pressurePresetIndex(curve);
    return i >= 0 ? pressurePresetName(PressurePreset(i))
                  : QCoreApplication::translate("wp::PressureCurve", "Custom");
}

QVector<double> sanitizePressureSamples(const QVector<double> &raw)
{
    QVector<double> out;
    out.reserve(raw.size());
    for (double v : raw) {
        if (!std::isfinite(v))
            continue;
        v = std::clamp(v, 0.0, 1.0);
        if (v > 0.0)
            out.push_back(v);
    }
    return out;
}

QVector<double> trimStrokeSamples(const QVector<double> &stroke, int trim)
{
    trim = std::max(trim, 0);
    if (stroke.size() <= 2 * trim)
        return {};
    return stroke.mid(trim, stroke.size() - 2 * trim);
}

QVector<double> pressureHistogram(const QVector<double> &samples, int bins)
{
    bins = std::max(bins, 1);
    QVector<double> h(bins, 0.0);
    for (double v : sanitizePressureSamples(samples)) {
        const int i = std::clamp(int(v * bins), 0, bins - 1);
        h[i] += 1.0;
    }
    return h;
}

double pressurePercentile(QVector<double> samples, double p)
{
    // NaN would make the sort's comparison inconsistent (undefined behaviour).
    samples.erase(std::remove_if(samples.begin(), samples.end(),
                      [](double v) { return !std::isfinite(v); }),
        samples.end());
    if (samples.isEmpty())
        return 0.0;
    std::sort(samples.begin(), samples.end());
    if (!std::isfinite(p))
        p = 0.5;
    p = std::clamp(p, 0.0, 1.0);
    const double pos = p * (samples.size() - 1);
    const int lo = int(std::floor(pos));
    const int hi = std::min(lo + 1, int(samples.size()) - 1);
    return samples[lo] + (samples[hi] - samples[lo]) * (pos - lo);
}

PressureFitResult fitPressureCurve(const QVector<double> &samples, const PressureFitOptions &o)
{
    PressureFitResult r;
    const QVector<double> s = sanitizePressureSamples(samples);
    r.sampleCount = int(s.size());
    if (s.size() < std::max(o.minSamples, 3))
        return r; // TooFewSamples
    r.light = pressurePercentile(s, o.lightPercentile);
    r.typical = pressurePercentile(s, o.typicalPercentile);
    r.heavy = pressurePercentile(s, o.heavyPercentile);
    if (r.heavy - r.light < o.minSpread) {
        r.status = PressureFitResult::Status::ConstantPressure;
        return r;
    }
    // Keep the three anchors strictly increasing (a typical pressure glued to
    // one end would make the curve a cliff).
    const double span = r.heavy - r.light;
    const double typical = std::clamp(r.typical, r.light + span * 0.1, r.heavy - span * 0.1);

    QVector<QPointF> pts;
    pts.push_back({ 0.0, 0.0 });
    if (r.light > 0.003)
        pts.push_back({ r.light, o.lightTarget });
    pts.push_back({ typical, o.typicalTarget });
    pts.push_back({ r.heavy, o.heavyTarget });
    if (r.heavy < 0.995)
        pts.push_back({ 1.0, o.heavyTarget }); // Flat after the heavy point
    r.curve = ResponseCurve(pts);
    r.status = PressureFitResult::Status::Ok;
    return r;
}

ResponseCurve blendResponseCurves(
    const ResponseCurve &previous, const ResponseCurve &fitted, double strength)
{
    if (!std::isfinite(strength) || strength <= 0.0)
        return previous;
    if (strength >= 1.0)
        return fitted;
    QVector<double> xs { 0.0, 1.0 };
    for (const QPointF &p : previous.points())
        xs.push_back(p.x());
    for (const QPointF &p : fitted.points())
        xs.push_back(p.x());
    xs.erase(std::remove_if(xs.begin(), xs.end(), [](double v) { return !std::isfinite(v); }),
        xs.end());
    std::sort(xs.begin(), xs.end());
    xs.erase(std::unique(xs.begin(), xs.end()), xs.end());
    QVector<QPointF> pts;
    for (double x : xs) {
        const double y = previous.map(x) * (1 - strength) + fitted.map(x) * strength;
        pts.push_back({ x, y });
    }
    return ResponseCurve(pts);
}

} // namespace wp
