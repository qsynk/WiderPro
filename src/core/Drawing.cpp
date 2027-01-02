#include "core/Drawing.h"

#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>
#include <QLineF>
#include <QLinearGradient>
#include <QPainter>
#include <QRadialGradient>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace wp {

QBrush FillGradient::brush(const QRectF &box) const
{
    const auto at = [&box](const QPointF &p) {
        return QPointF(box.x() + p.x() * box.width(), box.y() + p.y() * box.height());
    };
    const QPointF a = at(from), b = at(to);
    if (radial) {
        QRadialGradient g(a, std::max(1e-6, QLineF(a, b).length()));
        g.setStops(stops);
        return g;
    }
    QLinearGradient g(a, b);
    g.setStops(stops);
    return g;
}

FillGradient FillGradient::across(
    const QRectF &box, bool radial, const QPointF &from, const QPointF &to, QGradientStops stops)
{
    const auto part = [&box](const QPointF &p) {
        return QPointF(box.width() > 0 ? (p.x() - box.x()) / box.width() : 0,
            box.height() > 0 ? (p.y() - box.y()) / box.height() : 0);
    };
    return { radial, part(from), part(to), std::move(stops) };
}

namespace {
    // Widens [low, high] to where a cubic curve goes beyond its ends.
    void reach(double a, double b, double c, double d, double &low, double &high)
    {
        // Mostly the whole curve is inside already.
        if (std::min(b, c) >= low && std::max(b, c) <= high)
            return;
        // Where its slope is nought.
        const double p = d - a + 3 * (b - c), q = 2 * (a - 2 * b + c), r = b - a;
        double at[2] { -1, -1 };
        if (std::abs(p) < 1e-12) {
            if (std::abs(q) > 1e-12)
                at[0] = -r / q;
        } else if (const double root = q * q - 4 * p * r; root >= 0) {
            at[0] = (-q + std::sqrt(root)) / (2 * p);
            at[1] = (-q - std::sqrt(root)) / (2 * p);
        }
        for (const double t : at) {
            if (!(t > 0 && t < 1))
                continue;
            const double u = 1 - t, v = u * u * u * a + 3 * u * u * t * b + 3 * u * t * t * c + t * t * t * d;
            low = std::min(low, v);
            high = std::max(high, v);
        }
    }
}

QRectF VectorStroke::bounds() const
{
    if (points.isEmpty())
        return {};
    double minX = points[0].pos.x(), maxX = minX;
    double minY = points[0].pos.y(), maxY = minY;
    for (const StrokePoint &p : points) {
        minX = std::min(minX, p.pos.x());
        maxX = std::max(maxX, p.pos.x());
        minY = std::min(minY, p.pos.y());
        maxY = std::max(maxY, p.pos.y());
    }
    if (smooth && points.size() > 2) {
        // Between its points the line swings out (geom::centerlinePath).
        const qsizetype n = points.size();
        const auto at = [&](qsizetype i) {
            return points[closed ? (i + n) % n : std::clamp<qsizetype>(i, 0, n - 1)].pos;
        };
        for (qsizetype i = 0; i < (closed ? n : n - 1); ++i) {
            const QPointF p0 = at(i - 1), p1 = at(i), p2 = at(i + 1), p3 = at(i + 2);
            const QPointF c1 = p1 + (p2 - p0) / 6, c2 = p2 - (p3 - p1) / 6;
            reach(p1.x(), c1.x(), c2.x(), p2.x(), minX, maxX);
            reach(p1.y(), c1.y(), c2.y(), p2.y(), minY, maxY);
        }
    }
    const double r = std::max(0.5, width * modifiers.thickness * 0.5) + modifiers.boil;
    return QRectF(QPointF(minX - r, minY - r), QPointF(maxX + r, maxY + r));
}

QRectF BitmapCanvas::bounds() const
{
    if (isNull())
        return {};
    return QRectF(origin, QSizeF(width() * scale, height() * scale));
}

bool BitmapCanvas::ensureCovers(const QRectF &area)
{
    if (area.isEmpty() || !std::isfinite(area.left()) || !std::isfinite(area.top())
        || !std::isfinite(area.right()) || !std::isfinite(area.bottom()))
        return !isNull();
    if (!load())
        return false; // The packed picture stays as it is
    // Grow in generous blocks to avoid reallocating on every dab.
    constexpr int kBlock = 256;
    QRectF want = area;
    if (!isNull())
        want = want.united(bounds());
    if (!isNull() && bounds().contains(area))
        return true;

    const double left = std::floor(want.left() / (kBlock * scale)) * kBlock * scale;
    const double top = std::floor(want.top() / (kBlock * scale)) * kBlock * scale;
    const double right = std::ceil(want.right() / (kBlock * scale)) * kBlock * scale;
    const double bottom = std::ceil(want.bottom() / (kBlock * scale)) * kBlock * scale;
    const double wd = std::max(1.0, std::round((right - left) / scale));
    const double hd = std::max(1.0, std::round((bottom - top) / scale));
    constexpr double kMaxPixels = 64.0 * 1024 * 1024; // 256 MB of ARGB32
    if (wd * hd > kMaxPixels || wd > 32767 || hd > 32767)
        return !isNull();
    const int w = int(wd), h = int(hd);

    // Memory that comes zeroed (clear pixels): the parts nothing is ever
    // painted on are not even touched.
    auto *pixels = static_cast<uchar *>(std::calloc(size_t(w) * size_t(h), 4));
    if (!pixels)
        return !isNull();
    QImage grown(pixels, w, h, qsizetype(w) * 4, QImage::Format_ARGB32_Premultiplied,
        [](void *memory) { std::free(memory); }, pixels);
    if (grown.isNull()) {
        std::free(pixels);
        return !isNull();
    }
    if (!isNull()) {
        const QPointF offset = (origin - QPointF(left, top)) / scale;
        const QPoint at(int(std::round(offset.x())), int(std::round(offset.y())));
        const QImage &old = image();
        const QRect part = QRect(at, old.size()) & grown.rect();
        if (old.format() == grown.format()) {
            const auto rows = [&](int from, int to) {
                for (int y = from; y < to; ++y)
                    std::memcpy(pixels + size_t(y) * size_t(w) * 4 + size_t(part.x()) * 4,
                        old.constScanLine(y - at.y()) + size_t(part.x() - at.x()) * 4,
                        size_t(part.width()) * 4);
            };
            // A large picture grows under the pen: every core takes a share.
            const int shares = qint64(part.width()) * part.height() > (1 << 21)
                ? std::clamp(int(std::thread::hardware_concurrency()), 1, 4)
                : 1;
            std::vector<std::thread> others;
            for (int i = 1; i < shares; ++i)
                others.emplace_back(rows, part.top() + part.height() * i / shares,
                    part.top() + part.height() * (i + 1) / shares);
            rows(part.top(), part.top() + part.height() / shares);
            for (std::thread &t : others)
                t.join();
        } else {
            QPainter p(&grown);
            p.drawImage(at, old);
        }
    }
    setImage(grown);
    origin = QPointF(left, top);
    return true;
}

bool ArtContent::isEmpty() const
{
    return fills.isEmpty() && strokes.isEmpty() && bitmap.isNull();
}

QRectF ArtContent::bounds() const
{
    QRectF r;
    for (const FillRegion &f : fills)
        r = r.united(f.path.boundingRect());
    for (const VectorStroke &s : strokes)
        if (s.type != StrokeType::Invisible)
            r = r.united(s.bounds());
    if (!bitmap.isNull())
        r = r.united(bitmap.bounds());
    return r;
}

void ArtContent::clear()
{
    fills.clear();
    strokes.clear();
    bitmap = BitmapCanvas();
}

VectorStroke *ArtContent::findStroke(Uid uid)
{
    for (VectorStroke &s : strokes)
        if (s.uid == uid)
            return &s;
    return nullptr;
}

FillRegion *ArtContent::findFill(Uid uid)
{
    for (FillRegion &f : fills)
        if (f.uid == uid)
            return &f;
    return nullptr;
}

QString drawingMarkShortName(DrawingMark mark)
{
    switch (mark) {
    case DrawingMark::Key:
        return QStringLiteral("K");
    case DrawingMark::Breakdown:
        return QStringLiteral("B");
    case DrawingMark::InBetween:
        return QStringLiteral("I");
    case DrawingMark::None:
        break;
    }
    return {};
}

bool Drawing::isEmpty() const
{
    for (const ArtContent &a : art)
        if (!a.isEmpty())
            return false;
    for (const auto &kv : subArt)
        if (!kv.second.isEmpty())
            return false;
    return true;
}

QRectF Drawing::bounds() const
{
    QRectF r;
    for (const ArtContent &a : art)
        r = r.united(a.bounds());
    for (const auto &kv : subArt)
        r = r.united(kv.second.bounds());
    return r;
}

} // namespace wp
