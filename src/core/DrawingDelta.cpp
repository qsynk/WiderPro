#include "core/DrawingDelta.h"

#include "widerpro_rs.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace wp {

namespace {

bool comparable(const QImage &a, const QImage &b)
{
    return !a.isNull() && a.size() == b.size() && a.format() == b.format() && a.depth() == 32;
}

bool sameArt(const ArtContent &a, const ArtContent &b)
{
    return a.fills.constData() == b.fills.constData() && a.fills.size() == b.fills.size()
        && a.strokes.constData() == b.strokes.constData() && a.strokes.size() == b.strokes.size()
        && a.bitmap.image.cacheKey() == b.bitmap.image.cacheKey()
        && a.bitmap.origin == b.bitmap.origin && a.bitmap.scale == b.bitmap.scale;
}

ArtContent *artAt(Drawing &d, bool sub, Uid key)
{
    if (!sub)
        return &d.art[size_t(key)];
    const auto it = d.subArt.find(key);
    return it == d.subArt.end() ? nullptr : &it->second;
}

} // namespace

QRect changedPixels(const QImage &a, const QImage &b)
{
    if (a.cacheKey() == b.cacheKey())
        return {};
    if (!comparable(a, b))
        return b.rect();
    const int w = b.width(), h = b.height();
    const size_t bytes = size_t(w) * 4;
    const auto differs = [&](int y) { return std::memcmp(a.constScanLine(y), b.constScanLine(y), bytes) != 0; };
    int top = 0, bottom = h - 1;
    while (top < h && !differs(top))
        ++top;
    if (top == h)
        return {};
    while (!differs(bottom))
        --bottom;
    int left = w, right = -1;
    for (int y = top; y <= bottom; ++y) {
        const auto *pa = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const auto *pb = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        int x = 0;
        while (x < left && pa[x] == pb[x])
            ++x;
        left = std::min(left, x);
        x = w - 1;
        while (x > right && pa[x] == pb[x])
            --x;
        right = std::max(right, x);
    }
    return QRect(QPoint(left, top), QPoint(right, bottom));
}

void pastePixels(QImage &image, const QImage &piece, const QPoint &at)
{
    const QRect area = QRect(at, piece.size()) & image.rect();
    if (area.isEmpty() || image.depth() != 32 || piece.depth() != 32)
        return;
    const QPoint from = area.topLeft() - at;
    for (int y = 0; y < area.height(); ++y)
        std::memcpy(image.scanLine(area.y() + y) + size_t(area.x()) * 4,
            piece.constScanLine(from.y() + y) + size_t(from.x()) * 4, size_t(area.width()) * 4);
}

bool sameArtwork(const Drawing &a, const Drawing &b)
{
    if (a.name != b.name || a.mark != b.mark || a.retake != b.retake
        || a.retakeRound != b.retakeRound || a.pivot != b.pivot
        || a.references.constData() != b.references.constData()
        || a.references.size() != b.references.size() || a.subArt.size() != b.subArt.size())
        return false;
    for (int i = 0; i < kArtLayerCount; ++i)
        if (!sameArt(a.art[i], b.art[i]))
            return false;
    return std::equal(a.subArt.cbegin(), a.subArt.cend(), b.subArt.cbegin(),
        [](const auto &x, const auto &y) { return x.first == y.first && sameArt(x.second, y.second); });
}

namespace {

    const uint32_t *bitsOf(const QImage &img)
    {
        return reinterpret_cast<const uint32_t *>(img.constBits());
    }

    // `img` in the middle of a clear picture, or itself when it fills it.
    QImage inArea(const QImage &img, const QRect &where, const QSize &area, QImage::Format format)
    {
        if (where == QRect(QPoint(0, 0), area))
            return img;
        QImage out(area, format);
        if (out.isNull())
            return out;
        out.fill(0);
        if (!img.isNull())
            pastePixels(out, img, where.topLeft());
        return out;
    }

} // namespace

void DrawingDelta::pack(bool sub, Uid key)
{
    ArtContent *b = artAt(*m_before, sub, key);
    ArtContent *a = artAt(*m_after, sub, key);
    if (!b || !a)
        return;
    QImage &old = b->bitmap.image;
    QImage &now = a->bitmap.image;
    if (old.cacheKey() == now.cacheKey() || (old.isNull() && now.isNull()))
        return;
    Patch p;
    p.sub = sub;
    p.key = key;
    p.format = now.isNull() ? old.format() : now.format();
    if ((now.isNull() ? old : now).depth() != 32)
        return;
    p.after = now.isNull() ? QRect() : now.rect();
    p.before = old.isNull() ? QRect() : old.rect();
    if (!old.isNull() && !now.isNull()) {
        if (old.format() != now.format() || a->bitmap.scale != b->bitmap.scale)
            return;
        // Growing the canvas moves its origin by whole pixels.
        const QPointF moved = (b->bitmap.origin - a->bitmap.origin) / a->bitmap.scale;
        if (std::abs(moved.x()) > 100000 || std::abs(moved.y()) > 100000
            || (moved - QPointF(moved.toPoint())).manhattanLength() > 1e-6)
            return;
        p.before.translate(moved.toPoint());
        const QRect both = p.before | p.after;
        p.before.translate(-both.topLeft());
        p.after.translate(-both.topLeft());
        p.area = both.size();
        // Two pictures far apart would need a huge area between them.
        if (qint64(p.area.width()) * p.area.height()
            > 2 * (qint64(old.width()) * old.height() + qint64(now.width()) * now.height()))
            return;
    } else {
        p.area = now.isNull() ? old.size() : now.size();
    }
    const QImage from = inArea(old, p.before, p.area, p.format);
    const QImage to = inArea(now, p.after, p.area, p.format);
    if (from.isNull() || to.isNull())
        return; // Out of memory: keep the pictures as they are
    p.pixels.reset(wp_patch_new(bitsOf(from), int(from.bytesPerLine() / 4), bitsOf(to),
                       int(to.bytesPerLine() / 4), p.area.width(), p.area.height()),
        wp_patch_free);
    if (!p.pixels)
        return;
    m_patches.append(p);
    old = {};
    now = {};
}

DrawingDelta::DrawingDelta(std::optional<Drawing> before, std::optional<Drawing> after)
    : m_before(std::move(before))
    , m_after(std::move(after))
{
    if (!m_before || !m_after)
        return;
    for (int i = 0; i < kArtLayerCount; ++i)
        pack(false, Uid(i));
    for (const auto &sub : m_before->subArt)
        pack(true, sub.first);
}

std::optional<Drawing> DrawingDelta::restore(
    const std::optional<Drawing> &side, const Drawing *current, bool redo) const
{
    std::optional<Drawing> out = side;
    if (!out || !current)
        return out;
    for (const Patch &p : m_patches) {
        ArtContent *art = artAt(*out, p.sub, p.key);
        const ArtContent *live = artAt(const_cast<Drawing &>(*current), p.sub, p.key);
        if (!art || !live)
            continue;
        const QRect &wanted = redo ? p.after : p.before;
        if (wanted.isEmpty())
            continue; // There was no picture
        QImage img = inArea(live->bitmap.image, redo ? p.before : p.after, p.area, p.format);
        if (img.size() != p.area)
            continue;
        wp_patch_apply(p.pixels.get(), reinterpret_cast<uint32_t *>(img.bits()),
            int(img.bytesPerLine() / 4), img.width(), img.height(), redo ? 1 : 0);
        art->bitmap.image = wanted == img.rect() ? img : img.copy(wanted);
    }
    return out;
}

std::optional<Drawing> DrawingDelta::before(const Drawing *current) const
{
    return restore(m_before, current, false);
}

std::optional<Drawing> DrawingDelta::after(const Drawing *current) const
{
    return restore(m_after, current, true);
}

qint64 DrawingDelta::imageBytes() const
{
    qint64 total = 0;
    for (const Patch &p : m_patches)
        total += wp_patch_bytes(p.pixels.get());
    return total;
}

void DrawingDelta::setMemoryLimit(qint64 bytes)
{
    wp_undo_budget(bytes, nullptr);
}

qint64 DrawingDelta::memoryUsed()
{
    return wp_undo_usage(0);
}

qint64 DrawingDelta::diskUsed()
{
    return wp_undo_usage(1);
}

} // namespace wp
