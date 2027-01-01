#include "tools/drawing/HoldShape.h"

#include <QCoreApplication>
#include <QLineF>
#include <QSettings>
#include <QTransform>

#include <algorithm>
#include <cmath>
#include <limits>

namespace wp {
namespace holdshape {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kSamples = 96;

double cross(const QPointF &a, const QPointF &b) { return a.x() * b.y() - a.y() * b.x(); }
double length(const QPointF &p) { return std::hypot(p.x(), p.y()); }

double segmentDistance(const QPointF &p, const QPointF &a, const QPointF &b)
{
    const QPointF d = b - a;
    const double n = QPointF::dotProduct(d, d);
    const double t = n > 0 ? std::clamp(QPointF::dotProduct(p - a, d) / n, 0.0, 1.0) : 0.0;
    return length(p - (a + d * t));
}

double pathLength(const QVector<QPointF> &p)
{
    double sum = 0;
    for (int i = 1; i < p.size(); ++i)
        sum += length(p[i] - p[i - 1]);
    return sum;
}

// `count` points at equal distances along the path.
QVector<QPointF> resample(const QVector<QPointF> &p, int count)
{
    QVector<QPointF> out;
    const double total = pathLength(p);
    int seg = 1;
    double done = 0;
    for (int i = 0; i < count; ++i) {
        const double want = total * i / (count - 1);
        while (seg < p.size() - 1 && done + length(p[seg] - p[seg - 1]) < want) {
            done += length(p[seg] - p[seg - 1]);
            ++seg;
        }
        const double len = length(p[seg] - p[seg - 1]);
        const double t = len > 0 ? std::clamp((want - done) / len, 0.0, 1.0) : 0.0;
        out.push_back(p[seg - 1] + (p[seg] - p[seg - 1]) * t);
    }
    return out;
}

// Points along straight edges, at most `step` apart.
QVector<QPointF> densify(const QVector<QPointF> &p, double step, bool closed)
{
    QVector<QPointF> out;
    if (p.isEmpty())
        return out;
    const int n = int(p.size());
    const int edges = closed ? n : n - 1;
    out.push_back(p.first());
    for (int e = 0; e < edges; ++e) {
        const QPointF a = p[e], b = p[(e + 1) % n];
        const int parts = std::clamp(int(std::ceil(length(b - a) / step)), 1, 2000);
        for (int i = 1; i <= parts; ++i)
            out.push_back(a + (b - a) * (double(i) / parts));
    }
    return out;
}

// Mean distance of the samples from an outline.
double meanError(const QVector<QPointF> &samples, const QVector<QPointF> &outline)
{
    double sum = 0;
    for (const QPointF &s : samples) {
        double best = std::numeric_limits<double>::max();
        for (int i = 1; i < outline.size(); ++i)
            best = std::min(best, segmentDistance(s, outline[i - 1], outline[i]));
        sum += best;
    }
    return sum / std::max<qsizetype>(1, samples.size());
}

// Douglas-Peucker: indices of the points that carry the shape.
void simplify(const QVector<QPointF> &p, int a, int b, double eps, QVector<int> &keep)
{
    double worst = 0;
    int at = -1;
    for (int i = a + 1; i < b; ++i) {
        const double d = segmentDistance(p[i], p[a], p[b]);
        if (d > worst) {
            worst = d;
            at = i;
        }
    }
    if (at < 0 || worst <= eps)
        return;
    simplify(p, a, at, eps, keep);
    keep.push_back(at);
    simplify(p, at, b, eps, keep);
}

// Least-squares line through the samples of one edge (its corners left out).
bool edgeLine(const QVector<QPointF> &p, int from, int to, QPointF &point, QPointF &dir)
{
    const int n = int(p.size());
    const int count = (to - from + n) % n;
    if (count < 3)
        return false;
    const int skip = std::max(1, count / 6);
    QPointF mean;
    int used = 0;
    for (int i = skip; i <= count - skip; ++i, ++used)
        mean += p[(from + i) % n];
    if (used < 2)
        return false;
    mean /= used;
    double xx = 0, xy = 0, yy = 0;
    for (int i = skip; i <= count - skip; ++i) {
        const QPointF d = p[(from + i) % n] - mean;
        xx += d.x() * d.x();
        xy += d.x() * d.y();
        yy += d.y() * d.y();
    }
    const double angle = 0.5 * std::atan2(2 * xy, xx - yy);
    point = mean;
    dir = QPointF(std::cos(angle), std::sin(angle));
    return true;
}

// Corners of a closed stroke, each where the two fitted edges meet.
QVector<QPointF> closedCorners(const QVector<QPointF> &s, double eps)
{
    const int n = int(s.size()) - 1; // The last sample repeats the first
    const QVector<QPointF> ring = s.mid(0, n);
    // Split at the two samples farthest apart so both halves are open paths.
    int i0 = 0, i1 = 0;
    double best = -1;
    for (int k = 0; k < 2; ++k) {
        best = -1;
        for (int i = 0; i < n; ++i)
            if (const double d = length(ring[i] - ring[i0]); d > best) {
                best = d;
                i1 = i;
            }
        if (k == 0)
            i0 = i1;
    }
    QVector<QPointF> turned;
    for (int i = 0; i <= n; ++i)
        turned.push_back(ring[(i0 + i) % n]);
    const int opposite = (i1 - i0 + n) % n;
    QVector<int> keep { 0 };
    simplify(turned, 0, opposite, eps, keep);
    keep.push_back(opposite);
    simplify(turned, opposite, n, eps, keep);

    // Drop vertices that hardly turn.
    bool removed = true;
    while (removed && keep.size() > 3) {
        removed = false;
        for (int i = 0; i < keep.size(); ++i) {
            const int m = int(keep.size());
            const QPointF a = turned[keep[(i + m - 1) % m]], b = turned[keep[i]],
                          c = turned[keep[(i + 1) % m]];
            const double turn = std::abs(std::atan2(cross(b - a, c - b),
                QPointF::dotProduct(b - a, c - b)));
            if (turn < kPi * 28 / 180 || length(b - a) < eps * 2) {
                keep.removeAt(i);
                removed = true;
                break;
            }
        }
    }
    const int m = int(keep.size());
    if (m < 3 || m > 8)
        return { };
    QVector<QPointF> points(m), dirs(m);
    for (int i = 0; i < m; ++i)
        if (!edgeLine(turned.mid(0, n), keep[i], keep[(i + 1) % m] % n, points[i], dirs[i]))
            return { };
    QVector<QPointF> corners;
    for (int i = 0; i < m; ++i) {
        const int prev = (i + m - 1) % m;
        const double d = cross(dirs[prev], dirs[i]);
        const QPointF drawn = turned[keep[i]];
        QPointF c = drawn;
        if (std::abs(d) > 0.2) {
            c = points[prev] + dirs[prev] * (cross(points[i] - points[prev], dirs[i]) / d);
            if (length(c - drawn) > eps * 4)
                c = drawn;
        }
        corners.push_back(c);
    }
    return corners;
}

// Four corners near 90 degrees: a true rectangle, level if it nearly is.
bool makeRectangle(QVector<QPointF> &c)
{
    if (c.size() != 4)
        return false;
    for (int i = 0; i < 4; ++i) {
        const QPointF a = c[(i + 3) % 4] - c[i], b = c[(i + 1) % 4] - c[i];
        const double cosine = QPointF::dotProduct(a, b) / std::max(1e-9, length(a) * length(b));
        if (std::abs(cosine) > 0.34) // 70..110 degrees
            return false;
    }
    double sx = 0, sy = 0; // Edge direction modulo 90 degrees
    for (int i = 0; i < 4; ++i) {
        const QPointF d = c[(i + 1) % 4] - c[i];
        const double a = 4 * std::atan2(d.y(), d.x());
        sx += std::cos(a) * length(d);
        sy += std::sin(a) * length(d);
    }
    double angle = std::atan2(sy, sx) / 4;
    if (std::abs(angle) < kPi * 5 / 180)
        angle = 0;
    const QPointF x(std::cos(angle), std::sin(angle)), y(-x.y(), x.x());
    QVector<double> u, v;
    for (const QPointF &p : std::as_const(c)) {
        u.push_back(QPointF::dotProduct(p, x));
        v.push_back(QPointF::dotProduct(p, y));
    }
    auto su = u, sv = v;
    std::sort(su.begin(), su.end());
    std::sort(sv.begin(), sv.end());
    const double l = (su[0] + su[1]) / 2, r = (su[2] + su[3]) / 2;
    const double t = (sv[0] + sv[1]) / 2, b = (sv[2] + sv[3]) / 2;
    const double mu = (su[1] + su[2]) / 2, mv = (sv[1] + sv[2]) / 2;
    for (int i = 0; i < 4; ++i)
        c[i] = x * (u[i] < mu ? l : r) + y * (v[i] < mv ? t : b);
    return true;
}

struct Ellipse {
    QVector<QPointF> outline;
    bool ok = false;
};

// Principal axes of equally spaced samples, extremes along them.
Ellipse fitEllipse(const QVector<QPointF> &s, double pixel)
{
    Ellipse out;
    QPointF centre;
    for (int i = 0; i < s.size() - 1; ++i)
        centre += s[i];
    centre /= double(s.size() - 1);
    double xy = 0, diff = 0;
    for (const QPointF &p : s) {
        const QPointF d = p - centre;
        xy += d.x() * d.y();
        diff += d.x() * d.x() - d.y() * d.y();
    }
    double angle = 0.5 * std::atan2(2 * xy, diff);
    QPointF x(std::cos(angle), std::sin(angle)), y(-x.y(), x.x());
    double l = 0, r = 0, t = 0, b = 0;
    for (const QPointF &p : s) {
        const double u = QPointF::dotProduct(p - centre, x), v = QPointF::dotProduct(p - centre, y);
        l = std::min(l, u);
        r = std::max(r, u);
        t = std::min(t, v);
        b = std::max(b, v);
    }
    double w = (r - l) / 2, h = (b - t) / 2;
    if (w < 3 * pixel || h < 3 * pixel)
        return out;
    const QPointF mid = centre + x * ((l + r) / 2) + y * ((t + b) / 2);
    if (std::min(w, h) / std::max(w, h) > 0.88) // A circle was meant
        w = h = (w + h) / 2;
    double turn = 0;
    for (int i = 1; i < s.size(); ++i)
        turn += cross(s[i - 1] - mid, s[i] - mid);
    const double start = std::atan2(QPointF::dotProduct(s.first() - mid, y) / h,
        QPointF::dotProduct(s.first() - mid, x) / w);
    const int n = 120;
    for (int i = 0; i <= n; ++i) {
        const double a = start + (turn < 0 ? -1 : 1) * 2 * kPi * i / n;
        out.outline.push_back(mid + x * (w * std::cos(a)) + y * (h * std::sin(a)));
    }
    out.ok = true;
    return out;
}

Fit fitClosed(const QVector<QPointF> &s, double diagonal, double step, double pixel)
{
    Fit out;
    // A closed loop has to go round once; a scribble or a figure eight does not.
    double turned = 0, area = 0;
    for (int i = 1; i + 1 < s.size(); ++i) {
        turned += std::atan2(cross(s[i] - s[i - 1], s[i + 1] - s[i]),
            QPointF::dotProduct(s[i] - s[i - 1], s[i + 1] - s[i]));
        area += cross(s[i] - s.first(), s[i + 1] - s.first());
    }
    if (std::abs(turned) > 3.2 * kPi || std::abs(area) / 2 < diagonal * diagonal * 0.04)
        return out;

    const Ellipse ellipse = fitEllipse(s, pixel);
    const double ellipseError = ellipse.ok ? meanError(s, ellipse.outline)
                                           : std::numeric_limits<double>::max();
    QVector<QPointF> corners = closedCorners(s, diagonal * 0.045);
    if (!corners.isEmpty()) {
        const bool rectangle = makeRectangle(corners);
        const QVector<QPointF> outline = densify(corners, step, true);
        const double error = meanError(s, outline);
        const double wanted = corners.size() > 6 ? 0.6 : 0.9;
        if (error < diagonal * 0.022 && error < ellipseError * wanted) {
            out.kind = rectangle ? Kind::Rectangle : Kind::Polygon;
            out.points = outline;
            out.closed = true;
            return out;
        }
    }
    if (ellipseError < diagonal * 0.035) {
        out.kind = Kind::Ellipse;
        out.points = ellipse.outline;
        out.closed = true;
    }
    return out;
}

// Circle through the samples (least squares); false for nearly straight ones.
bool fitArc(const QVector<QPointF> &s, double total, double step, QVector<QPointF> &outline)
{
    QPointF mean;
    for (const QPointF &p : s)
        mean += p;
    mean /= double(s.size());
    double uu = 0, uv = 0, vv = 0, uuu = 0, vvv = 0, uvv = 0, vuu = 0;
    for (const QPointF &p : s) {
        const double u = p.x() - mean.x(), v = p.y() - mean.y();
        uu += u * u;
        uv += u * v;
        vv += v * v;
        uuu += u * u * u;
        vvv += v * v * v;
        uvv += u * v * v;
        vuu += v * u * u;
    }
    const double det = uu * vv - uv * uv;
    if (std::abs(det) < 1e-9)
        return false;
    const double a = (uuu + uvv) / 2, b = (vvv + vuu) / 2;
    const QPointF centre = mean + QPointF((a * vv - b * uv) / det, (b * uu - a * uv) / det);
    double radius = 0;
    for (const QPointF &p : s)
        radius += length(p - centre);
    radius /= double(s.size());
    if (!(radius > 0) || radius > total * 3)
        return false;
    double residual = 0, sweep = 0;
    for (const QPointF &p : s)
        residual += std::abs(length(p - centre) - radius);
    if (residual / double(s.size()) > total * 0.018)
        return false;
    for (int i = 1; i < s.size(); ++i)
        sweep += std::atan2(cross(s[i - 1] - centre, s[i] - centre),
            QPointF::dotProduct(s[i - 1] - centre, s[i] - centre));
    if (std::abs(sweep) < kPi * 20 / 180 || std::abs(sweep) > kPi * 330 / 180)
        return false;
    const double start = std::atan2(s.first().y() - centre.y(), s.first().x() - centre.x());
    const int n = std::clamp(int(radius * std::abs(sweep) / step), 12, 720);
    outline.clear();
    for (int i = 0; i <= n; ++i) {
        const double angle = start + sweep * i / n;
        outline.push_back(centre + QPointF(std::cos(angle), std::sin(angle)) * radius);
    }
    return true;
}

Fit fitOpen(const QVector<QPointF> &s, double total, double step)
{
    Fit out;
    const QPointF a = s.first(), b = s.last();
    const double chord = length(b - a);
    double deviation = 0;
    for (const QPointF &p : s)
        deviation = std::max(deviation, segmentDistance(p, a, b));
    if (chord > 0.85 * total && deviation < 0.045 * total) {
        QPointF end = b;
        // Level or upright when it nearly is.
        if (std::abs(b.y() - a.y()) < std::abs(b.x() - a.x()) * 0.044)
            end.setY(a.y());
        else if (std::abs(b.x() - a.x()) < std::abs(b.y() - a.y()) * 0.044)
            end.setX(a.x());
        out.kind = Kind::Line;
        out.points = densify({ a, end }, step, false);
        return out;
    }

    // Straight parts with sharp corners (an L, a Z, a roof).
    QVector<int> keep { 0 };
    simplify(s, 0, int(s.size()) - 1, total * 0.03, keep);
    keep.push_back(int(s.size()) - 1);
    QVector<QPointF> corners;
    for (int i : std::as_const(keep))
        corners.push_back(s[i]);
    bool sharp = corners.size() >= 3 && corners.size() <= 6;
    for (int i = 1; sharp && i + 1 < corners.size(); ++i) {
        const QPointF d0 = corners[i] - corners[i - 1], d1 = corners[i + 1] - corners[i];
        sharp = std::abs(std::atan2(cross(d0, d1), QPointF::dotProduct(d0, d1))) > kPi * 40 / 180;
    }
    if (sharp) {
        const auto outline = densify(corners, step, false);
        if (meanError(s, outline) < total * 0.008) {
            out.kind = Kind::Corners;
            out.points = outline;
            return out;
        }
    }

    if (fitArc(s, total, step, out.points)) {
        out.kind = Kind::Arc;
        return out;
    }

    // One bend: a quadratic curve from end to end.
    double den = 0;
    QPointF control;
    for (int i = 1; i + 1 < s.size(); ++i) {
        const double t = double(i) / (s.size() - 1), u = 1 - t;
        control += (s[i] - a * (u * u) - b * (t * t)) * (2 * u * t);
        den += 4 * u * u * t * t;
    }
    control /= den;
    QVector<QPointF> curve;
    for (int i = 0; i < s.size(); ++i) {
        const double t = double(i) / (s.size() - 1), u = 1 - t;
        curve.push_back(a * (u * u) + control * (2 * u * t) + b * (t * t));
    }
    if (meanError(s, curve) < total * 0.025) {
        out.kind = Kind::Curve;
        out.points = curve;
    }
    return out;
}

} // namespace

Fit fit(const QVector<QPointF> &points, double pixel)
{
    if (points.size() < 3 || !(pixel > 0))
        return { };
    const double total = pathLength(points);
    if (!std::isfinite(total) || total < 12 * pixel)
        return { };
    const QVector<QPointF> s = resample(points, kSamples + 1);
    double l = s[0].x(), r = l, t = s[0].y(), b = t;
    for (const QPointF &p : s) {
        l = std::min(l, p.x());
        r = std::max(r, p.x());
        t = std::min(t, p.y());
        b = std::max(b, p.y());
    }
    const double diagonal = std::hypot(r - l, b - t);
    const double step = 3 * pixel;
    // The ends of a loop rarely meet exactly.
    if (length(s.last() - s.first()) < 0.14 * total && points.size() >= 8) {
        QVector<QPointF> loop = points;
        loop.push_back(points.first());
        return fitClosed(resample(loop, kSamples + 1), diagonal, step, pixel);
    }
    return fitOpen(s, total, step);
}

QString kindName(Kind k)
{
    const auto tr = [](const char *s) { return QCoreApplication::translate("wp::HoldShape", s); };
    switch (k) {
    case Kind::Line:
        return tr("Line");
    case Kind::Arc:
        return tr("Arc");
    case Kind::Curve:
        return tr("Curve");
    case Kind::Corners:
        return tr("Straight parts");
    case Kind::Ellipse:
        return tr("Ellipse");
    case Kind::Rectangle:
        return tr("Rectangle");
    case Kind::Polygon:
        return tr("Polygon");
    case Kind::None:
        break;
    }
    return { };
}

namespace {

// Read once: the pen asks for it at every movement.
int &cachedHoldTime()
{
    static int ms = std::clamp(
        QSettings().value(QStringLiteral("drawing/holdTimeMs"), 550).toInt(), 200, 2000);
    return ms;
}

} // namespace

int holdTimeMs()
{
    return cachedHoldTime();
}

void setHoldTimeMs(int ms)
{
    cachedHoldTime() = std::clamp(ms, 200, 2000);
    QSettings().setValue(QStringLiteral("drawing/holdTimeMs"), cachedHoldTime());
}

} // namespace holdshape

HoldShape::HoldShape(QObject *parent)
    : QObject(parent)
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &HoldShape::paused);
}

void HoldShape::begin(const QPointF &pos, double pixel, bool enabled)
{
    end();
    m_armed = enabled;
    m_pixel = std::max(1e-6, pixel);
    m_last = pos;
    m_path = { pos };
    if (m_armed)
        m_timer.start(holdshape::holdTimeMs());
}

bool HoldShape::move(const QPointF &pos)
{
    if (m_held) {
        const QPointF from = m_grab - m_pivot, to = pos - m_pivot;
        const double a = std::hypot(from.x(), from.y()), b = std::hypot(to.x(), to.y());
        if (a > 4 * m_pixel) {
            // A little play so that a resting hand does not disturb the shape.
            const bool still = QLineF(pos, m_rest).length() < 3 * m_pixel;
            m_scale = still ? 1.0 : std::max(0.05, b / a);
            m_angle = still ? 0.0 : std::atan2(to.y(), to.x()) - std::atan2(from.y(), from.x());
        }
        m_last = pos;
        emit changed();
        return true;
    }
    if (m_armed && pos != m_path.last())
        m_path.push_back(pos);
    if (m_armed && QLineF(m_last, pos).length() > 2.5 * m_pixel) {
        // Tiny tablet jitter must not keep resetting the pause.
        m_last = pos;
        m_timer.start(holdshape::holdTimeMs());
    }
    return false;
}

void HoldShape::end()
{
    m_timer.stop();
    m_armed = false;
    m_held = false;
    m_fit = { };
    m_path.clear();
    m_scale = 1.0;
    m_angle = 0.0;
}

bool HoldShape::snap(const QVector<StrokePoint> &stroke)
{
    if (!m_armed || m_held || stroke.isEmpty())
        return false;
    QVector<float> pressure;
    for (const StrokePoint &p : stroke) {
        pressure.push_back(p.pressure);
    }
    m_fit = holdshape::fit(m_path, m_pixel);
    if (!m_fit.isValid())
        return false;
    std::sort(pressure.begin(), pressure.end());
    m_pen = stroke.at(stroke.size() / 2);
    m_pen.pressure = pressure.at(pressure.size() / 2);
    m_rest = m_last;
    // The end of a straight line stays under the pen.
    m_grab = m_fit.kind == holdshape::Kind::Line ? m_fit.points.last() : m_last;
    if (m_fit.closed) {
        QPointF sum;
        for (const QPointF &p : std::as_const(m_fit.points))
            sum += p;
        m_pivot = sum / double(m_fit.points.size());
    } else {
        m_pivot = m_fit.points.first();
    }
    m_held = true;
    emit changed();
    return true;
}

QVector<StrokePoint> HoldShape::points() const
{
    QTransform t;
    t.translate(m_pivot.x(), m_pivot.y());
    t.rotateRadians(m_angle);
    t.scale(m_scale, m_scale);
    t.translate(-m_pivot.x(), -m_pivot.y());
    QVector<StrokePoint> out;
    out.reserve(m_fit.points.size());
    for (const QPointF &p : m_fit.points) {
        StrokePoint s = m_pen;
        s.pos = t.map(p);
        out.push_back(s);
    }
    return out;
}

} // namespace wp
