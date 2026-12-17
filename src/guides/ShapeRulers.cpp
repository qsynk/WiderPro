#include "guides/ShapeRulers.h"

#include "geom/StrokeGeometry.h"

#include <QLineF>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <limits>

namespace wp::guides::shape {
namespace {
    using T = Guide::Type;

    QPainterPath pathFor(const Guide &g)
    {
        QPainterPath path;
        if (g.type == T::Rectangle)
            path.addRect(QRectF(-g.radii, g.radii));
        else if (g.isFigure())
            path.addEllipse(
                QPointF(), g.radii.x(), g.type == T::Circle ? g.radii.x() : g.radii.y());
        else if (g.isCurve()) {
            QVector<StrokePoint> points;
            points.reserve(g.points.size());
            for (const auto &p : g.points)
                points.append(StrokePoint { p });
            path = geom::centerlinePath(points, false, g.type != T::RulerPen);
        }
        return path;
    }

    // Keep the same copy selected for the entire stroke, including at intersections.
    QVector<QTransform> copies(const Guide &g)
    {
        QVector<QTransform> result { QTransform() };
        if (g.type == T::RadialCurve) {
            for (int i = 1; i < 12; ++i)
                result.append(QTransform().rotate(i * 30.));
        } else if (g.type == T::MultipleCurve || g.type == T::ParallelCurve) {
            for (int i = 1; i <= 5; ++i)
                for (int sign : { -1, 1 })
                    result.append(
                        QTransform::fromTranslate(0, sign * i * std::max(.01, g.spacing)));
        }
        return result;
    }

    QPointF nearest(const QPolygonF &line, const QPointF &p)
    {
        double best = std::numeric_limits<double>::infinity();
        QPointF out = p;
        for (int i = 1; i < line.size(); ++i) {
            const auto a = line[i - 1], d = line[i] - a;
            const double length2 = QPointF::dotProduct(d, d);
            if (length2 < 1.e-16)
                continue;
            const auto q = a + d * std::clamp(QPointF::dotProduct(p - a, d) / length2, 0., 1.);
            const double dist = QPointF::dotProduct(p - q, p - q);
            if (dist < best) {
                out = q;
                best = dist;
            }
        }
        return out;
    }
}

QTransform placement(const Guide &g)
{
    QTransform t;
    t.translate(g.origin.x(), g.origin.y());
    t.rotate(g.angle);
    return t;
}

void paint(QPainter &p, const Guide &g, const QTransform &stageToView, const QRectF &view)
{
    const auto t = placement(g) * stageToView;
    p.save();
    p.setBrush(Qt::NoBrush);
    if (g.type == T::RadialLine || g.type == T::ConcentricCircle) {
        const auto bounds = t.inverted().mapRect(view);
        const double reach = QLineF({ }, bounds.center()).length()
            + std::hypot(bounds.width(), bounds.height()) / 2.;
        if (g.type == T::RadialLine) {
            for (int i = 0; i < 36; ++i)
                p.drawLine(t.map(QLineF::fromPolar(reach, i * 10.)));
        } else {
            const double step = std::max(.01, g.spacing);
            const double stride = step * std::max(1., std::ceil(reach / (step * 128.)));
            for (int i = 1; i <= 128 && i * stride <= reach; ++i) {
                QPainterPath path;
                path.addEllipse(QPointF(), i * stride, i * stride);
                p.drawPath(t.map(path));
            }
        }
    } else {
        const auto path = pathFor(g);
        for (const auto &copy : copies(g))
            p.drawPath((copy * t).map(path));
    }
    p.restore();
}

QPointF project(const Guide &g, const QPointF &start, const QPointF &current)
{
    const auto t = placement(g);
    const auto inv = t.inverted();
    const auto a = inv.map(start), b = inv.map(current);
    if (g.type == T::RadialLine) {
        const double l2 = QPointF::dotProduct(a, a);
        return l2 < 1.e-12 ? current : t.map(a * (QPointF::dotProduct(a, b) / l2));
    }
    if (g.type == T::ConcentricCircle || g.type == T::Circle || g.type == T::Ellipse) {
        const double rx = g.type == T::ConcentricCircle ? std::hypot(a.x(), a.y()) : g.radii.x();
        const double ry = g.type == T::Ellipse ? g.radii.y() : rx;
        if (rx <= 0 || ry <= 0)
            return start;
        const double norm = std::hypot(b.x() / rx, b.y() / ry);
        return t.map(norm > 1.e-10 ? b / norm : QPointF(rx, 0));
    }
    // Flatten the same path that was painted, at subpixel tolerance.
    const auto lines = pathFor(g).toSubpathPolygons(QTransform::fromScale(4, 4));
    if (lines.isEmpty())
        return current;
    const QPolygonF &line = lines.front();
    auto onPath = [&](QPointF p) { return nearest(line, p * 4) / 4; };
    if (g.type == T::ParallelCurve) {
        const auto offset = a - onPath(a);
        return t.map(onPath(b - offset) + offset);
    }
    QTransform selected;
    double best = std::numeric_limits<double>::infinity();
    for (const auto &copy : copies(g)) {
        const auto local = copy.inverted().map(a);
        const auto dist = QLineF(local, onPath(local)).length();
        if (dist < best) {
            best = dist;
            selected = copy;
        }
    }
    return t.map(selected.map(onPath(selected.inverted().map(b))));
}
} // namespace wp::guides::shape
