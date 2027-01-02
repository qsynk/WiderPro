#include "render/brush/PencilLine.h"

#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace wp {

namespace {

    // The outline around two circles of different size.
    QPainterPath capsule(const QPointF &a, double ra, const QPointF &b, double rb)
    {
        QPainterPath path;
        const QPointF d = b - a;
        const double length = std::hypot(d.x(), d.y());
        if (length <= std::abs(ra - rb) + 1e-9) { // One circle holds the other
            const bool first = ra >= rb;
            path.addEllipse(first ? a : b, std::max(ra, rb), std::max(ra, rb));
            return path;
        }
        // The straight sides touch the circles at this angle from the line.
        const double along = std::atan2(d.y(), d.x());
        const double side = std::acos((ra - rb) / length);
        // Qt counts angles in degrees and against the clock.
        const auto degrees = [](double r) { return -r * 180 / std::numbers::pi; };
        const QRectF ca(a.x() - ra, a.y() - ra, 2 * ra, 2 * ra), cb(b.x() - rb, b.y() - rb, 2 * rb, 2 * rb);
        path.arcMoveTo(ca, degrees(along + side));
        path.arcTo(ca, degrees(along + side), degrees(2 * std::numbers::pi - 2 * side)); // Behind a
        path.arcTo(cb, degrees(along - side), degrees(2 * side)); // In front of b
        path.closeSubpath();
        return path;
    }

} // namespace

void paintPencilPiece(BitmapCanvas &canvas, const QPointF &a, double widthA, const QPointF &b,
    double widthB, const QColor &color, QPainter::CompositionMode mode)
{
    const double pad = std::max(widthA, widthB) + 2;
    canvas.ensureCovers(QRectF(QPointF(std::min(a.x(), b.x()) - pad, std::min(a.y(), b.y()) - pad),
        QPointF(std::max(a.x(), b.x()) + pad, std::max(a.y(), b.y()) + pad)));
    if (canvas.isNull())
        return;
    QPainter p(&canvas.edit());
    p.setRenderHint(QPainter::Antialiasing);
    p.setCompositionMode(mode);
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawPath(capsule(canvas.toPixel(a), std::max(1.0, widthA / canvas.scale) / 2,
        canvas.toPixel(b), std::max(1.0, widthB / canvas.scale) / 2));
}

} // namespace wp
