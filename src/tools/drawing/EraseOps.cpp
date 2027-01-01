#include "tools/drawing/EraseOps.h"

#include "geom/StrokeGeometry.h"

#include <QLineF>
#include <QPainter>
#include <QRadialGradient>

#include <algorithm>
#include <cmath>
#include <vector>

namespace wp::eraseops {

bool Filter::acceptsStroke(const VectorStroke &s) const
{
    switch (only) {
    case CurrentColour:
        return s.color == color;
    case AreasOnly:
        return false;
    default:
        return true;
    }
}

bool Filter::acceptsFill(const FillRegion &f) const
{
    switch (only) {
    case CurrentColour:
        return f.color == color;
    case LinesOnly:
        return false;
    default:
        return true;
    }
}

bool Filter::acceptsPixel(QRgb px) const
{
    if (only != CurrentColour)
        return true;
    const int a = qAlpha(px);
    if (a == 0)
        return false;
    const QRgb u = qUnpremultiply(px);
    return std::abs(qRed(u) - colour.red()) <= tolerance
        && std::abs(qGreen(u) - colour.green()) <= tolerance
        && std::abs(qBlue(u) - colour.blue()) <= tolerance;
}

namespace {

// True if any resampled centreline point of the stroke lies in `area`.
bool strokeTouches(const VectorStroke &s, const QPainterPath &area)
{
    if (!area.boundingRect().intersects(s.bounds()))
        return false;
    const QVector<StrokePoint> pts
        = geom::resamplePoints(s.points, std::clamp(double(s.width) / 4.0, 0.5, 3.0));
    for (const StrokePoint &p : pts)
        if (area.contains(p.pos))
            return true;
    return false;
}

} // namespace

bool eraseVectorArea(ArtContent &art, const QPainterPath &area, const Filter &filter,
    const PaletteList &palettes, bool showInvisible)
{
    const QRectF areaBounds = area.boundingRect();
    bool changed = false;

    QVector<VectorStroke> result;
    result.reserve(art.strokes.size());
    bool strokesChanged = false;
    for (const VectorStroke &s : std::as_const(art.strokes)) {
        const bool skip = palettes.isProtected(s.color)
            || (s.type == StrokeType::Invisible && !showInvisible) || !filter.acceptsStroke(s);
        if (skip || !strokeTouches(s, area)) {
            result.push_back(s);
            continue;
        }
        strokesChanged = true;
        result += geom::clipStroke(s, area, false);
    }
    if (strokesChanged) {
        art.strokes = result;
        changed = true;
    }

    QVector<FillRegion> fills;
    fills.reserve(art.fills.size());
    bool fillsChanged = false;
    for (const FillRegion &f : std::as_const(art.fills)) {
        if (palettes.isProtected(f.color) || !filter.acceptsFill(f)
            || !f.path.boundingRect().intersects(areaBounds) || !f.path.intersects(area)) {
            fills.push_back(f);
            continue;
        }
        FillRegion nf = f;
        nf.path = f.path.subtracted(area);
        nf.textSource = {};
        fillsChanged = true;
        const QRectF b = nf.path.boundingRect();
        if (nf.path.isEmpty() || (b.width() < 0.05 && b.height() < 0.05))
            continue; // Fully erased
        fills.push_back(nf);
    }
    if (fillsChanged) {
        art.fills = fills;
        changed = true;
    }
    return changed;
}

bool eraseWholeStrokes(ArtContent &art, const QPainterPath &area, const Filter &filter,
    const PaletteList &palettes, bool showInvisible)
{
    bool any = false;
    for (int i = int(art.strokes.size()) - 1; i >= 0; --i) {
        // A stroke the ordinary eraser would leave as it is was not touched.
        ArtContent alone;
        alone.strokes = { art.strokes[i] };
        if (eraseVectorArea(alone, area, filter, palettes, showInvisible)) {
            art.strokes.remove(i);
            any = true;
        }
    }
    return any;
}

bool eraseBitmapDab(BitmapCanvas &bm, const QPointF &localCentre, double localRadius,
    double hardness, const Filter &filter)
{
    if (bm.isNull())
        return false;
    const QPointF px = bm.toPixel(localCentre);
    const double pr = std::max(0.5, localRadius / bm.scale);
    if (filter.only != Filter::CurrentColour) {
        QPainter p(&bm.image);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setCompositionMode(QPainter::CompositionMode_DestinationOut);
        QRadialGradient g(px, pr);
        const QColor solid(0, 0, 0, 255);
        QColor edge = solid;
        edge.setAlpha(0);
        g.setColorAt(0.0, solid);
        g.setColorAt(std::clamp(hardness, 0.0, 0.99), solid);
        g.setColorAt(1.0, edge);
        p.setPen(Qt::NoPen);
        p.setBrush(g);
        p.drawEllipse(px, pr, pr);
        return true;
    }
    // Selective: scale down only the pixels that match the colour.
    const QRect r = QRectF(px.x() - pr, px.y() - pr, pr * 2, pr * 2)
                        .toAlignedRect()
                        .intersected(bm.image.rect());
    bool changed = false;
    const double hard = std::clamp(hardness, 0.0, 0.99);
    for (int y = r.top(); y <= r.bottom(); ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(bm.image.scanLine(y));
        for (int x = r.left(); x <= r.right(); ++x) {
            const double d = std::hypot(x + 0.5 - px.x(), y + 0.5 - px.y()) / pr;
            if (d >= 1.0 || !filter.acceptsPixel(line[x]))
                continue;
            const double w = d <= hard ? 1.0 : 1.0 - (d - hard) / (1.0 - hard);
            const double keep = 1.0 - w;
            const QRgb c = line[x];
            line[x] = qRgba(int(qRed(c) * keep + 0.5), int(qGreen(c) * keep + 0.5),
                int(qBlue(c) * keep + 0.5), int(qAlpha(c) * keep + 0.5));
            changed = true;
        }
    }
    return changed;
}

bool eraseBitmapArea(BitmapCanvas &bm, const QPainterPath &area, const Filter &filter)
{
    if (bm.isNull())
        return false;
    const QRectF pxBounds = QRectF(bm.toPixel(area.boundingRect().topLeft()),
        bm.toPixel(area.boundingRect().bottomRight()));
    const QRect r = pxBounds.toAlignedRect().intersected(bm.image.rect());
    bool changed = false;
    for (int y = r.top(); y <= r.bottom(); ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(bm.image.scanLine(y));
        for (int x = r.left(); x <= r.right(); ++x) {
            if (qAlpha(line[x]) == 0 || !filter.acceptsPixel(line[x]))
                continue;
            if (!area.contains(bm.toLocal(QPointF(x + 0.5, y + 0.5))))
                continue;
            line[x] = 0;
            changed = true;
        }
    }
    return changed;
}

// --- Segment eraser ------------------------------------------------------------

namespace {

struct Poly {
    QVector<StrokePoint> pts;
    std::vector<double> cum; // Arc length at each point
    double length() const { return cum.empty() ? 0.0 : cum.back(); }

    explicit Poly(const VectorStroke &s)
    {
        pts = s.points;
        if (s.closed && pts.size() > 1 && pts.first().pos != pts.last().pos)
            pts.push_back(pts.first());
        cum.assign(size_t(pts.size()), 0.0);
        for (int i = 1; i < pts.size(); ++i)
            cum[size_t(i)] = cum[size_t(i - 1)] + QLineF(pts[i - 1].pos, pts[i].pos).length();
    }

    StrokePoint at(double arc) const
    {
        arc = std::clamp(arc, 0.0, length());
        for (int i = 1; i < pts.size(); ++i) {
            if (arc <= cum[size_t(i)] || i == pts.size() - 1) {
                const double seg = cum[size_t(i)] - cum[size_t(i - 1)];
                const double t = seg > 1e-12 ? (arc - cum[size_t(i - 1)]) / seg : 0.0;
                StrokePoint r = pts[i - 1];
                r.pos = pts[i - 1].pos + (pts[i].pos - pts[i - 1].pos) * t;
                r.pressure = float(pts[i - 1].pressure + (pts[i].pressure - pts[i - 1].pressure) * t);
                return r;
            }
        }
        return pts.isEmpty() ? StrokePoint() : pts.first();
    }

    QVector<StrokePoint> slice(double a, double b) const
    {
        QVector<StrokePoint> out;
        out.push_back(at(a));
        for (int i = 0; i < pts.size(); ++i)
            if (cum[size_t(i)] > a + 1e-9 && cum[size_t(i)] < b - 1e-9)
                out.push_back(pts[i]);
        out.push_back(at(b));
        return out;
    }

    // Arc position of the point of the polyline closest to `p`; distance in *dist.
    double closestArc(const QPointF &p, double *dist) const
    {
        double best = 1e300, arc = 0;
        for (int i = 1; i < pts.size(); ++i) {
            const QPointF a = pts[i - 1].pos, b = pts[i].pos;
            const QPointF d = b - a;
            const double l2 = d.x() * d.x() + d.y() * d.y();
            double t = l2 > 1e-12 ? ((p.x() - a.x()) * d.x() + (p.y() - a.y()) * d.y()) / l2 : 0.0;
            t = std::clamp(t, 0.0, 1.0);
            const double dd = QLineF(p, a + d * t).length();
            if (dd < best) {
                best = dd;
                arc = cum[size_t(i - 1)] + t * std::sqrt(l2);
            }
        }
        if (dist)
            *dist = best;
        return arc;
    }
};

// Parameters (t along ab, u along cd) of the intersection of two segments.
bool segmentIntersection(const QPointF &a, const QPointF &b, const QPointF &c, const QPointF &d,
    double *t, double *u)
{
    const QPointF r = b - a, s = d - c;
    const double den = r.x() * s.y() - r.y() * s.x();
    if (std::abs(den) < 1e-12)
        return false;
    const QPointF qp = c - a;
    *t = (qp.x() * s.y() - qp.y() * s.x()) / den;
    *u = (qp.x() * r.y() - qp.y() * r.x()) / den;
    return *t >= 0.0 && *t <= 1.0 && *u >= 0.0 && *u <= 1.0;
}

void collectCuts(const Poly &poly, const VectorStroke &s, const Poly &other,
    const VectorStroke &o, bool self, std::vector<double> &cuts)
{
    for (int i = 1; i < poly.pts.size(); ++i) {
        for (int j = 1; j < other.pts.size(); ++j) {
            if (self && j <= i + 1)
                continue; // Neighbouring segments share a point
            double t = 0, u = 0;
            if (segmentIntersection(poly.pts[i - 1].pos, poly.pts[i].pos, other.pts[j - 1].pos,
                    other.pts[j].pos, &t, &u)) {
                const double seg = poly.cum[size_t(i)] - poly.cum[size_t(i - 1)];
                cuts.push_back(poly.cum[size_t(i - 1)] + t * seg);
                if (self) {
                    const double seg2 = other.cum[size_t(j)] - other.cum[size_t(j - 1)];
                    cuts.push_back(other.cum[size_t(j - 1)] + u * seg2);
                }
            }
        }
    }
    // Ends of the other stroke that touch this one (T junctions).
    if (!self && !o.closed && !other.pts.isEmpty()) {
        const double tol = (double(s.width) + double(o.width)) / 2.0 + 0.25;
        for (const StrokePoint &e : { other.pts.first(), other.pts.last() }) {
            double dist = 0;
            const double arc = poly.closestArc(e.pos, &dist);
            if (dist <= tol)
                cuts.push_back(arc);
        }
    }
}

} // namespace

bool eraseSegment(ArtContent &art, const QPointF &local, double tolerance, const Filter &filter,
    const PaletteList &palettes, bool showInvisible)
{
    // Pick the stroke nearest to the click.
    int hit = -1;
    double best = 1e300;
    for (int i = 0; i < art.strokes.size(); ++i) {
        const VectorStroke &s = art.strokes[i];
        if (s.points.size() < 1 || palettes.isProtected(s.color)
            || (s.type == StrokeType::Invisible && !showInvisible) || !filter.acceptsStroke(s))
            continue;
        const double d = geom::distanceToStroke(s, local);
        if (d <= std::max(tolerance, double(s.width) / 2.0) && d < best) {
            best = d;
            hit = i;
        }
    }
    if (hit < 0)
        return false;
    const VectorStroke target = art.strokes[hit];
    Poly poly(target);
    if (poly.pts.size() < 2) {
        art.strokes.removeAt(hit);
        return true;
    }

    std::vector<double> cuts;
    collectCuts(poly, target, poly, target, true, cuts);
    for (int i = 0; i < art.strokes.size(); ++i) {
        if (i == hit)
            continue;
        const VectorStroke &o = art.strokes[i];
        if (o.points.size() < 2 || (o.type == StrokeType::Invisible && !showInvisible))
            continue;
        collectCuts(poly, target, Poly(o), o, false, cuts);
    }

    double dist = 0;
    double click = poly.closestArc(local, &dist);
    double total = poly.length();
    Poly work = poly;
    std::sort(cuts.begin(), cuts.end());

    if (target.closed) {
        if (cuts.empty()) {
            art.strokes.removeAt(hit);
            return true;
        }
        // Rotate so the first cut becomes the start of an open polyline.
        const double c0 = cuts.front();
        QVector<StrokePoint> rotated = poly.slice(c0, total);
        const QVector<StrokePoint> tail = poly.slice(0, c0);
        rotated += tail.mid(1);
        VectorStroke tmp = target;
        tmp.points = rotated;
        tmp.closed = false;
        work = Poly(tmp);
        const auto wrap = [&](double v) { return v >= c0 ? v - c0 : v - c0 + total; };
        click = wrap(click);
        for (double &c : cuts)
            c = wrap(c);
        std::sort(cuts.begin(), cuts.end());
        total = work.length();
    }

    // Boundaries: ends plus cuts (deduplicated).
    std::vector<double> bounds { 0.0 };
    for (double c : cuts)
        if (c > bounds.back() + 1e-6 && c < total - 1e-6)
            bounds.push_back(c);
    bounds.push_back(total);

    size_t k = 0;
    while (k + 2 < bounds.size() && click > bounds[k + 1])
        ++k;
    const double a = bounds[k], b = bounds[k + 1];

    QVector<VectorStroke> replacement;
    auto piece = [&](double from, double to, bool keepUid) {
        if (to - from < 1e-6)
            return;
        VectorStroke p = target;
        p.points = work.slice(from, to);
        p.closed = false;
        if (!keepUid)
            p.uid = newUid();
        replacement.push_back(p);
    };
    piece(0, a, true);
    piece(b, total, replacement.isEmpty());

    art.strokes.removeAt(hit);
    for (int i = 0; i < replacement.size(); ++i)
        art.strokes.insert(hit + i, replacement[i]);
    return true;
}

} // namespace wp::eraseops
