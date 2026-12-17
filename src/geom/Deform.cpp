#include "geom/Deform.h"

#include <QtMath>

#include <algorithm>
#include <cmath>

namespace wp::geom {

QPointF puppetPoint(QPointF point, const QVector<Pin> &pins)
{
    if (pins.isEmpty())
        return point;
    double total = 0;
    QPointF a, b;
    for (const auto &pin : pins) {
        const auto d = pin.source - point;
        const double distance = QPointF::dotProduct(d, d);
        if (distance < 1e-12)
            return pin.target;
        const double weight = 1. / distance;
        total += weight;
        a += pin.source * weight;
        b += pin.target * weight;
    }
    a /= total;
    b /= total;
    double dot = 0, cross = 0;
    for (const auto &pin : pins) {
        const auto d = pin.source - point;
        const auto v = pin.source - a, w = pin.target - b;
        const double weight = 1. / QPointF::dotProduct(d, d);
        dot += weight * QPointF::dotProduct(v, w);
        cross += weight * (v.x() * w.y() - v.y() * w.x());
    }
    const double norm = std::hypot(dot, cross);
    const auto p = point - a;
    if (norm < 1.e-12)
        return b + p;
    return b + QPointF(dot * p.x() - cross * p.y(), cross * p.x() + dot * p.y()) / norm;
}

MeshGrid puppetGrid(QRectF bounds, const QVector<Pin> &pins)
{
    auto grid = MeshGrid::regular(bounds, 32, 32);
    if (std::all_of(pins.begin(), pins.end(), [](const auto &p) { return p.source == p.target; }))
        return grid;
    for (auto &point : grid.points)
        point = puppetPoint(point, pins);
    return grid;
}

namespace {
    QRgb bilinear(const QImage &src, double x, double y)
    {
        const int u = qFloor(x), v = qFloor(y);
        if (u < 0 || v < 0 || u + 1 >= src.width() || v + 1 >= src.height())
            return 0;
        const auto *a = reinterpret_cast<const QRgb *>(src.constScanLine(v)) + u;
        const auto *b = reinterpret_cast<const QRgb *>(src.constScanLine(v + 1)) + u;
        const double tx = x - u, ty = y - v;
        auto mix = [&](int shift) {
            const double top = ((a[0] >> shift) & 255) * (1 - tx) + ((a[1] >> shift) & 255) * tx;
            const double bottom = ((b[0] >> shift) & 255) * (1 - tx) + ((b[1] >> shift) & 255) * tx;
            return qRound(top * (1 - ty) + bottom * ty);
        };
        return qRgba(mix(16), mix(8), mix(0), mix(24));
    }
}

bool liquifyDab(BitmapCanvas &canvas, QPointF centre, QPointF delta, double radius, double strength,
    LiquifyMode mode)
{
    if (canvas.image.format() != QImage::Format_ARGB32_Premultiplied || !(canvas.scale > 0)
        || !(radius > 0) || radius / canvas.scale > 2048 || !std::isfinite(strength)
        || !std::isfinite(centre.x()) || !std::isfinite(centre.y()) || !std::isfinite(delta.x())
        || !std::isfinite(delta.y()) || strength == 0
        || (mode == LiquifyMode::Push && delta.isNull()))
        return false;
    strength = std::clamp(strength, -1., 1.);
    const QRectF footprint(centre - QPointF(radius, radius), QSizeF(radius * 2, radius * 2));
    if (!footprint.intersects(canvas.bounds()))
        return false;
    if (!canvas.ensureCovers(footprint) || !canvas.bounds().contains(footprint))
        return false;
    const auto c = canvas.toPixel(centre);
    const auto r = radius / canvas.scale;
    const QRect rect = QRectF(c - QPointF(r, r), QSizeF(r * 2, r * 2))
                           .toAlignedRect()
                           .intersected(canvas.image.rect());
    // Copy just the dab and interpolation margin, never a full canvas per input sample.
    const auto sourceArea = rect.adjusted(-2, -2, 2, 2);
    const auto src = canvas.image.copy(sourceArea);
    if (src.isNull())
        return false;
    delta /= canvas.scale;
    const double len = std::hypot(delta.x(), delta.y());
    if (len > r * .45)
        delta *= r * .45 / len;
    bool changed = false;
    for (int y = rect.top(); y <= rect.bottom(); ++y) {
        auto *dst = reinterpret_cast<QRgb *>(canvas.image.scanLine(y));
        for (int x = rect.left(); x <= rect.right(); ++x) {
            const auto d = QPointF(x + .5, y + .5) - c;
            const double t = 1 - QPointF::dotProduct(d, d) / (r * r);
            if (t <= 0)
                continue;
            const double k = strength * t * t;
            QPointF offset;
            switch (mode) {
            case LiquifyMode::Push:
                offset = -delta * k;
                break;
            case LiquifyMode::Pinch:
                offset = d * (k * .35);
                break;
            case LiquifyMode::Expand:
                offset = -d * (k * .35);
                break;
            case LiquifyMode::Twirl: {
                const double a = -k * .55, cs = std::cos(a) - 1, sn = std::sin(a);
                offset = { cs * d.x() - sn * d.y(), sn * d.x() + cs * d.y() };
                break;
            }
            }
            const auto value = bilinear(
                src, x - sourceArea.left() + offset.x(), y - sourceArea.top() + offset.y());
            if (dst[x] != value) {
                changed = true;
                dst[x] = value;
            }
        }
    }
    return changed;
}

} // namespace wp::geom
