#include "geom/ShapeInbetween.h"

#include <QPainterPath>
#include <QSet>
#include <QTransform>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <tuple>

namespace wp::geom {

namespace {

    struct Sample {
        QPointF pos;
        double pressure = 1;
    };

    double length(const QPointF &p)
    {
        return std::hypot(p.x(), p.y());
    }

    // `count` points evenly along a line.
    QVector<Sample> resample(const QVector<Sample> &in, int count, bool closed)
    {
        QVector<Sample> line = in;
        if (closed && !line.isEmpty())
            line << line.first();
        QVector<double> at { 0 };
        for (int i = 1; i < line.size(); ++i)
            at << at.last() + length(line[i].pos - line[i - 1].pos);
        QVector<Sample> out;
        const double total = at.last();
        int seg = 1;
        for (int i = 0; i < count; ++i) {
            if (line.size() < 2 || total <= 0) {
                out << (line.isEmpty() ? Sample() : line.first());
                continue;
            }
            const double want = total * i / (closed ? count : std::max(1, count - 1));
            while (seg < line.size() - 1 && at[seg] < want)
                ++seg;
            const double step = at[seg] - at[seg - 1];
            const double f = step > 0 ? std::clamp((want - at[seg - 1]) / step, 0.0, 1.0) : 0;
            out << Sample { line[seg - 1].pos * (1 - f) + line[seg].pos * f,
                line[seg - 1].pressure * (1 - f) + line[seg].pressure * f };
        }
        return out;
    }

    QVector<Sample> samplesOf(const VectorStroke &s)
    {
        QVector<Sample> out;
        out.reserve(s.points.size());
        for (const StrokePoint &p : s.points)
            out << Sample { p.pos, p.pressure };
        return out;
    }

    QVector<Sample> samplesOf(const FillRegion &f)
    {
        QVector<Sample> out;
        // The outline of its largest part.
        QPolygonF outline;
        for (const QPolygonF &part : f.path.toSubpathPolygons())
            if (part.boundingRect().width() * part.boundingRect().height()
                >= outline.boundingRect().width() * outline.boundingRect().height())
                outline = part;
        if (outline.size() > 1 && outline.isClosed())
            outline.removeLast();
        for (const QPointF &p : std::as_const(outline))
            out << Sample { p, 1 };
        return out;
    }

    QPointF middle(const QVector<Sample> &line)
    {
        QPointF sum;
        for (const Sample &s : line)
            sum += s.pos;
        return line.isEmpty() ? sum : sum / double(line.size());
    }

    // Puts `b` into the order that runs alongside `a`: its direction, and for
    // closed shapes where it starts.
    QVector<Sample> aligned(const QVector<Sample> &a, const QVector<Sample> &b, bool closed)
    {
        const QPointF ca = middle(a), cb = middle(b);
        const int n = int(a.size());
        double best = -1;
        int bestStart = 0;
        bool bestBack = false;
        for (const bool back : { false, true }) {
            for (int start = 0; start < (closed ? n : 1); ++start) {
                double cost = 0;
                for (int i = 0; i < n; ++i) {
                    const int j = closed ? ((start + (back ? -i : i)) % n + n) % n : (back ? n - 1 - i : i);
                    const QPointF d = (a[i].pos - ca) - (b[j].pos - cb);
                    cost += QPointF::dotProduct(d, d);
                }
                if (best < 0 || cost < best - 1e-9) {
                    best = cost;
                    bestStart = start;
                    bestBack = back;
                }
            }
        }
        QVector<Sample> out(n);
        for (int i = 0; i < n; ++i)
            out[i] = b[closed ? ((bestStart + (bestBack ? -i : i)) % n + n) % n : (bestBack ? n - 1 - i : i)];
        return out;
    }

    // Moves the middle in a straight line, turns by the angle between the two and
    // changes the shape: so that an arm that swings stays as long as it is.
    QVector<Sample> blend(const QVector<Sample> &a, const QVector<Sample> &b, double t)
    {
        const QPointF ca = middle(a), cb = middle(b);
        double dot = 0, cross = 0;
        for (int i = 0; i < a.size(); ++i) {
            const QPointF u = a[i].pos - ca, v = b[i].pos - cb;
            dot += u.x() * v.x() + u.y() * v.y();
            cross += u.x() * v.y() - u.y() * v.x();
        }
        const double angle = std::atan2(cross, dot) * 180 / std::numbers::pi;
        const QTransform back = QTransform().rotate(-angle);
        const QTransform part = QTransform().rotate(angle * t);
        const QPointF c = ca * (1 - t) + cb * t;
        QVector<Sample> out(a.size());
        for (int i = 0; i < a.size(); ++i) {
            const QPointF shape = (a[i].pos - ca) * (1 - t) + back.map(b[i].pos - cb) * t;
            out[i] = { c + part.map(shape), a[i].pressure * (1 - t) + b[i].pressure * t };
        }
        return out;
    }

    VectorStroke blendStroke(const VectorStroke &a, const VectorStroke &b, double t)
    {
        const int count = std::clamp(int(std::max(a.points.size(), b.points.size())), 2, 400);
        const bool closed = a.closed && b.closed;
        const QVector<Sample> from = resample(samplesOf(a), count, closed);
        const QVector<Sample> to = aligned(from, resample(samplesOf(b), count, closed), closed);
        VectorStroke out = t < 0.5 ? a : b;
        out.uid = newUid();
        out.closed = closed;
        out.width = float(a.width * (1 - t) + b.width * t);
        out.minWidth = float(a.minWidth * (1 - t) + b.minWidth * t);
        out.opacity = float(a.opacity * (1 - t) + b.opacity * t);
        out.points.clear();
        for (const Sample &s : blend(from, to, t)) {
            StrokePoint p;
            p.pos = s.pos;
            p.pressure = float(std::clamp(s.pressure, 0.0, 1.0));
            out.points << p;
        }
        return out;
    }

    FillRegion blendFill(const FillRegion &a, const FillRegion &b, double t)
    {
        constexpr int kPoints = 96;
        const QVector<Sample> from = resample(samplesOf(a), kPoints, true);
        const QVector<Sample> to = aligned(from, resample(samplesOf(b), kPoints, true), true);
        FillRegion out = t < 0.5 ? a : b;
        out.uid = newUid();
        out.textSource = {};
        QPolygonF outline;
        for (const Sample &s : blend(from, to, t))
            outline << s.pos;
        QPainterPath path;
        path.addPolygon(outline);
        path.closeSubpath();
        out.path = path;
        return out;
    }

} // namespace

QVector<ShapeRef> shapesOf(const Drawing &drawing)
{
    QVector<ShapeRef> out;
    for (int art = 0; art < kArtLayerCount; ++art) {
        const ArtContent &c = drawing.art[size_t(art)];
        for (int i = 0; i < c.fills.size(); ++i)
            out << ShapeRef { art, true, i };
        for (int i = 0; i < c.strokes.size(); ++i)
            out << ShapeRef { art, false, i };
    }
    return out;
}

QPolygonF shapeSamples(const Drawing &drawing, const ShapeRef &ref, int count)
{
    const ArtContent &c = drawing.art[size_t(ref.art)];
    QVector<Sample> line;
    bool closed = ref.fill;
    if (ref.fill && ref.index >= 0 && ref.index < c.fills.size()) {
        line = samplesOf(c.fills[ref.index]);
    } else if (!ref.fill && ref.index >= 0 && ref.index < c.strokes.size()) {
        line = samplesOf(c.strokes[ref.index]);
        closed = c.strokes[ref.index].closed;
    }
    QPolygonF out;
    for (const Sample &s : resample(line, count, closed))
        out << s.pos;
    return out;
}

QVector<ShapePair> pairShapes(const Drawing &a, const Drawing &b, const QVector<ShapePair> &fixed)
{
    constexpr int kPoints = 12;
    const QVector<ShapeRef> all = shapesOf(a), other = shapesOf(b);
    // Lines are compared where they lie within their drawing, so that a figure
    // that has moved as a whole is still paired part by part.
    const QRectF boxA = a.bounds(), boxB = b.bounds();
    const double size = std::max({ 1.0, boxA.width(), boxA.height(), boxB.width(), boxB.height() });
    struct Seen {
        QPointF at;
        double span;
        double order;
        QPolygonF line;
    };
    const auto look = [&](const Drawing &d, const QVector<ShapeRef> &refs, const QRectF &box) {
        QVector<Seen> out;
        for (const ShapeRef &r : refs) {
            const QPolygonF line = shapeSamples(d, r, kPoints);
            QPointF mid;
            for (const QPointF &p : line)
                mid += p;
            mid /= std::max<qsizetype>(1, line.size());
            const QRectF own = line.boundingRect();
            const int of = int(r.fill ? d.art[size_t(r.art)].fills.size() : d.art[size_t(r.art)].strokes.size());
            out << Seen { (mid - box.center()) / size, std::hypot(own.width(), own.height()) / size,
                double(r.index) / std::max(1, of), line };
        }
        return out;
    };
    const QVector<Seen> seenA = look(a, all, boxA), seenB = look(b, other, boxB);
    QVector<std::tuple<double, int, int>> costs;
    for (int i = 0; i < all.size(); ++i)
        for (int j = 0; j < other.size(); ++j) {
            if (all[i].art != other[j].art || all[i].fill != other[j].fill)
                continue;
            const double cost = length(seenA[i].at - seenB[j].at) * 2
                + std::abs(seenA[i].span - seenB[j].span) + std::abs(seenA[i].order - seenB[j].order) * 0.25;
            costs.append({ cost, i, j });
        }
    std::sort(costs.begin(), costs.end());
    QVector<ShapePair> out;
    QSet<int> usedA, usedB;
    for (const ShapePair &p : fixed) {
        const int i = int(all.indexOf(p.from)), j = int(other.indexOf(p.to));
        if (i < 0 || j < 0 || usedA.contains(i) || usedB.contains(j) || p.from.fill != p.to.fill)
            continue;
        usedA.insert(i);
        usedB.insert(j);
        out << p;
    }
    for (const auto &[cost, i, j] : std::as_const(costs)) {
        if (usedA.contains(i) || usedB.contains(j))
            continue;
        usedA.insert(i);
        usedB.insert(j);
        out << ShapePair { all[i], other[j] };
    }
    return out;
}

Drawing between(const Drawing &a, const Drawing &b, const QVector<ShapePair> &pairs, double t)
{
    const bool nearA = t < 0.5;
    Drawing out = nearA ? a : b;
    out.mark = DrawingMark::InBetween;
    out.retake = false;
    out.references.clear();
    out.pivot = a.pivot * (1 - t) + b.pivot * t;
    for (int art = 0; art < kArtLayerCount; ++art) {
        const ArtContent &from = a.art[size_t(art)], &to = b.art[size_t(art)];
        ArtContent &into = out.art[size_t(art)];
        into.fills.clear();
        into.strokes.clear();
        // In the order of the nearer key, so that what lies on top stays on top.
        const ArtContent &near = nearA ? from : to;
        for (int i = 0; i < near.fills.size(); ++i) {
            const ShapeRef ref { art, true, i };
            const auto pair = std::find_if(pairs.begin(), pairs.end(),
                [&](const ShapePair &p) { return (nearA ? p.from : p.to) == ref; });
            into.fills << (pair == pairs.end() ? near.fills[i]
                    : blendFill(from.fills[pair->from.index], to.fills[pair->to.index], t));
        }
        for (int i = 0; i < near.strokes.size(); ++i) {
            const ShapeRef ref { art, false, i };
            const auto pair = std::find_if(pairs.begin(), pairs.end(),
                [&](const ShapePair &p) { return (nearA ? p.from : p.to) == ref; });
            into.strokes << (pair == pairs.end() ? near.strokes[i]
                    : blendStroke(from.strokes[pair->from.index], to.strokes[pair->to.index], t));
        }
    }
    return out;
}

double eased(Ease ease, double t)
{
    switch (ease) {
    case Ease::SlowIn:
        return 1 - (1 - t) * (1 - t);
    case Ease::SlowOut:
        return t * t;
    case Ease::Both:
        return t * t * (3 - 2 * t);
    case Ease::Even:
        break;
    }
    return t;
}

} // namespace wp::geom
