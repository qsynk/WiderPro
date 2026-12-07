#include "guides/GuideMath.h"

#include <QLineF>
#include <QtMath>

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

} // namespace

void paint(QPainter &p, const QVector<Guide> &guides, const QTransform &stageToView,
    const QRectF &viewRect, bool showHandles)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    for (const Guide &g : guides) {
        if (!g.enabled)
            continue;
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
        case Guide::Type::Ruler:
            drawLineThrough(p, o, viewDir(dirFromAngle(g.angle)), viewRect);
            break;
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
            for (const QPointF &vp : vps) {
                const QPointF v = stageToView.map(vp);
                for (int i = 0; i < 36; ++i) {
                    const QPointF d = dirFromAngle(i * 10.0);
                    p.drawLine(QLineF(v, v + d * (viewRect.width() + viewRect.height()) * 3));
                }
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
        }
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
    const QPointF delta = current - start;
    const double len = std::hypot(delta.x(), delta.y());
    if (len < 1e-6)
        return current;
    const QPointF want = delta / len;
    QPointF best;
    double bestScore = -1;
    for (const Guide &g : guides) {
        if (!g.enabled || g.isSymmetry())
            continue;
        for (const QPointF &d : directions(g, start)) {
            const double s = std::abs(dot(d, want));
            if (s > bestScore) {
                bestScore = s;
                best = d;
            }
        }
    }
    if (bestScore < 0)
        return current;
    return start + best * dot(delta, best);
}

QVector<QTransform> symmetryTransforms(const QVector<Guide> &guides)
{
    QVector<QTransform> out;
    for (const Guide &g : guides) {
        if (!g.enabled || !g.isSymmetry())
            continue;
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
    default:
        return { g.origin };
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
    default:
        g.origin = pos;
        break;
    }
}

} // namespace wp::guides
