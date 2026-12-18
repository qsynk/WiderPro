#include "render/filters/ContentFill.h"

#include <QObject>

#include <algorithm>
#include <array>
#include <limits>
#include <vector>

namespace wp::filters {

Result contentFill(const QImage &input, const SelectionMask &selection,
    const QTransform &pixelToStage, const std::atomic_bool *cancel)
{
    const int w = input.width(), h = input.height();
    const qint64 count = qint64(w) * h;
    if (input.isNull() || selection.isEmpty() || !pixelToStage.isInvertible())
        return { { }, QObject::tr("Select part of a bitmap to fill.") };
    if (count > 16 * 1024 * 1024 || w > 32768 || h > 32768)
        return { { }, QObject::tr("Content-aware fill supports bitmaps up to 16 megapixels.") };
    const auto stopped = [&] { return cancel && cancel->load(); };
    const auto aborted = [] { return Result { { }, QObject::tr("Fill cancelled.") }; };
    if (stopped())
        return aborted();
    auto output = input.convertToFormat(QImage::Format_ARGB32_Premultiplied).copy();
    if (output.isNull())
        return { { }, QObject::tr("Could not allocate the fill image.") };
    // Identity entries are the only legal donors. A synthesized pixel may
    // guide neighbouring matches, but never becomes source texture.
    constexpr int hole = -1, queued = -2;
    std::vector<int> donor(size_t(count), hole);
    int selected = 0;
    for (int y = 0; y < h; ++y) {
        if (stopped())
            return aborted();
        for (int x = 0; x < w; ++x) {
            if (selection.valueAt(pixelToStage.map(QPointF(x + .5, y + .5))) > 0)
                ++selected;
            else
                donor[y * w + x] = y * w + x;
        }
    }
    if (!selected || selected == count)
        return { { }, QObject::tr("Leave some surrounding bitmap pixels outside the selection.") };
    if (selected > 1024 * 1024)
        return { { }, QObject::tr("Select at most one megapixel per fill.") };

    constexpr std::array<QPoint, 4> sides
        = { QPoint(-1, 0), QPoint(1, 0), QPoint(0, -1), QPoint(0, 1) };
    auto index = [&](int x, int y) { return x >= 0 && x < w && y >= 0 && y < h ? y * w + x : -1; };
    std::vector<int> front;
    front.reserve(selected);
    for (int i = 0; i < count; ++i) {
        if ((i & 16383) == 0 && stopped())
            return aborted();
        if (donor[i] != hole)
            continue;
        for (const auto &d : sides) {
            const int n = index(i % w + d.x(), i / w + d.y());
            if (n >= 0 && donor[n] >= 0) {
                donor[i] = queued;
                front.push_back(i);
                break;
            }
        }
    }
    // The fresh 32-bit QImage has contiguous rows. Grow inwards from every
    // boundary, propagating offsets that match the known part of a 5x5 patch.
    auto *pixels = reinterpret_cast<QRgb *>(output.bits());
    auto sq = [](int v) { return v * v; };
    for (size_t head = 0; head < front.size(); ++head) {
        if ((head & 127) == 0 && stopped())
            return aborted();
        const int i = front[head], x = i % w, y = i / w;
        int best = -1, bestScore = std::numeric_limits<int>::max();
        auto consider = [&](int cx, int cy) {
            const int c = index(cx, cy);
            if (c < 0 || c == best || donor[c] != c || bestScore == 0)
                return;
            int score = 0;
            for (int dy = -2; dy <= 2; ++dy) {
                for (int dx = -2; dx <= 2; ++dx) {
                    const int a = index(x + dx, y + dy);
                    if (a < 0 || donor[a] < 0)
                        continue;
                    const int b = index(cx + dx, cy + dy);
                    if (b < 0 || donor[b] != b) {
                        score += 65536;
                    } else {
                        const auto l = pixels[a], r = pixels[b];
                        score += sq(qRed(l) - qRed(r)) + sq(qGreen(l) - qGreen(r))
                            + sq(qBlue(l) - qBlue(r)) + sq(qAlpha(l) - qAlpha(r));
                    }
                    if (score >= bestScore)
                        return;
                }
            }
            best = c;
            bestScore = score;
        };
        for (const auto &d : sides) {
            const int n = index(x + d.x(), y + d.y());
            if (n < 0)
                continue;
            if (donor[n] == hole) {
                donor[n] = queued;
                front.push_back(n);
            } else if (donor[n] >= 0) {
                const int u = donor[n] % w, v = donor[n] / w;
                consider(u - d.x(), v - d.y());
                consider(u, v);
                for (int k = 1; k <= 6 && bestScore; ++k)
                    consider(u + d.x() * k, v + d.y() * k);
            }
        }
        if (best < 0)
            return { { }, QObject::tr("Could not find surrounding texture.") };
        donor[i] = best;
        pixels[i] = pixels[best];
    }
    return { output, { } };
}

} // namespace wp::filters
