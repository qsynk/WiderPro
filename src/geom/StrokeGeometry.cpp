#include "geom/StrokeGeometry.h"

#include <QLineF>
#include <QPainterPathStroker>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace wp::geom {

namespace {

    QPointF normalized(const QPointF &v)
    {
        const double len = std::hypot(v.x(), v.y());
        return len > 1e-9 ? v / len : QPointF(0, 0);
    }

    QPointF perp(const QPointF &v)
    {
        return QPointF(-v.y(), v.x());
    }

    StrokePoint lerp(const StrokePoint &a, const StrokePoint &b, double t)
    {
        StrokePoint p;
        p.pos = a.pos + (b.pos - a.pos) * t;
        p.pressure = float(a.pressure + (b.pressure - a.pressure) * t);
        p.tiltX = float(a.tiltX + (b.tiltX - a.tiltX) * t);
        p.tiltY = float(a.tiltY + (b.tiltY - a.tiltY) * t);
        return p;
    }

    bool hasVariableWidth(const VectorStroke &s)
    {
        if (s.minWidth >= s.width - 1e-3f)
            return false;
        for (const StrokePoint &p : s.points)
            if (p.pressure < 0.999f)
                return true;
        return false;
    }

    // Catmull-Rom subdivision of the centreline: `steps` points per segment.
    QVector<StrokePoint> densify(
        const QVector<StrokePoint> &pts, bool closed, double maxSpacing, bool smooth)
    {
        const int n = pts.size();
        if (n < 3 || !smooth) {
            QVector<StrokePoint> ring = pts;
            if (closed && n > 2)
                ring.push_back(pts.first());
            QVector<StrokePoint> out = resamplePoints(ring, maxSpacing);
            if (closed && out.size() > 1)
                out.removeLast();
            return out;
        }
        QVector<StrokePoint> out;
        auto at = [&](int i) -> const StrokePoint & {
            if (closed)
                return pts[(i % n + n) % n];
            return pts[std::clamp(i, 0, n - 1)];
        };
        const int segs = closed ? n : n - 1;
        for (int i = 0; i < segs; ++i) {
            const StrokePoint &p0 = at(i - 1), &p1 = at(i), &p2 = at(i + 1), &p3 = at(i + 2);
            const double len = QLineF(p1.pos, p2.pos).length();
            const int steps = std::clamp(int(std::ceil(len / maxSpacing)), 1, 64);
            for (int s = 0; s < steps; ++s) {
                const double t = double(s) / steps;
                const double t2 = t * t, t3 = t2 * t;
                StrokePoint q = lerp(p1, p2, t);
                q.pos = 0.5
                    * ((2 * p1.pos) + (-p0.pos + p2.pos) * t
                        + (2 * p0.pos - 5 * p1.pos + 4 * p2.pos - p3.pos) * t2
                        + (-p0.pos + 3 * p1.pos - 3 * p2.pos + p3.pos) * t3);
                out.push_back(q);
            }
        }
        if (!closed)
            out.push_back(pts.last());
        return out;
    }

} // namespace

double widthAt(const VectorStroke &s, double pressure)
{
    pressure = std::clamp(pressure, 0.0, 1.0);
    return std::max(0.05, double(s.minWidth) + (double(s.width) - double(s.minWidth)) * pressure);
}

QPainterPath centerlinePath(const QVector<StrokePoint> &pts, bool closed, bool smooth)
{
    QPainterPath path;
    const int n = pts.size();
    if (n == 0)
        return path;
    path.moveTo(pts[0].pos);
    if (n == 1) {
        path.lineTo(pts[0].pos + QPointF(0.01, 0));
        return path;
    }
    if (n == 2 || !smooth) {
        for (int i = 1; i < n; ++i)
            path.lineTo(pts[i].pos);
        if (closed)
            path.closeSubpath();
        return path;
    }
    auto at = [&](int i) -> QPointF {
        if (closed)
            return pts[(i % n + n) % n].pos;
        return pts[std::clamp(i, 0, n - 1)].pos;
    };
    const int segs = closed ? n : n - 1;
    for (int i = 0; i < segs; ++i) {
        const QPointF p0 = at(i - 1), p1 = at(i), p2 = at(i + 1), p3 = at(i + 2);
        const QPointF c1 = p1 + (p2 - p0) / 6.0;
        const QPointF c2 = p2 - (p3 - p1) / 6.0;
        path.cubicTo(c1, c2, p2);
    }
    if (closed)
        path.closeSubpath();
    return path;
}

QPainterPath strokeOutline(const VectorStroke &s)
{
    QPainterPath out;
    out.setFillRule(Qt::WindingFill);
    if (s.type == StrokeType::Invisible || s.points.isEmpty())
        return out;

    const bool closed = s.closed && s.points.size() > 2;

    if (s.points.size() == 1) {
        const double r = widthAt(s, s.points[0].pressure) / 2;
        out.addEllipse(s.points[0].pos, r, r);
        return out;
    }

    if (!hasVariableWidth(s)) {
        QPainterPathStroker stroker;
        stroker.setWidth(std::max(0.05, double(s.width)));
        stroker.setCapStyle(s.cap);
        stroker.setJoinStyle(s.join);
        QPainterPath result = stroker.createStroke(centerlinePath(s.points, closed, s.smooth));
        result.setFillRule(Qt::WindingFill);
        return result;
    }

    // Variable width: offset the densified centreline left and right.
    const double maxW = std::max(0.5, double(s.width));
    const QVector<StrokePoint> pts
        = densify(s.points, closed, std::clamp(maxW / 3.0, 0.5, 4.0), s.smooth);
    const int n = pts.size();
    if (n < 2)
        return out;

    QVector<QPointF> left(n), right(n);
    for (int i = 0; i < n; ++i) {
        QPointF dir;
        if (closed) {
            dir = normalized(pts[(i + 1) % n].pos - pts[(i - 1 + n) % n].pos);
        } else if (i == 0) {
            dir = normalized(pts[1].pos - pts[0].pos);
        } else if (i == n - 1) {
            dir = normalized(pts[n - 1].pos - pts[n - 2].pos);
        } else {
            dir = normalized(pts[i + 1].pos - pts[i - 1].pos);
        }
        if (dir.isNull())
            dir = QPointF(1, 0);
        const QPointF nrm = perp(dir) * (widthAt(s, pts[i].pressure) / 2.0);
        left[i] = pts[i].pos + nrm;
        right[i] = pts[i].pos - nrm;
    }

    if (closed) {
        QPolygonF outer(left), inner(right);
        out.addPolygon(outer);
        out.closeSubpath();
        // Inner ring reversed so the winding rule leaves the hole open.
        QPolygonF innerRev;
        for (int i = inner.size() - 1; i >= 0; --i)
            innerRev << inner[i];
        out.addPolygon(innerRev);
        out.closeSubpath();
        return out;
    }

    QPolygonF poly;
    poly.reserve(2 * n + 2);
    // Clockwise, as the discs at the ends and bends are: turned the other way
    // they would cancel each other out where they overlap.
    for (int i = 0; i < n; ++i)
        poly << right[i];
    for (int i = n - 1; i >= 0; --i)
        poly << left[i];
    out.addPolygon(poly);
    out.closeSubpath();

    // Round caps, plus round joins where the direction turns sharply.
    auto addDisc = [&](const StrokePoint &p) {
        const double r = widthAt(s, p.pressure) / 2.0;
        if (r > 0.05)
            out.addEllipse(p.pos, r, r);
    };
    if (s.cap == Qt::RoundCap) {
        addDisc(pts.first());
        addDisc(pts.last());
    }
    for (int i = 1; i + 1 < n; ++i) {
        const QPointF a = normalized(pts[i].pos - pts[i - 1].pos);
        const QPointF b = normalized(pts[i + 1].pos - pts[i].pos);
        if (a.x() * b.x() + a.y() * b.y() < 0.5) // turn sharper than 60 degrees
            addDisc(pts[i]);
    }
    return out;
}

QVector<StrokePoint> smoothPoints(
    const QVector<StrokePoint> &points, double strength, int iterations)
{
    if (points.size() < 3 || strength <= 0)
        return points;
    strength = std::clamp(strength, 0.0, 1.0);
    QVector<StrokePoint> cur = points;
    for (int it = 0; it < iterations; ++it) {
        QVector<StrokePoint> next = cur;
        for (int i = 1; i + 1 < cur.size(); ++i) {
            const QPointF avg = (cur[i - 1].pos + cur[i].pos * 2 + cur[i + 1].pos) / 4.0;
            next[i].pos = cur[i].pos + (avg - cur[i].pos) * strength;
        }
        cur = next;
    }
    return cur;
}

static void rdp(
    const QVector<StrokePoint> &pts, int first, int last, double tol, QVector<bool> &keep)
{
    if (last <= first + 1)
        return;
    double maxD = -1;
    int idx = first;
    for (int i = first + 1; i < last; ++i) {
        const double d = distanceToSegment(pts[i].pos, pts[first].pos, pts[last].pos);
        // Also keep points where pressure changes a lot.
        const double pd
            = std::abs(pts[i].pressure - (pts[first].pressure + pts[last].pressure) / 2) * 4 * tol;
        if (d + pd > maxD) {
            maxD = d + pd;
            idx = i;
        }
    }
    if (maxD > tol) {
        keep[idx] = true;
        rdp(pts, first, idx, tol, keep);
        rdp(pts, idx, last, tol, keep);
    }
}

QVector<StrokePoint> simplifyPoints(const QVector<StrokePoint> &points, double tolerance)
{
    if (points.size() < 3 || tolerance <= 0)
        return points;
    QVector<bool> keep(points.size(), false);
    keep.first() = keep.last() = true;
    rdp(points, 0, points.size() - 1, tolerance, keep);
    QVector<StrokePoint> out;
    for (int i = 0; i < points.size(); ++i)
        if (keep[i])
            out.push_back(points[i]);
    return out;
}

double polylineLength(const QVector<StrokePoint> &points)
{
    double len = 0;
    for (int i = 1; i < points.size(); ++i)
        len += QLineF(points[i - 1].pos, points[i].pos).length();
    return len;
}

QVector<StrokePoint> resamplePoints(const QVector<StrokePoint> &points, double spacing)
{
    if (points.size() < 2 || spacing <= 0)
        return points;
    QVector<StrokePoint> out;
    out.push_back(points.first());
    double carry = 0;
    for (int i = 1; i < points.size(); ++i) {
        const StrokePoint &a = points[i - 1];
        const StrokePoint &b = points[i];
        const double segLen = QLineF(a.pos, b.pos).length();
        if (segLen < 1e-9)
            continue;
        double d = spacing - carry;
        while (d <= segLen) {
            out.push_back(lerp(a, b, d / segLen));
            d += spacing;
        }
        carry = segLen - (d - spacing);
    }
    if (QLineF(out.last().pos, points.last().pos).length() > 1e-6)
        out.push_back(points.last());
    return out;
}

double distanceToSegment(const QPointF &p, const QPointF &a, const QPointF &b)
{
    const QPointF ab = b - a;
    const double len2 = ab.x() * ab.x() + ab.y() * ab.y();
    if (len2 < 1e-12)
        return QLineF(p, a).length();
    const double t = std::clamp(((p - a).x() * ab.x() + (p - a).y() * ab.y()) / len2, 0.0, 1.0);
    return QLineF(p, a + ab * t).length();
}

double distanceToStroke(const VectorStroke &s, const QPointF &p)
{
    if (s.points.isEmpty())
        return 1e30;
    if (s.points.size() == 1)
        return QLineF(p, s.points[0].pos).length();
    double best = 1e30;
    for (int i = 1; i < s.points.size(); ++i)
        best = std::min(best, distanceToSegment(p, s.points[i - 1].pos, s.points[i].pos));
    if (s.closed && s.points.size() > 2)
        best = std::min(best, distanceToSegment(p, s.points.last().pos, s.points.first().pos));
    return best;
}

bool hitStroke(const VectorStroke &s, const QPointF &p, double tolerance)
{
    if (!s.bounds().adjusted(-tolerance, -tolerance, tolerance, tolerance).contains(p))
        return false;
    return distanceToStroke(s, p) <= s.width / 2.0 + tolerance;
}

QVector<VectorStroke> clipStroke(const VectorStroke &s, const QPainterPath &area, bool keepInside)
{
    QVector<VectorStroke> pieces;
    if (s.points.isEmpty())
        return pieces;
    if (!area.boundingRect().intersects(s.bounds())) {
        if (!keepInside)
            pieces.push_back(s);
        return pieces;
    }
    QVector<StrokePoint> src = s.points;
    if (s.closed && src.size() > 2)
        src.push_back(src.first());
    const double spacing = std::clamp(double(s.width) / 4.0, 0.5, 3.0);
    const QVector<StrokePoint> pts = resamplePoints(src, spacing);

    // Nothing crosses the boundary: the stroke is kept whole (or dropped whole).
    const bool allKept = std::all_of(pts.begin(), pts.end(),
        [&](const StrokePoint &p) { return area.contains(p.pos) == keepInside; });
    if (allKept) {
        pieces.push_back(s);
        return pieces;
    }
    const bool noneKept = std::none_of(pts.begin(), pts.end(),
        [&](const StrokePoint &p) { return area.contains(p.pos) == keepInside; });
    if (noneKept)
        return pieces;

    QVector<StrokePoint> current;
    auto flush = [&]() {
        if (current.size() >= 2) {
            VectorStroke piece = s;
            piece.uid = pieces.isEmpty() ? s.uid : newUid();
            piece.closed = false;
            piece.points = simplifyPoints(current, 0.25);
            pieces.push_back(piece);
        }
        current.clear();
    };
    for (const StrokePoint &p : pts) {
        const bool inside = area.contains(p.pos);
        if (inside == keepInside)
            current.push_back(p);
        else
            flush();
    }
    flush();
    return pieces;
}

VectorStroke transformedStroke(const VectorStroke &s, const QTransform &t)
{
    VectorStroke out = s;
    for (StrokePoint &p : out.points)
        p.pos = t.map(p.pos);
    const double scale = std::sqrt(std::abs(t.determinant()));
    out.width = float(s.width * scale);
    out.minWidth = float(s.minWidth * scale);
    return out;
}

QVector<StrokePoint> rectanglePoints(const QRectF &r)
{
    QVector<StrokePoint> pts;
    for (const QPointF &p : { r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft() }) {
        StrokePoint sp;
        sp.pos = p;
        pts.push_back(sp);
    }
    return pts;
}

QVector<StrokePoint> ellipsePoints(const QRectF &r, int segments)
{
    if (segments <= 0) {
        const double perimeter = std::numbers::pi * (r.width() + r.height()) / 2;
        segments = std::clamp(int(perimeter / 6), 16, 256);
    }
    QVector<StrokePoint> pts;
    const QPointF c = r.center();
    for (int i = 0; i < segments; ++i) {
        const double a = 2 * std::numbers::pi * i / segments;
        StrokePoint sp;
        sp.pos = c + QPointF(std::cos(a) * r.width() / 2, std::sin(a) * r.height() / 2);
        pts.push_back(sp);
    }
    return pts;
}

} // namespace wp::geom
