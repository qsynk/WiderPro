#include "geom/Snapping.h"

#include <algorithm>
#include <cmath>

namespace wp::snapping {

void Targets::addBox(const QRectF &box)
{
    xs << box.left() << box.center().x() << box.right();
    ys << box.top() << box.center().y() << box.bottom();
}

namespace {

    struct Found {
        double shift = 0;
        double line = 0;
        bool found = false;

        bool offer(double d, double at, double tolerance)
        {
            if (std::abs(d) > tolerance || (found && std::abs(d) >= std::abs(shift)))
                return false;
            shift = d;
            line = at;
            found = true;
            return true;
        }
    };

    // One direction, with the boxes turned so that it is always "along x".
    QRectF along(const QRectF &r, bool vertical)
    {
        return vertical ? QRectF(r.y(), r.x(), r.height(), r.width()) : r;
    }

    // The places where the gaps to the neighbours in this row are equal to each
    // other or to a gap that is already there.
    void spacing(const QRectF &moving, const QVector<QRectF> &boxes, bool vertical,
        double tolerance, Found &best, QVector<QLineF> &gaps)
    {
        QVector<QRectF> row;
        for (const QRectF &box : boxes) {
            const QRectF r = along(box, vertical);
            if (r.top() < moving.bottom() && r.bottom() > moving.top())
                row << r;
        }
        if (row.isEmpty() || row.size() > 200)
            return;
        std::sort(row.begin(), row.end(),
            [](const QRectF &a, const QRectF &b) { return a.left() < b.left(); });

        const double y = moving.center().y();
        const auto gap = [&](double from, double to) {
            return vertical ? QLineF(y, from, y, to) : QLineF(from, y, to, y);
        };
        const auto offer = [&](double left, std::initializer_list<QLineF> lines) {
            if (best.offer(left - moving.left(), left, tolerance)) {
                gaps = lines;
                best.line = std::nan(""); // Shown as gaps, not as a line
            }
        };
        const double w = moving.width();
        for (int i = 0; i + 1 < row.size(); ++i) {
            const QRectF &a = row[i];
            const QRectF &b = row[i + 1];
            const double free = b.left() - a.right();
            if (free <= 0)
                continue;
            // Between the two, with the same room on both sides.
            if (free > w) {
                const double left = a.right() + (free - w) / 2;
                offer(left, { gap(a.right(), left), gap(left + w, b.left()) });
            }
            // After the pair, or before it, as far as they are apart.
            offer(b.right() + free, { gap(a.right(), b.left()), gap(b.right(), b.right() + free) });
            offer(a.left() - free - w,
                { gap(a.left() - free, a.left()), gap(a.right(), b.left()) });
        }
    }

    Found nearestLine(const std::initializer_list<double> own, const QVector<double> &lines,
        double tolerance)
    {
        Found best;
        for (double target : lines)
            for (double value : own)
                best.offer(target - value, target, tolerance);
        return best;
    }

} // namespace

Snap snapMove(const QRectF &box, const QVector<QPointF> &points, const Targets &targets,
    double tolerance)
{
    Snap out;
    double best = tolerance * tolerance;
    for (const QPointF &p : points) {
        for (const QPointF &t : targets.points) {
            const QPointF d = t - p;
            const double q = QPointF::dotProduct(d, d);
            if (q <= best) {
                best = q;
                out.offset = d;
                out.point = t;
            }
        }
    }
    if (out.point)
        return out;

    for (const bool vertical : { false, true }) {
        const QRectF m = along(box, vertical);
        Found found = nearestLine({ m.left(), m.center().x(), m.right() },
            vertical ? targets.ys : targets.xs, tolerance);
        QVector<QLineF> gaps;
        // A line that is met exactly stays; equal gaps only win when nearer.
        spacing(m, targets.boxes, vertical, tolerance, found, gaps);
        if (!found.found)
            continue;
        if (vertical)
            out.offset.setY(found.shift);
        else
            out.offset.setX(found.shift);
        if (!std::isnan(found.line))
            (vertical ? out.y : out.x) = found.line;
        out.gaps += gaps;
    }
    return out;
}

Snap snapPoint(const QPointF &at, const Targets &targets, double tolerance)
{
    Targets lines = targets;
    lines.boxes.clear(); // A point has no gaps
    return snapMove(QRectF(at, QSizeF(0, 0)), { at }, lines, tolerance);
}

} // namespace wp::snapping
