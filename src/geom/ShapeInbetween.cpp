#include "geom/ShapeInbetween.h"

#include <QPainterPath>
#include <QSet>
#include <QTransform>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <numbers>
#include <tuple>
#include <utility>
#include <vector>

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
    QVector<Sample> aligned(const QVector<Sample> &a, const QVector<Sample> &b, bool closed, int *startAt, bool *isBack)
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
        *startAt = bestStart;
        *isBack = bestBack;
        QVector<Sample> out(n);
        for (int i = 0; i < n; ++i)
            out[i] = b[closed ? ((bestStart + (bestBack ? -i : i)) % n + n) % n : (bestBack ? n - 1 - i : i)];
        return out;
    }

    // A line and how far along it each of its points lies, from 0 to 1. A closed
    // one ends where it starts.
    struct Track {
        QVector<Sample> points;
        QVector<double> at;
    };

    Track trackOf(QVector<Sample> points, bool closed)
    {
        if (closed && !points.isEmpty())
            points << points.first();
        Track out;
        double sum = 0;
        for (int i = 0; i < points.size(); ++i) {
            if (i > 0)
                sum += length(points[i].pos - points[i - 1].pos);
            out.at << sum;
        }
        for (int i = 0; i < points.size(); ++i)
            out.at[i] = sum > 0 ? out.at[i] / sum : double(i) / std::max<qsizetype>(1, points.size() - 1);
        out.points = std::move(points);
        return out;
    }

    Sample on(const Track &line, double u)
    {
        if (line.points.size() < 2)
            return line.points.value(0);
        const auto next = std::upper_bound(line.at.begin() + 1, line.at.end() - 1, u);
        const auto i = next - line.at.begin();
        const double step = line.at[i] - line.at[i - 1];
        const double f = step > 0 ? std::clamp((u - line.at[i - 1]) / step, 0.0, 1.0) : 0;
        const Sample &p = line.points[i - 1], &q = line.points[i];
        return { p.pos * (1 - f) + q.pos * f, p.pressure * (1 - f) + q.pressure * f };
    }

    // The same line begun at `start` (closed ones), or read backwards.
    Track turned(const Track &line, double start, bool back)
    {
        QVector<Sample> points;
        if (start <= 1e-9 || start >= 1 - 1e-9) {
            points = line.points;
        } else {
            const Sample first = on(line, start);
            points << first;
            for (int i = 0; i < line.points.size(); ++i)
                if (line.at[i] > start + 1e-9)
                    points << line.points[i];
            for (int i = 1; i < line.points.size(); ++i) // The seam is there once
                if (line.at[i] < start - 1e-9)
                    points << line.points[i];
            points << first;
        }
        if (back)
            std::reverse(points.begin(), points.end());
        return trackOf(std::move(points), false);
    }

    // How the whole goes from one to the other: the middle in a straight line, and
    // a turn, so that an arm that swings stays as long as it is.
    struct Motion {
        QPointF from, to;
        double angle = 0;

        QPointF between(const QPointF &a, const QPointF &b, double t) const
        {
            const QPointF shape = (a - from) * (1 - t) + QTransform().rotate(-angle).map(b - to) * t;
            return from * (1 - t) + to * t + QTransform().rotate(angle * t).map(shape);
        }
    };

    Motion motionOf(const QVector<Sample> &a, const QVector<Sample> &b)
    {
        Motion m { middle(a), middle(b) };
        double dot = 0, cross = 0;
        for (int i = 0; i < a.size(); ++i) {
            const QPointF u = a[i].pos - m.from, v = b[i].pos - m.to;
            dot += u.x() * v.x() + u.y() * v.y();
            cross += u.x() * v.y() - u.y() * v.x();
        }
        m.angle = std::atan2(cross, dot) * 180 / std::numbers::pi;
        return m;
    }

    constexpr int kSteps = 72; // Places that are compared along a line

    // What is compared at a place: where it lies in the box of its shape, and which
    // way the line runs there. So the tip of a wide ellipse is the side of a circle,
    // although far more of the circle's length has gone by at that place.
    struct Look {
        QPointF at, way;
    };

    QVector<Look> looksOf(const Track &line, double turn, bool closed)
    {
        const QTransform straight = QTransform().rotate(turn);
        QVector<QPointF> places;
        double left = 1e300, right = -1e300, top = 1e300, bottom = -1e300;
        for (int i = 0; i <= kSteps; ++i) {
            const QPointF p = straight.map(on(line, double(i) / kSteps).pos);
            places << p;
            left = std::min(left, p.x());
            right = std::max(right, p.x());
            top = std::min(top, p.y());
            bottom = std::max(bottom, p.y());
        }
        // A nearly straight line has no height worth comparing.
        const double most = std::max({ right - left, bottom - top, 1e-6 });
        const double w = std::max(right - left, most * 0.15), h = std::max(bottom - top, most * 0.15);
        QVector<Look> out;
        for (int i = 0; i <= kSteps; ++i) {
            const auto unit = [&](const QPointF &p) {
                return QPointF((p.x() - (left + right) / 2) / w, (p.y() - (top + bottom) / 2) / h);
            };
            const int next = i < kSteps ? i + 1 : closed ? 1 : kSteps, last = i > 0 ? i - 1 : closed ? kSteps - 1 : 0;
            const QPointF way = unit(places[next]) - unit(places[last]);
            const double far = length(way);
            out << Look { unit(places[i]), far > 0 ? way / far : QPointF() };
        }
        return out;
    }

    double unlike(const Look &a, const Look &b)
    {
        const QPointF d = a.at - b.at;
        return 4 * QPointF::dotProduct(d, d) + 0.5 * (1 - QPointF::dotProduct(a.way, b.way));
    }

    // Two lines and which places on them belong together (both rising from 0 to 1).
    struct Match {
        Track a, b;
        QVector<double> ua, ub;
        Motion motion;
    };

    double follow(const QVector<double> &from, const QVector<double> &to, double u)
    {
        const auto next = std::upper_bound(from.begin() + 1, from.end() - 1, u);
        const auto i = next - from.begin();
        const double step = from[i] - from[i - 1];
        const double f = step > 0 ? std::clamp((u - from[i - 1]) / step, 0.0, 1.0) : 0;
        return to[i - 1] * (1 - f) + to[i] * f;
    }

    double costOf(const QVector<Look> &a, const QVector<Look> &b, const QVector<double> &ua, const QVector<double> &ub)
    {
        double sum = 0;
        for (int i = 0; i <= kSteps; ++i)
            sum += unlike(a[i], b[std::clamp(int(std::lround(follow(ua, ub, double(i) / kSteps) * kSteps)), 0, kSteps)]);
        return sum / (kSteps + 1);
    }

    // The way through both lines on which they are most alike. Each may run up to
    // five times as fast as the other, but never stands still.
    void walk(const QVector<Look> &a, const QVector<Look> &b, QVector<double> &ua, QVector<double> &ub)
    {
        constexpr int kSide = kSteps + 1, kBand = kSteps * 2 / 5;
        static constexpr int kMoves[][2] { { 1, 1 }, { 1, 2 }, { 2, 1 }, { 1, 3 }, { 3, 1 }, { 1, 5 }, { 5, 1 } };
        std::vector<float> cost(size_t(kSide) * kSide, std::numeric_limits<float>::infinity());
        std::vector<signed char> came(size_t(kSide) * kSide, -1);
        cost[0] = 0;
        for (int i = 1; i < kSide; ++i) {
            for (int j = std::max(1, i - kBand); j <= std::min(kSteps, i + kBand); ++j) {
                const float here = float(unlike(a[i], b[j]));
                float best = std::numeric_limits<float>::infinity();
                signed char from = -1;
                for (int k = 0; k < int(std::size(kMoves)); ++k) {
                    const int di = kMoves[k][0], dj = kMoves[k][1];
                    if (i < di || j < dj)
                        continue;
                    const float c = cost[size_t(i - di) * kSide + size_t(j - dj)] + here * float(di + dj) * 0.5f
                        + 0.002f * float(std::abs(di - dj));
                    if (c < best) {
                        best = c;
                        from = (signed char)k;
                    }
                }
                cost[size_t(i) * kSide + size_t(j)] = best;
                came[size_t(i) * kSide + size_t(j)] = from;
            }
        }
        ua = { 1 };
        ub = { 1 };
        for (int i = kSteps, j = kSteps; i > 0 || j > 0;) {
            const int k = came[size_t(i) * kSide + size_t(j)];
            if (k < 0) { // No way: evenly
                ua = { 0, 1 };
                ub = { 0, 1 };
                return;
            }
            i -= kMoves[k][0];
            j -= kMoves[k][1];
            ua.prepend(double(i) / kSteps);
            ub.prepend(double(j) / kSteps);
        }
    }

    // The way goes in whole steps; the lines do not.
    void smooth(QVector<double> &ua, QVector<double> &ub)
    {
        QVector<double> even, way;
        for (int i = 0; i <= kSteps; ++i) {
            even << double(i) / kSteps;
            way << follow(ua, ub, even.last());
        }
        for (int pass = 0; pass < 3; ++pass) {
            const QVector<double> was = way;
            for (int i = 1; i < kSteps; ++i)
                way[i] = (was[i - 1] + 2 * was[i] + was[i + 1]) / 4;
        }
        ua = even;
        ub = way;
    }

    // Where a line has a corner: a rectangle keeps its four.
    QVector<double> cornersOf(const Track &line)
    {
        QVector<double> out;
        for (int i = 1; i + 1 < line.points.size(); ++i) {
            const QPointF u = line.points[i].pos - line.points[i - 1].pos, v = line.points[i + 1].pos - line.points[i].pos;
            const double size = length(u) * length(v);
            if (size > 0 && QPointF::dotProduct(u, v) < 0.8 * size)
                out << line.at[i];
        }
        return out;
    }

    Match matchLines(const QVector<Sample> &pointsA, const QVector<Sample> &pointsB, bool closed)
    {
        Match m;
        m.a = trackOf(pointsA, closed);
        m.b = trackOf(pointsB, closed);
        const auto moved = [&](const Track &b, const QVector<double> &ua, const QVector<double> &ub) {
            QVector<Sample> one, two;
            for (int i = 0; i < kSteps; ++i) {
                const double u = double(i) / (closed ? kSteps : kSteps - 1);
                one << on(m.a, u);
                two << on(b, follow(ua, ub, u));
            }
            return motionOf(one, two);
        };
        // A copy that was changed has the same points in the same order: then each
        // goes to its own place, and nothing has to be guessed.
        double direct = std::numeric_limits<double>::infinity();
        if (m.a.points.size() == m.b.points.size() && m.a.points.size() > 1) {
            m.motion = moved(m.b, m.a.at, m.b.at);
            direct = costOf(looksOf(m.a, 0, closed), looksOf(m.b, -m.motion.angle, closed), m.a.at, m.b.at);
            if (direct < 0.01 && std::abs(m.motion.angle) < 90) {
                m.ua = m.a.at;
                m.ub = m.b.at;
                return m;
            }
        }
        // Direction, and for closed shapes the start.
        const QVector<Sample> a = resample(pointsA, kSteps, closed), b = resample(pointsB, kSteps, closed);
        bool back = false;
        int start = 0;
        const QVector<Sample> beside = aligned(a, b, closed, &start, &back);
        const Motion motion = motionOf(a, beside);
        Track other = turned(m.b, closed ? double(start) / kSteps : 0, back);
        const QVector<Look> lookA = looksOf(m.a, 0, closed);
        QVector<Look> lookB = looksOf(other, -motion.angle, closed);
        if (closed) {
            // The nearest place to where the first one starts.
            int best = 0;
            double least = std::numeric_limits<double>::infinity();
            for (int k = -kSteps / 6; k <= kSteps / 6; ++k)
                if (const double c = unlike(lookA[0], lookB[(k + kSteps) % kSteps]); c < least - 1e-9) {
                    least = c;
                    best = k;
                }
            if (best != 0) {
                double from = double((best + kSteps) % kSteps) / kSteps;
                for (const double corner : cornersOf(other))
                    if (std::abs(corner - from) < 1.0 / kSteps || std::abs(corner - from) > 1 - 1.0 / kSteps)
                        from = corner;
                other = turned(other, from, false);
                lookB = looksOf(other, -motion.angle, closed);
            }
        }
        QVector<double> ua, ub;
        walk(lookA, lookB, ua, ub);
        smooth(ua, ub);
        // A straight line read backwards is as good a line, without half a turn.
        const double turning = std::max(0.0, std::abs(m.motion.angle) - std::abs(motion.angle)) / 90;
        if (direct + 0.02 * turning <= 2 * costOf(lookA, lookB, ua, ub) + 0.001) {
            m.ua = m.a.at;
            m.ub = m.b.at;
            return m;
        }
        // Corners meet exactly, not only within a step.
        const QVector<double> theirs = cornersOf(other);
        for (const double u : cornersOf(m.a)) {
            const double v = follow(ua, ub, u);
            const auto near = std::min_element(theirs.begin(), theirs.end(),
                [v](double x, double y) { return std::abs(x - v) < std::abs(y - v); });
            if (near == theirs.end() || std::abs(*near - v) > 2.5 / kSteps)
                continue;
            for (int i = int(ua.size()) - 2; i > 0; --i)
                if (std::abs(ua[i] - u) < 1.0 / kSteps || (ua[i] < u) != (ub[i] < *near)) {
                    ua.removeAt(i);
                    ub.removeAt(i);
                }
            const auto place = std::lower_bound(ua.begin() + 1, ua.end() - 1, u) - ua.begin();
            ua.insert(place, u);
            ub.insert(place, *near);
        }
        m.b = other;
        m.ua = ua;
        m.ub = ub;
        m.motion = moved(m.b, m.ua, m.ub);
        return m;
    }

    // The line between them, with the points that either of them has.
    QVector<Sample> blend(const Match &m, double t, bool closed)
    {
        const qsizetype usual = std::clamp<qsizetype>(std::max(m.a.points.size(), m.b.points.size()), 2, 400);
        QVector<std::pair<double, bool>> places; // The second: has to stay
        for (const double u : m.a.at)
            places.append({ u, false });
        for (const double v : m.b.at)
            places.append({ follow(m.ub, m.ua, v), false });
        for (const double u : cornersOf(m.a))
            places.append({ u, true });
        for (const double v : cornersOf(m.b))
            places.append({ follow(m.ub, m.ua, v), true });
        places.append({ 0, true });
        places.append({ 1, true });
        std::sort(places.begin(), places.end());
        QVector<std::pair<double, bool>> kept;
        // Not both sets of points where they lie close together, but every corner.
        for (const auto &p : std::as_const(places)) {
            const double gap = kept.isEmpty() ? 1 : p.first - kept.last().first;
            if (gap < 1e-6)
                kept.last().second = kept.last().second || p.second;
            else if (gap >= 0.6 / double(usual) || (p.second && kept.last().second))
                kept << p;
            else if (p.second)
                kept.last() = p;
        }
        if (closed && kept.size() > 1)
            kept.removeLast();
        QVector<Sample> out;
        for (const auto &[u, stays] : std::as_const(kept)) {
            const Sample p = on(m.a, u), q = on(m.b, follow(m.ua, m.ub, u));
            out << Sample { m.motion.between(p.pos, q.pos, t), p.pressure * (1 - t) + q.pressure * t };
        }
        return out;
    }

    VectorStroke blendStroke(const VectorStroke &a, const VectorStroke &b, double t)
    {
        const bool closed = a.closed && b.closed;
        VectorStroke out = t < 0.5 ? a : b;
        out.uid = newUid();
        out.closed = closed;
        out.width = float(a.width * (1 - t) + b.width * t);
        out.minWidth = float(a.minWidth * (1 - t) + b.minWidth * t);
        out.opacity = float(a.opacity * (1 - t) + b.opacity * t);
        out.points.clear();
        if (a.points.isEmpty() || b.points.isEmpty())
            return out;
        for (const Sample &s : blend(matchLines(samplesOf(a), samplesOf(b), closed), t, closed)) {
            StrokePoint p;
            p.pos = s.pos;
            p.pressure = float(std::clamp(s.pressure, 0.0, 1.0));
            out.points << p;
        }
        return out;
    }

    // Drawn the same way, each point of the outline has its own partner: curves stay
    // curves and holes stay holes.
    bool sameBuild(const QPainterPath &a, const QPainterPath &b)
    {
        if (a.elementCount() != b.elementCount() || a.isEmpty())
            return false;
        for (int i = 0; i < a.elementCount(); ++i)
            if (a.elementAt(i).type != b.elementAt(i).type)
                return false;
        return true;
    }

    FillRegion blendFill(const FillRegion &a, const FillRegion &b, double t)
    {
        FillRegion out = t < 0.5 ? a : b;
        out.uid = newUid();
        out.textSource = {};
        if (sameBuild(a.path, b.path)) {
            QVector<Sample> one, two;
            for (int i = 0; i < a.path.elementCount(); ++i) {
                one << Sample { QPointF(a.path.elementAt(i)), 1 };
                two << Sample { QPointF(b.path.elementAt(i)), 1 };
            }
            const Motion motion = motionOf(one, two);
            const Track from = trackOf(one, false), to = trackOf(two, false);
            if (costOf(looksOf(from, 0, true), looksOf(to, -motion.angle, true), from.at, to.at) < 0.05) {
                QPainterPath path = a.path;
                path.setFillRule(out.path.fillRule());
                for (int i = 0; i < path.elementCount(); ++i) {
                    const QPointF p = motion.between(one[i].pos, two[i].pos, t);
                    path.setElementPositionAt(i, p.x(), p.y());
                }
                out.path = path;
                return out;
            }
        }
        // Part by part, the largest first; holes as well when both have as many.
        const auto parts = [](const FillRegion &f) {
            QVector<QVector<Sample>> all;
            QVector<std::pair<double, int>> order;
            for (const QPolygonF &part : f.path.toSubpathPolygons()) {
                QPolygonF outline = part;
                if (outline.size() > 1 && outline.isClosed())
                    outline.removeLast();
                if (outline.size() < 3)
                    continue;
                const QRectF box = outline.boundingRect();
                order.append({ -box.width() * box.height(), int(all.size()) });
                QVector<Sample> line;
                for (const QPointF &p : std::as_const(outline))
                    line << Sample { p, 1 };
                all << line;
            }
            std::sort(order.begin(), order.end());
            QVector<QVector<Sample>> sorted;
            for (const auto &[size, i] : std::as_const(order))
                sorted << all[i];
            return sorted;
        };
        const auto from = parts(a), to = parts(b);
        if (from.isEmpty() || to.isEmpty())
            return out;
        QPainterPath path;
        path.setFillRule(out.path.fillRule());
        QVector<bool> taken(to.size(), false);
        for (int i = 0; i < (from.size() == to.size() ? from.size() : 1); ++i) {
            // The largest goes to the largest, each other to the one that lies most alike.
            int best = 0;
            double least = std::numeric_limits<double>::infinity();
            for (int j = i == 0 ? 0 : 1; j < (i == 0 ? 1 : to.size()); ++j)
                if (const double c = length((middle(from[i]) - middle(from[0])) - (middle(to[j]) - middle(to[0])));
                    !taken[j] && c < least) {
                    least = c;
                    best = j;
                }
            taken[best] = true;
            QPolygonF outline;
            for (const Sample &s : blend(matchLines(from[i], to[best], true), t, true))
                outline << s.pos;
            path.addPolygon(outline);
            path.closeSubpath();
        }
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

QVector<std::pair<QPointF, QPointF>> partners(
    const Drawing &a, const Drawing &b, const QVector<ShapePair> &pairs, int count)
{
    QVector<std::pair<QPointF, QPointF>> out;
    for (const ShapePair &p : pairs) {
        if (p.from.fill || p.to.fill)
            continue;
        const VectorStroke &one = a.art[size_t(p.from.art)].strokes[p.from.index];
        const VectorStroke &two = b.art[size_t(p.to.art)].strokes[p.to.index];
        if (one.points.isEmpty() || two.points.isEmpty())
            continue;
        const Match m = matchLines(samplesOf(one), samplesOf(two), one.closed && two.closed);
        for (int i = 0; i < count; ++i) {
            const double u = count > 1 ? double(i) / (count - 1) : 0;
            out.append({ on(m.a, u).pos, on(m.b, follow(m.ua, m.ub, u)).pos });
        }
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
