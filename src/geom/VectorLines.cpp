#include "geom/VectorLines.h"

#include "geom/StrokeGeometry.h"

#include <QLineF>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace wp::geom {
namespace {
    StrokePoint mix(const StrokePoint &a, const StrokePoint &b, double t)
    {
        return { a.pos + (b.pos - a.pos) * t, float(a.pressure + (b.pressure - a.pressure) * t),
            float(a.tiltX + (b.tiltX - a.tiltX) * t), float(a.tiltY + (b.tiltY - a.tiltY) * t) };
    }

    // Arc distances keep a build animation and brush pressure independent of
    // the density of tablet samples.
    struct Line {
        QVector<StrokePoint> points;
        QVector<double> lengths;
        explicit Line(QVector<StrokePoint> data)
            : points(std::move(data))
        {
            lengths.resize(points.size());
            for (int i = 1; i < points.size(); ++i)
                lengths[i] = lengths[i - 1] + QLineF(points[i - 1].pos, points[i].pos).length();
        }
        double length() const { return lengths.isEmpty() ? 0 : lengths.last(); }
        StrokePoint at(double distance) const
        {
            if (distance <= 0)
                return points.first();
            if (distance >= length())
                return points.last();
            const int i = int(
                std::upper_bound(lengths.cbegin(), lengths.cend(), distance) - lengths.cbegin());
            return mix(points[i - 1], points[i],
                (distance - lengths[i - 1]) / (lengths[i] - lengths[i - 1]));
        }
        double nearest(QPointF p) const
        {
            double best = std::numeric_limits<double>::max(), result = 0;
            for (int i = 1; i < points.size(); ++i) {
                const auto a = points.at(i - 1).pos;
                const auto delta = points.at(i).pos - a;
                const double size = QPointF::dotProduct(delta, delta);
                if (size < 1.e-15)
                    continue;
                const double t = std::clamp(QPointF::dotProduct(p - a, delta) / size, 0., 1.);
                const double dist = QLineF(a + t * delta, p).length();
                if (dist < best) {
                    best = dist;
                    result = lengths[i - 1] + t * (lengths[i] - lengths[i - 1]);
                }
            }
            return result;
        }
        QVector<StrokePoint> segment(double start, double end) const
        {
            QVector<StrokePoint> result { at(start) };
            auto it = std::upper_bound(lengths.cbegin(), lengths.cend(), start);
            for (; it != lengths.cend() && *it < end; ++it)
                result.push_back(points.at(it - lengths.cbegin()));
            if (end > start)
                result.push_back(at(end));
            return result;
        }
    };

    double noise(quint64 v)
    {
        // Stable on every worker thread and across save/reopen.
        v = (v ^ (v >> 30)) * 0xbf58476d1ce4e5b9ULL;
        v = (v ^ (v >> 27)) * 0x94d049bb133111ebULL;
        return double((v ^ (v >> 31)) & 65535) / 32767.5 - 1.;
    }
}

QPainterPath modifiedOutline(const VectorStroke &stroke, int age)
{
    const auto &m = stroke.modifiers;
    if (!m.enabled() || stroke.points.isEmpty())
        return strokeOutline(stroke);
    VectorStroke working = stroke;
    working.width *= m.thickness;
    working.minWidth *= m.thickness;
    if (m.boil > 0 && age >= std::max(1, m.boilStep)) {
        const quint64 seed
            = stroke.uid + quint64(age / std::max(1, m.boilStep)) * 0x9e3779b97f4a7c15ULL;
        double along = 0;
        for (int i = 0; i < working.points.size(); ++i) {
            if (i)
                along += QLineF(stroke.points[i - 1].pos, stroke.points[i].pos).length();
            // Interpolate noise at fixed distances to avoid spiky dense strokes.
            const double u = along / 16.;
            if (!std::isfinite(u) || u > 1.e15)
                return strokeOutline(stroke);
            const auto base = quint64(u);
            const auto key = seed + base * 2;
            auto random = [&](quint64 k) { return QPointF(noise(k), noise(k + 1)); };
            const double f = u - double(base);
            working.points[i].pos += m.boil * ((1 - f) * random(key) + f * random(key + 2));
        }
    }
    const bool build = age >= 0 && m.buildFrames > 1 && age + 1 < m.buildFrames;
    const bool dash = m.dash > 0 && m.gap > 0;
    if ((!build && !dash) || working.points.size() == 1)
        return strokeOutline(working);
    if (working.closed)
        working.points.push_back(working.points.first());
    working.closed = false;
    const Line line(working.points);
    const double length = line.length() * (build ? double(age + 1) / m.buildFrames : 1.);
    if (!(length > 0) || !std::isfinite(length))
        return strokeOutline(working);
    QPainterPath result;
    result.setFillRule(Qt::WindingFill);
    // Bound expansion for malformed data and very small dash intervals.
    const double period = dash ? std::max(m.dash + m.gap, length / 8192.) : length;
    for (int i = 0; i < 8192 && i * period < length; ++i) {
        const double start = i * period;
        working.points = line.segment(start, dash ? std::min(length, start + m.dash) : length);
        result.addPath(strokeOutline(working));
    }
    return result;
}

QVector<StrokePoint> smartShape(const QVector<StrokePoint> &points)
{
    const Line line(points);
    const double len = line.length();
    if (points.size() < 3 || len < 6 || !std::isfinite(len))
        return { };
    const auto a = points.first().pos, b = points.last().pos;
    const double chord = QLineF(a, b).length();
    constexpr int samples = 48;
    if (chord < .14 * len && points.size() >= 8) {
        // Estimate the principal axes from equally spaced samples, then fit
        // the ellipse to the extremes along those axes.
        QVector<QPointF> data;
        QPointF centre;
        for (int i = 0; i < samples; ++i) {
            const auto p = line.at(len * i / samples).pos;
            data.append(p);
            centre += p;
        }
        centre /= samples;
        double xy = 0, diff = 0;
        for (const auto &pt : std::as_const(data)) {
            const auto d = pt - centre;
            xy += d.x() * d.y();
            diff += d.x() * d.x() - d.y() * d.y();
        }
        const double angle = .5 * std::atan2(2 * xy, diff);
        const QPointF x(std::cos(angle), std::sin(angle)), y(-x.y(), x.x());
        double left = 0, right = 0, top = 0, bottom = 0;
        for (auto &pt : data) {
            pt = { QPointF::dotProduct(pt - centre, x), QPointF::dotProduct(pt - centre, y) };
            left = std::min(left, pt.x());
            right = std::max(right, pt.x());
            top = std::min(top, pt.y());
            bottom = std::max(bottom, pt.y());
        }
        const QRectF box(QPointF(left, top), QPointF(right, bottom));
        if (box.height() < 2 || box.width() < 2)
            return { };
        double error = 0;
        double signedArea = 0;
        for (int i = 0; i < samples; ++i) {
            const auto p = data.at(i) - box.center(), q = data.at((i + 1) % samples) - box.center();
            const double radial = std::hypot(p.x() * 2 / box.width(), p.y() * 2 / box.height());
            error += std::abs(radial - 1.);
            signedArea += p.x() * q.y() - p.y() * q.x();
        }
        if (error / samples > .105 || std::abs(signedArea) < 1.2 * box.width() * box.height())
            return { };
        auto ellipse = ellipsePoints(box, 64);
        for (auto &p : ellipse)
            p.pos = centre + x * p.pos.x() + y * p.pos.y();
        if (signedArea < 0)
            std::reverse(ellipse.begin(), ellipse.end());
        const auto start
            = std::min_element(ellipse.begin(), ellipse.end(), [&](const auto &u, const auto &v) {
                  return QLineF(u.pos, a).length() < QLineF(v.pos, a).length();
              });
        std::rotate(ellipse.begin(), start, ellipse.end());
        ellipse.append(ellipse.first());
        for (int i = 0; i < ellipse.size(); ++i)
            ellipse[i].pressure = line.at(len * i / (ellipse.size() - 1)).pressure;
        return ellipse;
    }
    if (chord < .55 * len)
        return { };
    double dev = 0, den = 0;
    QPointF control;
    for (int i = 1; i < samples; ++i) {
        const double t = double(i) / samples, u = 1 - t;
        const auto p = line.at(t * len).pos;
        dev = std::max(dev, distanceToSegment(p, a, b));
        control += (p - a * (u * u) - b * (t * t)) * (2 * u * t);
        den += 4 * u * u * t * t;
    }
    if (dev < .055 * len)
        return { points.first(), points.last() };
    control /= den;
    QVector<StrokePoint> curve;
    double residual = 0;
    for (int i = 0; i <= samples; ++i) {
        const double t = double(i) / samples, u = 1 - t;
        auto p = line.at(t * len);
        const auto fit = a * (u * u) + control * (2 * u * t) + b * (t * t);
        residual += QLineF(fit, p.pos).length();
        p.pos = fit;
        curve.append(p);
    }
    if (residual / samples > .055 * len)
        return { };
    return curve;
}

bool connectLines(VectorStroke &first, const VectorStroke &second)
{
    if (first.closed || second.closed || first.points.size() < 2 || second.points.size() < 2)
        return false;
    const int lastA = int(first.points.size() - 1), lastB = int(second.points.size() - 1);
    double best = std::numeric_limits<double>::max();
    int a = lastA, b = 0;
    for (int i : { lastA, 0 })
        for (int j : { 0, lastB }) {
            const double distance = QLineF(first.points[i].pos, second.points[j].pos).length();
            if (distance < best) {
                best = distance;
                a = i;
                b = j;
            }
        }
    auto other = second.points;
    if (!a)
        std::reverse(first.points.begin(), first.points.end());
    if (b)
        std::reverse(other.begin(), other.end());
    if (best < 1.e-6)
        other.removeFirst();
    first.points += other;
    return true;
}

bool redrawLine(VectorStroke &stroke, QVector<StrokePoint> trace, bool widthOnly)
{
    if (stroke.points.size() < 2 || trace.size() < 2 || stroke.closed)
        return false;
    Line old(stroke.points);
    if (widthOnly && stroke.width > 0 && stroke.minWidth > 0) {
        // Store the existing width profile as fractions of the full width.
        // Otherwise changing the minimum would also thin the untouched ends.
        const float ratio = std::clamp(stroke.minWidth / stroke.width, 0.f, 1.f);
        for (auto &point : old.points)
            point.pressure = ratio + point.pressure * (1 - ratio);
    }
    double a = old.nearest(trace.first().pos), b = old.nearest(trace.last().pos);
    if (a > b) {
        std::swap(a, b);
        std::reverse(trace.begin(), trace.end());
    }
    if (b - a < 1.e-5)
        return false;
    const Line replacement(trace);
    if (replacement.length() < 1.e-5)
        return false;
    QVector<StrokePoint> result;
    for (int i = 0; i < old.points.size() && old.lengths[i] < a; ++i)
        result.append(old.points[i]);
    if (widthOnly) {
        // Preserve the old corners and add samples where pressure changes.
        auto lengths = old.lengths;
        for (double t : replacement.lengths)
            lengths.append(a + (b - a) * (t / replacement.length()));
        lengths.append(b);
        std::sort(lengths.begin(), lengths.end());
        double last = -1;
        for (double t : std::as_const(lengths)) {
            if (t < a || t > b || t - last < 1.e-6)
                continue;
            auto pt = old.at(t);
            pt.pressure = replacement.at((t - a) / (b - a) * replacement.length()).pressure;
            result.append(pt);
            last = t;
        }
        stroke.minWidth = 0;
    } else {
        trace.first() = old.at(a);
        trace.last() = old.at(b);
        result += trace;
    }
    for (int i = 0; i < old.points.size(); ++i)
        if (old.lengths[i] > b)
            result.append(old.points[i]);
    stroke.points = std::move(result);
    return true;
}

} // namespace wp::geom
