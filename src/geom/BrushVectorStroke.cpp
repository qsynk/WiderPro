// The vector stroke a brush preset draws: widths from the dynamics (pressure,
// speed, tilt, direction, fade...), start and end tapers, smoothing and a
// width-preserving cleanup of dense points.

#include "geom/BrushVectorStroke.h"

#include "geom/StrokeGeometry.h"

#include <QLineF>

#include <algorithm>
#include <cmath>

namespace wp::geom {

namespace {

constexpr double kPi = 3.14159265358979323846;

double smoothstep(double t)
{
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// A repeatable pseudo random value in 0..1 per sample (strokes rebuild every
// frame while previewing, so the dynamics must not flicker).
double hashed(int index)
{
    const double v = std::sin(index * 12.9898 + 78.233) * 43758.5453;
    return v - std::floor(v);
}

double fraction(double v)
{
    return v - std::floor(v);
}

} // namespace

VectorStroke buildBrushVectorStroke(const BrushPreset &preset, const QVector<PenSample> &samples,
    ColorId color, double unitsPerStagePixel)
{
    VectorStroke s;
    s.uid = newUid();
    s.type = StrokeType::Brush;
    s.color = color;
    const double units = std::max(1e-6, unitsPerStagePixel);
    s.width = float(std::max(0.05, preset.size * units));
    s.minWidth = 0.0f;
    s.opacity = float(std::clamp(preset.opacity, 0.0, 1.0));
    const int n = int(samples.size());
    if (n == 0)
        return s;

    // Stroke length in stage pixels first: the end taper needs it.
    QVector<double> dist(n, 0.0);
    for (int i = 1; i < n; ++i)
        dist[i] = dist[i - 1] + QLineF(samples[i - 1].pos, samples[i].pos).length() / units;
    const double total = dist.last();

    // Tapers never eat the whole stroke: a short flick keeps a visible body.
    BrushPreset p = preset;
    double taperEnd = std::max(0.0, preset.taperEnd);
    const double taperSum = std::max(0.0, preset.taperStart) + taperEnd;
    if (taperSum > 0 && total < taperSum) {
        const double k = total / taperSum;
        p.taperStart *= k;
        taperEnd *= k;
    }

    // Pen speed, lightly smoothed (stage px/s); zero without timestamps.
    double speed = 0.0;
    QVector<StrokePoint> pts;
    pts.reserve(n);
    for (int i = 0; i < n; ++i) {
        const PenSample &cur = samples[i];
        if (i > 0) {
            const qint64 dt = cur.timeMs - samples[i - 1].timeMs;
            if (dt > 0) {
                const double v = (dist[i] - dist[i - 1]) / double(dt) * 1000.0;
                speed = (i == 1) ? v : speed * 0.6 + v * 0.4;
            }
        }
        // Direction of travel: towards the next sample, or from the previous at the end.
        QPointF dir;
        if (i + 1 < n)
            dir = samples[i + 1].pos - cur.pos;
        if (dir.isNull() && i > 0)
            dir = cur.pos - samples[i - 1].pos;
        const double angle = dir.isNull() ? 0.0 : std::atan2(-dir.y(), dir.x()) * 180.0 / kPi;

        PenState pen;
        pen.pressure = std::clamp(cur.pressure, 0.0, 1.0);
        pen.velocity = std::clamp(speed / std::max(1.0, preset.velocityRange), 0.0, 1.0);
        pen.tiltAltitude = PenState::altitudeFromTilt(cur.tiltX, cur.tiltY);
        pen.tiltDirection = PenState::directionFromTilt(cur.tiltX, cur.tiltY);
        pen.rotation = fraction(cur.rotation / 360.0);
        pen.strokeDirection = fraction(angle / 360.0);
        pen.random = hashed(i);
        pen.fade = preset.fadeLength > 0 ? std::clamp(dist[i] / preset.fadeLength, 0.0, 1.0) : 1.0;

        const BrushDab dab = evaluateDab(p, pen, cur.pos, dist[i]);
        double frac = dab.size / std::max(1e-9, preset.size);
        if (taperEnd > 0) {
            const double left = total - dist[i];
            if (left < taperEnd)
                frac *= 0.08 + 0.92 * smoothstep(left / taperEnd);
        }
        StrokePoint pt;
        pt.pos = cur.pos;
        pt.pressure = float(std::clamp(frac, 0.0, 1.0));
        pt.tiltX = float(cur.tiltX);
        pt.tiltY = float(cur.tiltY);
        pts.push_back(pt);
    }

    if (n > 2 && preset.smoothing > 0.0)
        pts = smoothPoints(pts, std::clamp(preset.smoothing, 0.0, 1.0), 2);

    // Drop points that sit on top of each other (pen jitter, dense timers)
    // unless the width changes there: unlike a plain simplification this keeps
    // the width profile.
    if (pts.size() > 2) {
        const double minGap = 0.4 * units;
        QVector<StrokePoint> kept;
        kept.reserve(pts.size());
        kept.push_back(pts.first());
        for (int i = 1; i < pts.size() - 1; ++i) {
            const StrokePoint &last = kept.last();
            if (QLineF(last.pos, pts[i].pos).length() >= minGap
                || std::abs(double(pts[i].pressure) - double(last.pressure)) >= 0.03)
                kept.push_back(pts[i]);
        }
        kept.push_back(pts.last());
        pts = kept;
    }
    s.points = pts;
    return s;
}

} // namespace wp::geom
