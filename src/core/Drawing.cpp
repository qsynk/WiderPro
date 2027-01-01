#include "core/Drawing.h"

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
    const double r = std::max(0.5, width * modifiers.thickness * 0.5) + modifiers.boil;
    return QRectF(QPointF(minX - r, minY - r), QPointF(maxX + r, maxY + r));
}

QRectF BitmapCanvas::bounds() const
{
    if (image.isNull())
        return {};
    return QRectF(origin, QSizeF(image.width() * scale, image.height() * scale));
}

bool BitmapCanvas::ensureCovers(const QRectF &area)
{
    if (area.isEmpty() || !std::isfinite(area.left()) || !std::isfinite(area.top())
        || !std::isfinite(area.right()) || !std::isfinite(area.bottom()))
        return !image.isNull();
    // Grow in generous blocks to avoid reallocating on every dab.
    constexpr int kBlock = 256;
    QRectF want = area;
    if (!image.isNull())
        want = want.united(bounds());
    if (!image.isNull() && bounds().contains(area))
        return true;

    const double left = std::floor(want.left() / (kBlock * scale)) * kBlock * scale;
    const double top = std::floor(want.top() / (kBlock * scale)) * kBlock * scale;
    const double right = std::ceil(want.right() / (kBlock * scale)) * kBlock * scale;
    const double bottom = std::ceil(want.bottom() / (kBlock * scale)) * kBlock * scale;
    const double wd = std::max(1.0, std::round((right - left) / scale));
    const double hd = std::max(1.0, std::round((bottom - top) / scale));
    constexpr double kMaxPixels = 64.0 * 1024 * 1024; // 256 MB of ARGB32
    if (wd * hd > kMaxPixels || wd > 32767 || hd > 32767)
        return !image.isNull();
    const int w = int(wd), h = int(hd);

    QImage grown(w, h, QImage::Format_ARGB32_Premultiplied);
    if (grown.isNull())
        return !image.isNull();
    grown.fill(Qt::transparent);
    const QPointF offset = (origin - QPointF(left, top)) / scale;
    const QPoint at(int(std::lround(offset.x())), int(std::lround(offset.y())));
    if (!image.isNull() && image.format() == grown.format()
        && grown.rect().contains(QRect(at, image.size()))) {
        // Row by row: a 4K picture is moved several times faster than painted,
        // and this happens in the middle of a stroke.
        for (int y = 0; y < image.height(); ++y)
            std::memcpy(grown.scanLine(at.y() + y) + size_t(at.x()) * 4, image.constScanLine(y),
                size_t(image.width()) * 4);
    } else if (!image.isNull()) {
        QPainter p(&grown);
        p.drawImage(at, image);
    }
    image = grown;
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
