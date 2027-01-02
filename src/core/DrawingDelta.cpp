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
        && a.bitmap.key() == b.bitmap.key()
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

QRect pixelsTouched(const BitmapCanvas &canvas, const QRectF &area)
{
    if (canvas.isNull() || area.isEmpty())
        return {};
    return QRectF(canvas.toPixel(area.topLeft()), canvas.toPixel(area.bottomRight()))
               .normalized()
               .toAlignedRect()
               .adjusted(-2, -2, 2, 2)
        & canvas.rect();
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

void DrawingDelta::pack(bool sub, Uid key, const QRectF &changed)
{
    ArtContent *b = artAt(*m_before, sub, key);
    ArtContent *a = artAt(*m_after, sub, key);
    if (!b || !a)
        return;
    if (b->bitmap.key() == a->bitmap.key() || (b->bitmap.isNull() && a->bitmap.isNull()))
        return;
    // A picture that cannot be unpacked now is kept whole.
    if (!b->bitmap.load() || !a->bitmap.load())
        return;
    const QImage &old = b->bitmap.image();
    const QImage &now = a->bitmap.image();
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
    p.part = QRect(QPoint(0, 0), p.area);
    if (!changed.isEmpty() && !now.isNull() && !old.isNull()) {
        const QRect part = pixelsTouched(a->bitmap, changed).translated(p.after.topLeft()) & p.part;
        if (!part.isEmpty())
            p.part = part;
    }
    // One side of the patch: the pixels of `part`, without a copy of the rest.
    QImage cut[2];
    const auto side = [&](const QImage &img, const QRect &where, int i, int &stride) -> const uint32_t * {
        if (where.contains(p.part)) {
            stride = int(img.bytesPerLine() / 4);
            const QPoint at = p.part.topLeft() - where.topLeft();
            return bitsOf(img) + qsizetype(at.y()) * stride + at.x();
        }
        cut[i] = inArea(img, where.translated(-p.part.topLeft()), p.part.size(), p.format);
        stride = int(cut[i].bytesPerLine() / 4);
        return cut[i].isNull() ? nullptr : bitsOf(cut[i]);
    };
    int fromStride = 0, toStride = 0;
    const uint32_t *from = side(old, p.before, 0, fromStride);
    const uint32_t *to = side(now, p.after, 1, toStride);
    if (!from || !to)
        return; // Out of memory: keep the pictures as they are
    p.pixels.reset(wp_patch_new(from, fromStride, to, toStride, p.part.width(), p.part.height()), wp_patch_free);
    if (!p.pixels)
        return;
    m_patches.append(p);
    b->bitmap.setImage({});
    a->bitmap.setImage({});
}

DrawingDelta::DrawingDelta(std::optional<Drawing> before, std::optional<Drawing> after, const QRectF &changed)
    : m_before(std::move(before))
    , m_after(std::move(after))
{
    if (!m_before || !m_after)
        return;
    for (int i = 0; i < kArtLayerCount; ++i)
        pack(false, Uid(i), changed);
    for (const auto &sub : m_before->subArt)
        pack(true, sub.first, changed);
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
        // No memory to unpack what is there now: leave it, lose nothing.
        if (!live->bitmap.load()) {
            art->bitmap = live->bitmap;
            continue;
        }
        const QRect &wanted = redo ? p.after : p.before;
        if (wanted.isEmpty())
            continue; // There was no picture
        QImage img = inArea(live->bitmap.image(), redo ? p.before : p.after, p.area, p.format);
        if (img.size() != p.area) {
            art->bitmap = live->bitmap;
            continue;
        }
        const int stride = int(img.bytesPerLine() / 4);
        wp_patch_apply(p.pixels.get(),
            reinterpret_cast<uint32_t *>(img.bits()) + qsizetype(p.part.y()) * stride + p.part.x(), stride,
            p.part.width(), p.part.height(), redo ? 1 : 0);
        art->bitmap.setImage(wanted == img.rect() ? img : img.copy(wanted));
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

void DrawingDelta::visitPixels(const std::function<void(Pixels &)> &visit)
{
    for (std::optional<Drawing> *side : { &m_before, &m_after }) {
        if (!*side)
            continue;
        for (ArtContent &art : (*side)->art)
            visit(art.bitmap.pixels);
        for (auto &[uid, art] : (*side)->subArt)
            visit(art.bitmap.pixels);
    }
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
