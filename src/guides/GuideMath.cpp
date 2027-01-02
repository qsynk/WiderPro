#include "guides/GuideMath.h"
#include "guides/ShapeRulers.h"
#include "core/Layer.h"

#include <QLineF>
#include <QPainterPath>
#include <QtMath>

#include <algorithm>
#include <cmath>

namespace wp::guides {

namespace {

    QPointF dirFromAngle(double deg)
    {
        const double r = qDegreesToRadians(deg);
        return QPointF(std::cos(r), std::sin(r));
    }

    QPointF unit(const QPointF &v)
    {
        const double l = std::hypot(v.x(), v.y());
        return l > 1e-9 ? v / l : QPointF(1, 0);
    }

    double dot(const QPointF &a, const QPointF &b)
    {
        return a.x() * b.x() + a.y() * b.y();
    }

    // Candidate drawing directions offered by one guide at `start`.
    QVector<QPointF> directions(const Guide &g, const QPointF &start)
    {
        QVector<QPointF> dirs;
        switch (g.type) {
        case Guide::Type::Ruler:
            dirs << dirFromAngle(g.angle);
            // And the angles a fixed step apart, as a set square gives.
            if (g.angleStep >= 1)
                for (double a = g.angleStep; a < 180 - 1e-6; a += g.angleStep)
                    dirs << dirFromAngle(g.angle + a);
            break;
        case Guide::Type::SquareGrid:
            dirs << dirFromAngle(g.angle) << dirFromAngle(g.angle + 90);
            break;
        case Guide::Type::Isometric:
            dirs << dirFromAngle(-g.angle) << dirFromAngle(180 + g.angle) << QPointF(0, 1);
            break;
        case Guide::Type::Perspective1:
            dirs << QPointF(1, 0) << QPointF(0, 1) << unit(g.vp1 - start);
            break;
        case Guide::Type::Perspective2:
            dirs << QPointF(0, 1) << unit(g.vp1 - start) << unit(g.vp2 - start);
            break;
        case Guide::Type::Perspective3Bird:
        case Guide::Type::Perspective3Worm:
            dirs << unit(g.vp1 - start) << unit(g.vp2 - start) << unit(g.vp3 - start);
            break;
        default:
            break;
        }
        return dirs;
    }

    void drawLineThrough(QPainter &p, const QPointF &a, const QPointF &dir, const QRectF &view)
    {
        const double big = 4.0 * (view.width() + view.height());
        p.drawLine(QLineF(a - dir * big, a + dir * big));
    }


    // Clips the ray from `from` along `dir` (unit) to `rect` (Liang-Barsky).
    bool clipRay(const QPointF &from, const QPointF &dir, const QRectF &rect, QLineF *out)
    {
        double t0 = 0.0, t1 = 1e9;
        auto clip = [&](double p, double q) {
            if (std::abs(p) < 1e-12)
                return q >= 0;
            const double r = q / p;
            if (p < 0) {
                if (r > t1)
                    return false;
                t0 = std::max(t0, r);
            } else {
                if (r < t0)
                    return false;
                t1 = std::min(t1, r);
            }
            return true;
        };
        if (!clip(-dir.x(), from.x() - rect.left()) || !clip(dir.x(), rect.right() - from.x())
            || !clip(-dir.y(), from.y() - rect.top()) || !clip(dir.y(), rect.bottom() - from.y()))
            return false;
        if (t1 <= t0)
            return false;
        *out = QLineF(from + dir * t0, from + dir * t1);
        return true;
    }

    // Draws a clean fan of lines converging on `vp` (view coordinates), clipped to the view.
    void drawFan(QPainter &p, const QPointF &vp, const QRectF &view)
    {
        constexpr double stepDeg = 4.0;
        const QRectF r = view.adjusted(-2, -2, 2, 2);
        double lo = -180.0, hi = 180.0;
        if (!r.contains(vp)) {
            // Only the angles that reach the view matter.
            const QPointF c = r.center() - vp;
            const double mid = qRadiansToDegrees(std::atan2(c.y(), c.x()));
            double span = 0;
            const QPointF corners[] = { r.topLeft(), r.topRight(), r.bottomLeft(), r.bottomRight() };
            for (const QPointF &k : corners) {
                double a = qRadiansToDegrees(std::atan2(k.y() - vp.y(), k.x() - vp.x())) - mid;
                while (a > 180)
                    a -= 360;
                while (a < -180)
                    a += 360;
                span = std::max(span, std::abs(a));
            }
            lo = mid - span - stepDeg;
            hi = mid + span + stepDeg;
        }
        for (double a = std::ceil(lo / stepDeg) * stepDeg; a < hi; a += stepDeg) {
            QLineF line;
            if (clipRay(vp, dirFromAngle(a), r, &line))
                p.drawLine(line);
        }
    }

} // namespace

void paint(QPainter &p, const QVector<Guide> &guides, const QTransform &stageToView,
    const QRectF &viewRect, bool showHandles)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    for (const Guide &g : guides) {
        if (!g.enabled)
            continue;
        p.save();
        if (!g.area.isEmpty()) {
            QPainterPath clip;
            clip.addRect(g.area);
            const auto boundary = stageToView.map(clip);
            if (showHandles) {
                p.setPen(QPen(g.color, 1, Qt::DotLine));
                p.setBrush(Qt::NoBrush);
                p.drawPath(boundary);
            }
            p.setClipPath(boundary, Qt::IntersectClip);
        }
        QColor c = g.color;
        c.setAlpha(150);
        QPen pen(c, 1);
        pen.setCosmetic(true);
        p.setPen(pen);
        const QPointF o = stageToView.map(g.origin);
        auto viewDir = [&](const QPointF &stageDir) {
            return unit(stageToView.map(g.origin + stageDir * 100.0) - o);
        };
        switch (g.type) {
        case Guide::Type::Ruler: {
            drawLineThrough(p, o, viewDir(dirFromAngle(g.angle)), viewRect);
            if (g.marks == Guide::Marks::None || g.spacing < 2)
                break;
            const QPointF along = dirFromAngle(g.angle);
            const QPointF across(-along.y(), along.x());
            const double scale = QLineF(o, stageToView.map(g.origin + along * 100.0)).length() / 100;
            if (g.spacing * scale < 4)
                break; // Too close together to be told apart
            const double reach = std::min(400.0,
                std::ceil((viewRect.width() + viewRect.height()) / (g.spacing * scale)) + 1);
            const double centre
                = std::floor(dot(stageToView.inverted().map(viewRect.center()) - g.origin, along)
                    / g.spacing);
            const auto mark = [&](double distance, double length) {
                const QPointF at = stageToView.map(g.origin + along * distance);
                const QPointF n = unit(stageToView.map(g.origin + along * distance + across * 100) - at);
                p.drawLine(QLineF(at - n * length, at + n * length));
            };
            for (double i = centre - reach; i <= centre + reach; ++i) {
                mark(i * g.spacing, 7);
                if (g.marks == Guide::Marks::Golden) {
                    mark((i + 0.381966) * g.spacing, 4);
                    mark((i + 0.618034) * g.spacing, 4);
                }
            }
            break;
        }
        case Guide::Type::SquareGrid:
        case Guide::Type::Isometric: {
            QColor faint = c;
            faint.setAlpha(60);
            QPen fp(faint, 1);
            fp.setCosmetic(true);
            p.setPen(fp);
            const QVector<QPointF> axes = g.type == Guide::Type::SquareGrid
                ? QVector<QPointF> { dirFromAngle(g.angle), dirFromAngle(g.angle + 90) }
                : QVector<QPointF> { dirFromAngle(-g.angle), dirFromAngle(180 + g.angle),
                      QPointF(0, 1) };
            const double spacing = std::max(4.0, g.spacing);
            const double reach = 4000;
            for (const QPointF &axis : axes) {
                const QPointF normal(-axis.y(), axis.x());
                for (int i = -int(reach / spacing); i <= int(reach / spacing); ++i) {
                    const QPointF base = g.origin + normal * (i * spacing);
                    p.drawLine(stageToView.map(QLineF(base - axis * reach, base + axis * reach)));
                }
            }
            break;
        }
        case Guide::Type::Perspective1:
        case Guide::Type::Perspective2:
        case Guide::Type::Perspective3Bird:
        case Guide::Type::Perspective3Worm: {
            // Horizon
            const QPointF h1 = stageToView.map(QPointF(-100000, g.horizonY));
            const QPointF h2 = stageToView.map(QPointF(100000, g.horizonY));
            p.drawLine(QLineF(h1, h2));
            QColor faint = c;
            faint.setAlpha(55);
            QPen fp(faint, 1);
            fp.setCosmetic(true);
            p.setPen(fp);
            QVector<QPointF> vps { g.vp1 };
            if (g.type != Guide::Type::Perspective1)
                vps << g.vp2;
            if (g.type == Guide::Type::Perspective3Bird || g.type == Guide::Type::Perspective3Worm)
                vps << g.vp3;
            for (const QPointF &vp : vps)
                drawFan(p, stageToView.map(vp), viewRect);
            break;
        }
        case Guide::Type::SymmetryRotation: {
            const int n = std::clamp(g.sectors, 2, Guide::maxSectors);
            p.setPen(QPen(c, 1, Qt::DashLine));
            for (int i = 0; i < n; ++i) {
                QLineF ray;
                if (clipRay(o, viewDir(dirFromAngle(g.angle + 360. * i / n)), viewRect, &ray))
                    p.drawLine(ray);
            }
            break;
        }
        case Guide::Type::SymmetryVertical:
        case Guide::Type::SymmetryHorizontal:
        case Guide::Type::SymmetryQuad: {
            QPen sp(c, 1.5, Qt::DashLine);
            sp.setCosmetic(true);
            p.setPen(sp);
            if (g.type != Guide::Type::SymmetryHorizontal)
                drawLineThrough(p, o, viewDir(dirFromAngle(g.angle + 90)), viewRect);
            if (g.type != Guide::Type::SymmetryVertical)
                drawLineThrough(p, o, viewDir(dirFromAngle(g.angle)), viewRect);
            break;
        }
        default:
            shape::paint(p, g, stageToView, viewRect);
            break;
        }
        p.restore();
        if (showHandles && !g.locked) {
            p.setBrush(g.color);
            p.setPen(QPen(Qt::white, 1));
            for (const QPointF &h : handles(g))
                p.drawEllipse(stageToView.map(h), 4.5, 4.5);
        }
    }
    p.restore();
}

QPointF constrain(const QVector<Guide> &guides, const QPointF &start, const QPointF &current)
{
    // A path ruler fixes the stroke position as well as its direction.
    // The last enabled path is the topmost one in the overlay.
    for (auto it = guides.crbegin(); it != guides.crend(); ++it)
        if (it->enabled && it->type >= Guide::Type::Ellipse && !it->isSymmetry()
            && it->appliesAt(start)
            && it->appliesAt(current)) {
            const auto projected = shape::project(*it, start, current);
            if (it->appliesAt(projected))
                return projected;
        }

    const QPointF delta = current - start;
    const double len = std::hypot(delta.x(), delta.y());
    if (len < 1e-6)
        return current;
    const QPointF want = delta / len;
    QPointF best;
    double bestScore = -1;
    for (const Guide &g : guides) {
        if (!g.enabled || g.isSymmetry() || !g.appliesAt(start) || !g.appliesAt(current))
            continue;
        for (const QPointF &d : directions(g, start)) {
            const double s = std::abs(dot(d, want));
            if (s > bestScore && g.appliesAt(start + d * dot(delta, d))) {
                bestScore = s;
                best = d;
            }
        }
    }
    if (bestScore < 0)
        return current;
    return start + best * dot(delta, best);
}

QVector<QTransform> symmetryTransforms(const QVector<Guide> &guides, const QPointF &start)
{
    QVector<QTransform> out;
    for (const Guide &g : guides) {
        if (!g.enabled || !g.isSymmetry() || !g.appliesAt(start))
            continue;
        if (g.type == Guide::Type::SymmetryRotation) {
            const int n = std::clamp(g.sectors, 2, Guide::maxSectors);
            for (int i = 1; i < n; ++i) {
                QTransform t;
                t.translate(g.origin.x(), g.origin.y());
                t.rotate(360. * i / n);
                t.translate(-g.origin.x(), -g.origin.y());
                out.append(t);
            }
            continue;
        }
        auto mirror = [&](double axisAngleDeg) {
            // Reflection across a line through origin with the given angle.
            QTransform t;
            t.translate(g.origin.x(), g.origin.y());
            t.rotate(axisAngleDeg);
            t.scale(1, -1);
            t.rotate(-axisAngleDeg);
            t.translate(-g.origin.x(), -g.origin.y());
            return t;
        };
        const QTransform vertical = mirror(g.angle + 90); // Mirror left <-> right
        const QTransform horizontal = mirror(g.angle); // Mirror top <-> bottom
        if (g.type == Guide::Type::SymmetryVertical)
            out << vertical;
        else if (g.type == Guide::Type::SymmetryHorizontal)
            out << horizontal;
        else
            out << vertical << horizontal << (vertical * horizontal);
    }
    return out;
}

QVector<Guide> forLayer(const QVector<Guide> &guides, const Layer *layer)
{
    QVector<Guide> out;
    out.reserve(guides.size());
    for (const Guide &g : guides) {
        bool holds = g.layer == 0;
        for (const Layer *l = layer; l && !holds; l = l->parent)
            holds = l->uid == g.layer;
        if (holds)
            out << g;
    }
    return out;
}

QVector<QPointF> handles(const Guide &g)
{
    switch (g.type) {
    case Guide::Type::Perspective1:
        return { g.vp1 };
    case Guide::Type::Perspective2:
        return { g.vp1, g.vp2 };
    case Guide::Type::Perspective3Bird:
    case Guide::Type::Perspective3Worm:
        return { g.vp1, g.vp2, g.vp3 };
    default: {
        QVector<QPointF> h { g.origin };
        const auto t = shape::placement(g);
        if (g.type == Guide::Type::Rectangle)
            h.append(t.map(g.radii));
        else if (g.isFigure()) {
            h.append(t.map(QPointF(g.radii.x(), 0)));
            if (g.type == Guide::Type::Ellipse)
                h.append(t.map(QPointF(0, g.radii.y())));
        } else if (g.isCurve()) {
            for (const auto &point : g.points)
                h.append(t.map(point));
        }
        return h;
    }
    }
}

void setHandle(Guide &g, int index, const QPointF &pos)
{
    switch (g.type) {
    case Guide::Type::Perspective1:
        g.vp1 = pos;
        g.horizonY = pos.y();
        break;
    case Guide::Type::Perspective2:
    case Guide::Type::Perspective3Bird:
    case Guide::Type::Perspective3Worm:
        if (index == 0) {
            g.vp1 = pos;
            g.horizonY = pos.y();
            g.vp2.setY(pos.y());
        } else if (index == 1) {
            g.vp2 = pos;
            g.horizonY = pos.y();
            g.vp1.setY(pos.y());
        } else {
            g.vp3 = pos;
        }
        break;
    default: {
        if (index == 0) {
            g.origin = pos;
            break;
        }
        const auto local = shape::placement(g).inverted().map(pos);
        if (g.isCurve() && index > 0 && index <= g.points.size())
            g.points[index - 1] = local;
        if (g.isFigure()) {
            if (index == 1)
                g.radii.setX(std::max(.01, std::abs(local.x())));
            if (g.type == Guide::Type::Circle)
                g.radii.setY(g.radii.x());
            else if (index == 2 || g.type == Guide::Type::Rectangle)
                g.radii.setY(std::max(.01, std::abs(local.y())));
        }
        break;
    }
    }
}

} // namespace wp::guides
