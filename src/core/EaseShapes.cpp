#include "core/EaseShapes.h"

#include <cmath>

namespace wp::ease {

namespace {

    struct Stop {
        double time; // 0..1 of the stretch
        double place; // 0 = the first value, 1 = the second
        // How the piece that ends here moves: -1 speeds up into it (a fall),
        // 1 slows into it (a rise), 0 eases both ways (a swing).
        int motion;
    };

    const Stop kBounce[] = {
        { 0.0, 0.0, 0 },
        { 0.36, 1.0, -1 },
        { 0.54, 0.72, 1 },
        { 0.72, 1.0, -1 },
        { 0.81, 0.91, 1 },
        { 0.90, 1.0, -1 },
        { 0.95, 0.975, 1 },
        { 1.0, 1.0, -1 },
    };

    const Stop kElastic[] = {
        { 0.0, 0.0, 0 },
        { 0.30, 1.35, 0 },
        { 0.52, 0.84, 0 },
        { 0.72, 1.07, 0 },
        { 0.87, 0.975, 0 },
        { 1.0, 1.0, 0 },
    };

} // namespace

QVector<Keyframe> keys(const Keyframe &a, const Keyframe &b, Shape shape)
{
    const Stop *stops = shape == Shape::Bounce ? kBounce : kElastic;
    const int count = shape == Shape::Bounce ? int(std::size(kBounce)) : int(std::size(kElastic));
    const int span = b.frame - a.frame;
    if (span < 4)
        return { a, b };

    // On whole frames; a stop too close to the one before is left out.
    QVector<Keyframe> out { a };
    QVector<int> motion { 0 };
    for (int i = 1; i + 1 < count; ++i) {
        const int frame = a.frame + int(std::lround(stops[i].time * span));
        if (frame <= out.last().frame || frame >= b.frame)
            continue;
        Keyframe k;
        k.frame = frame;
        k.value = a.value + (b.value - a.value) * stops[i].place;
        out << k;
        motion << stops[i].motion;
    }
    Keyframe end = b;
    out << end;
    motion << stops[count - 1].motion;

    for (int i = 0; i + 1 < out.size(); ++i) {
        Keyframe &from = out[i];
        Keyframe &to = out[i + 1];
        const double length = to.frame - from.frame;
        const double rise = to.value - from.value;
        from.interp = Interpolation::Smooth;
        from.autoTangents = false;
        to.autoTangents = false;
        // Thirds make an exact parabola: a fall starts flat, a hop ends flat.
        from.outHandle = QPointF(length / 3, motion[i + 1] > 0 ? rise * 2 / 3 : 0);
        to.inHandle = QPointF(-length / 3, motion[i + 1] < 0 ? -rise * 2 / 3 : 0);
        if (motion[i + 1] == 0) { // A swing: flat at both turns
            from.outHandle.setX(length * 0.38);
            to.inHandle.setX(-length * 0.38);
        }
    }
    return out;
}

} // namespace wp::ease
