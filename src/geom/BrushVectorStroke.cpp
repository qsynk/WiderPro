// CONTRACT STUB: size dynamics and start taper only. The full version adds
// speed (from timestamps), end taper, tilt and smoothing.

#include "geom/BrushVectorStroke.h"

#include <QLineF>

#include <algorithm>

namespace wp::geom {

VectorStroke buildBrushVectorStroke(const BrushPreset &preset, const QVector<PenSample> &samples,
    ColorId color, double unitsPerStagePixel)
{
    VectorStroke s;
    s.uid = newUid();
    s.type = StrokeType::Brush;
    s.color = color;
    const double units = std::max(1e-6, unitsPerStagePixel);
    s.width = float(preset.size * units);
    s.minWidth = 0.0f;
    s.opacity = float(preset.opacity);
    double distance = 0.0;
    for (int i = 0; i < samples.size(); ++i) {
        if (i > 0)
            distance += QLineF(samples[i - 1].pos, samples[i].pos).length() / units;
        PenState pen;
        pen.pressure = std::clamp(samples[i].pressure, 0.0, 1.0);
        pen.tiltAltitude = PenState::altitudeFromTilt(samples[i].tiltX, samples[i].tiltY);
        pen.tiltDirection = PenState::directionFromTilt(samples[i].tiltX, samples[i].tiltY);
        const BrushDab dab = evaluateDab(preset, pen, samples[i].pos, distance);
        StrokePoint p;
        p.pos = samples[i].pos;
        p.pressure = float(std::clamp(dab.size / std::max(1e-9, preset.size), 0.0, 1.0));
        p.tiltX = float(samples[i].tiltX);
        p.tiltY = float(samples[i].tiltY);
        s.points.push_back(p);
    }
    return s;
}

} // namespace wp::geom
