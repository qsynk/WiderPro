#include "core/DrawingDelta.h"

#include <algorithm>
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

DrawingDelta::DrawingDelta(std::optional<Drawing> before, std::optional<Drawing> after)
    : m_before(std::move(before))
    , m_after(std::move(after))
{
    if (!m_before || !m_after)
        return;
    const auto pack = [this](bool sub, Uid key) {
        ArtContent *b = artAt(*m_before, sub, key);
        ArtContent *a = artAt(*m_after, sub, key);
        if (!b || !a)
            return;
        QImage &old = b->bitmap.image;
        QImage &now = a->bitmap.image;
        if (old.cacheKey() == now.cacheKey() || !comparable(old, now))
            return;
        const QRect area = changedPixels(old, now);
        // Two crops only pay off when they are smaller than the one full
        // image that this command would otherwise keep alive.
        if (qint64(area.width()) * area.height() * 2 > qint64(now.width()) * now.height())
            return;
        Patch p { sub, key, area.topLeft(), {}, {} };
        if (!area.isEmpty()) {
            p.before = old.copy(area);
            p.after = now.copy(area);
            if (p.before.isNull() || p.after.isNull())
                return; // Out of memory: keep the full images
        }
        m_patches.append(p);
        old = {};
        now = {};
    };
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
        art->bitmap.image = live->bitmap.image;
        const QImage &piece = redo ? p.after : p.before;
        if (!piece.isNull())
            pastePixels(art->bitmap.image, piece, p.at);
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
        total += p.before.sizeInBytes() + p.after.sizeInBytes();
    return total;
}

} // namespace wp
