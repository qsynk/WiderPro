#include "geom/VectorMagnet.h"

#include "geom/StrokeGeometry.h"

#include <QLineF>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace wp::geom {

std::optional<QPointF> nearestOnStrokes(
    const QVector<VectorStroke> &strokes, const QPointF &p, double radius, Uid ignoreUid)
{
    double best = radius;
    std::optional<QPointF> result;
    for (const VectorStroke &s : strokes) {
        if (s.points.isEmpty() || (ignoreUid && s.uid == ignoreUid))
            continue;
        if (!s.bounds().adjusted(-radius, -radius, radius, radius).contains(p))
            continue;
        QList<QPolygonF> polys;
        if (s.points.size() == 1) {
            polys.push_back(QPolygonF() << s.points.first().pos);
        } else {
            polys = centerlinePath(s.points, s.closed, s.smooth).toSubpathPolygons();
        }
        for (const QPolygonF &poly : polys) {
            for (int i = 0; i + 1 < poly.size(); ++i) {
                const QPointF a = poly[i], b = poly[i + 1];
                const QPointF ab = b - a;
                const double len2 = ab.x() * ab.x() + ab.y() * ab.y();
                double t = len2 > 0 ? ((p.x() - a.x()) * ab.x() + (p.y() - a.y()) * ab.y()) / len2 : 0;
                t = std::clamp(t, 0.0, 1.0);
                const QPointF q = a + ab * t;
                const double d = QLineF(p, q).length();
                if (d <= best) {
                    best = d;
                    result = q;
                }
            }
            if (poly.size() == 1 && QLineF(p, poly[0]).length() <= best) {
                best = QLineF(p, poly[0]).length();
                result = poly[0];
            }
        }
    }
    return result;
}

int snapEndsToLines(QVector<StrokePoint> &points, const QVector<VectorStroke> &strokes, double radius)
{
    if (points.size() < 2)
        return 0;
    int moved = 0;
    for (int idx : { 0, int(points.size()) - 1 }) {
        if (const auto q = nearestOnStrokes(strokes, points[idx].pos, radius)) {
            if (QLineF(*q, points[idx].pos).length() > 1e-9)
                ++moved;
            points[idx].pos = *q;
        }
    }
    return moved;
}

QVector<StrokePoint> postCorrect(
    const QVector<StrokePoint> &points, double strength, double unitsPerPixel)
{
    strength = std::clamp(strength, 0.0, 1.0);
    if (points.size() < 3 || strength <= 0)
        return points;
    const QPointF first = points.first().pos, last = points.last().pos;
    QVector<StrokePoint> out = simplifyPoints(points, strength * unitsPerPixel);
    out = smoothPoints(out, strength, 2);
    if (out.size() >= 2) {
        out.first().pos = first;
        out.last().pos = last;
    }
    return out;
}

void applyMagnet(QVector<StrokePoint> &points, const QVector<VectorStroke> &others,
    const MagnetSettings &s, double viewScale, double drawingScale)
{
    const double unitsPerPixel = 1.0 / std::max(1e-9, viewScale * drawingScale);
    if (s.postCorrection)
        points = postCorrect(points, s.correctionStrength, 2.0 * unitsPerPixel);
    if (s.snapEnds)
        snapEndsToLines(points, others, s.snapRadius * unitsPerPixel);
}

} // namespace wp::geom
