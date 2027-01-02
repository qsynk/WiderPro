#include "core/WrapTile.h"

#include <QPainter>

#include <algorithm>
#include <cmath>

namespace wp::wrap {

namespace {

int posMod(int a, int n)
{
    const int r = a % n;
    return r < 0 ? r + n : r;
}

QImage argb(const QImage &img)
{
    return img.format() == QImage::Format_ARGB32_Premultiplied
        ? img
        : img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

// Pixel offset of the bitmap grid against the tile grid (rounded).
QPoint gridOffset(const BitmapCanvas &bc, const QRectF &tile)
{
    const QPointF o = (bc.origin - tile.topLeft()) / bc.scale;
    return QPoint(int(std::lround(o.x())), int(std::lround(o.y())));
}

} // namespace

QRectF tileRect(const Layer &layer, const Scene &scene)
{
    if (!layer.wrapAround)
        return {};
    double w = layer.wrapTileWidth, h = layer.wrapTileHeight;
    if (w <= 0 || h <= 0) {
        w = scene.width;
        h = scene.height;
    }
    return QRectF(-w / 2.0, -h / 2.0, w, h);
}

QSize tilePixels(const QRectF &tile, double scale)
{
    const double s = scale > 0 ? scale : 1.0;
    return QSize(std::max(1, int(std::lround(tile.width() / s))),
        std::max(1, int(std::lround(tile.height() / s))));
}

QImage foldedTile(const BitmapCanvas &before, const QRectF &tile)
{
    if (before.isNull())
        return {};
    const QSize tp = tilePixels(tile, before.scale);
    QImage out(tp, QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    const QImage src = argb(before.image());
    const QPoint off = gridOffset(before, tile);
    // Fast path: the image lies inside one tile.
    const QRect inTile(0, 0, tp.width(), tp.height());
    if (inTile.contains(QRect(off, src.size()))) {
        QPainter p(&out);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.drawImage(off, src);
        return out;
    }
    for (int y = 0; y < src.height(); ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(src.constScanLine(y));
        QRgb *dst = reinterpret_cast<QRgb *>(out.scanLine(posMod(y + off.y(), tp.height())));
        for (int x = 0; x < src.width(); ++x) {
            const QRgb v = row[x];
            if (!qAlpha(v))
                continue;
            QRgb &d = dst[posMod(x + off.x(), tp.width())];
            if (!qAlpha(d)) {
                d = v;
            } else {
                // Source-over of premultiplied pixels.
                const int ia = 255 - qAlpha(v);
                auto mix = [&](int s, int t) { return std::min(255, s + (t * ia + 127) / 255); };
                d = qRgba(mix(qRed(v), qRed(d)), mix(qGreen(v), qGreen(d)),
                    mix(qBlue(v), qBlue(d)), mix(qAlpha(v), qAlpha(d)));
            }
        }
    }
    return out;
}

bool padForWrap(BitmapCanvas &bc, const QRectF &tile, int marginPx)
{
    if (tile.isEmpty())
        return false;
    if (bc.isNull() && bc.scale <= 0)
        bc.scale = 1.0;
    const double scale = bc.scale > 0 ? bc.scale : 1.0;
    const QSize tp = tilePixels(tile, scale);
    const int mx = std::clamp(marginPx, 0, tp.width());
    const int my = std::clamp(marginPx, 0, tp.height());
    const double w = double(tp.width()) + 2.0 * mx, h = double(tp.height()) + 2.0 * my;
    if (w * h > 64.0 * 1024 * 1024 || w > 32767 || h > 32767)
        return false;
    QImage tileImg = foldedTile(bc, tile);
    if (tileImg.isNull()) {
        tileImg = QImage(tp, QImage::Format_ARGB32_Premultiplied);
        tileImg.fill(Qt::transparent);
    }
    QImage out(int(w), int(h), QImage::Format_ARGB32_Premultiplied);
    if (out.isNull())
        return false;
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setCompositionMode(QPainter::CompositionMode_Source);
    // Tile (0,0) sits at (mx, my); repeat it over the padded area.
    const int x0 = mx - ((mx + tp.width() - 1) / tp.width()) * tp.width();
    const int y0 = my - ((my + tp.height() - 1) / tp.height()) * tp.height();
    for (int y = y0; y < out.height(); y += tp.height())
        for (int x = x0; x < out.width(); x += tp.width())
            p.drawImage(QPoint(x, y), tileImg);
    p.end();
    bc.setImage(out);
    bc.scale = scale;
    bc.origin = tile.topLeft() - QPointF(mx * scale, my * scale);
    return true;
}

void foldToTile(BitmapCanvas &now, const BitmapCanvas &before, const QRectF &tile)
{
    if (now.isNull() || tile.isEmpty())
        return;
    const QSize tp = tilePixels(tile, now.scale);
    QImage base = foldedTile(before, tile);
    if (base.isNull() || base.size() != tp) {
        base = QImage(tp, QImage::Format_ARGB32_Premultiplied);
        base.fill(Qt::transparent);
    }
    QImage result = base;
    result.detach();
    const QImage src = argb(now.image());
    const QPoint off = gridOffset(now, tile);
    bool changed = false;
    // Two passes: copies outside the tile first, so the tile itself wins.
    for (int pass = 0; pass < 2; ++pass) {
        for (int y = 0; y < src.height(); ++y) {
            const int ty = y + off.y();
            const bool rowInside = ty >= 0 && ty < tp.height();
            const QRgb *row = reinterpret_cast<const QRgb *>(src.constScanLine(y));
            const QRgb *exp = reinterpret_cast<const QRgb *>(base.constScanLine(posMod(ty, tp.height())));
            QRgb *dst = reinterpret_cast<QRgb *>(result.scanLine(posMod(ty, tp.height())));
            for (int x = 0; x < src.width(); ++x) {
                const int tx = x + off.x();
                const bool inside = rowInside && tx >= 0 && tx < tp.width();
                if (inside != (pass == 1))
                    continue;
                const int mx = posMod(tx, tp.width());
                if (row[x] != exp[mx]) {
                    dst[mx] = row[x];
                    changed = true;
                }
            }
        }
    }
    (void)changed;
    now.setImage(result);
    now.origin = tile.topLeft();
}

} // namespace wp::wrap
