#include "render/fx/FxUtil.h"
#include "render/gpu/ComputeBlur.h"

#include <QList>
#include <QThread>
#include <QtConcurrent>

#include <utility>
#include <vector>

namespace wp::fx {

float valueNoise(float x, float y, uint32_t seed)
{
    const float fx = std::floor(x), fy = std::floor(y);
    const int ix = int(fx), iy = int(fy);
    const float tx = fade(x - fx), ty = fade(y - fy);
    const float a = unit(hash2(ix, iy, seed)), b = unit(hash2(ix + 1, iy, seed));
    const float c = unit(hash2(ix, iy + 1, seed)), d = unit(hash2(ix + 1, iy + 1, seed));
    return lerp(lerp(a, b, tx), lerp(c, d, tx), ty);
}

float valueNoise3(float x, float y, float z, uint32_t seed)
{
    const float fz = std::floor(z);
    const int iz = int(fz);
    const float tz = fade(z - fz);
    const float fx = std::floor(x), fy = std::floor(y);
    const int ix = int(fx), iy = int(fy);
    const float tx = fade(x - fx), ty = fade(y - fy);
    auto layer = [&](int zz) {
        const float a = unit(hash3(ix, iy, zz, seed)), b = unit(hash3(ix + 1, iy, zz, seed));
        const float c = unit(hash3(ix, iy + 1, zz, seed));
        const float d = unit(hash3(ix + 1, iy + 1, zz, seed));
        return lerp(lerp(a, b, tx), lerp(c, d, tx), ty);
    };
    return lerp(layer(iz), layer(iz + 1), tz);
}

void ensurePremultiplied(QImage &image)
{
    if (image.format() != QImage::Format_ARGB32_Premultiplied)
        image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

namespace {
    using Range = std::pair<int, int>;

    void runRanges(QList<Range> &ranges, const std::function<void(int, int)> &fn)
    {
        if (ranges.size() <= 1) {
            if (!ranges.isEmpty())
                fn(ranges[0].first, ranges[0].second);
            return;
        }
        QtConcurrent::blockingMap(ranges, [&fn](const Range &r) { fn(r.first, r.second); });
    }
} // namespace

void parallelRows(int height, const std::function<void(int, int)> &fn)
{
    if (height <= 0)
        return;
    const int threads = std::max(1, QThread::idealThreadCount());
    const int chunks = std::min(height, threads * 4);
    QList<Range> ranges;
    for (int i = 0; i < chunks; ++i)
        ranges.append(
            { int(int64_t(height) * i / chunks), int(int64_t(height) * (i + 1) / chunks) });
    runRanges(ranges, fn);
}

void parallelBands(int width, int bandWidth, const std::function<void(int, int)> &fn)
{
    if (width <= 0)
        return;
    QList<Range> ranges;
    for (int x = 0; x < width; x += bandWidth)
        ranges.append({ x, std::min(width, x + bandWidth) });
    runRanges(ranges, fn);
}

namespace {

    void boxPassH(QImage &img, int radius)
    {
        const int w = img.width(), h = img.height();
        const int window = 2 * radius + 1;
        const uint64_t inv = (uint64_t(1) << 24) / uint64_t(window) + 1u;
        uchar *const bits = img.bits(); // Detaches here, not in the workers
        const qsizetype bpl = img.bytesPerLine();
        parallelRows(h, [&](int y0, int y1) {
            std::vector<uint32_t> tmp(static_cast<size_t>(w));
            for (int y = y0; y < y1; ++y) {
                uint32_t *line = reinterpret_cast<uint32_t *>(bits + qsizetype(y) * bpl);
                std::copy(line, line + w, tmp.begin());
                int sa = 0, sr = 0, sg = 0, sb = 0;
                for (int i = 0; i <= radius && i < w; ++i) {
                    const uint32_t c = tmp[size_t(i)];
                    sa += qAlpha(c);
                    sr += qRed(c);
                    sg += qGreen(c);
                    sb += qBlue(c);
                }
                for (int x = 0; x < w; ++x) {
                    line[x] = qRgba(int((uint64_t(sr) * inv) >> 24),
                        int((uint64_t(sg) * inv) >> 24), int((uint64_t(sb) * inv) >> 24),
                        int((uint64_t(sa) * inv) >> 24));
                    const int out = x - radius, in = x + radius + 1;
                    if (out >= 0) {
                        const uint32_t c = tmp[size_t(out)];
                        sa -= qAlpha(c);
                        sr -= qRed(c);
                        sg -= qGreen(c);
                        sb -= qBlue(c);
                    }
                    if (in < w) {
                        const uint32_t c = tmp[size_t(in)];
                        sa += qAlpha(c);
                        sr += qRed(c);
                        sg += qGreen(c);
                        sb += qBlue(c);
                    }
                }
            }
        });
    }

    // Vertical pass processed in column bands so rows are read sequentially.
    void boxPassV(QImage &img, int radius)
    {
        const int w = img.width(), h = img.height();
        const int window = 2 * radius + 1;
        const uint64_t inv = (uint64_t(1) << 24) / uint64_t(window) + 1u;
        const qsizetype stride = img.bytesPerLine() / 4;
        uint32_t *base = reinterpret_cast<uint32_t *>(img.bits());
        parallelBands(w, 64, [&](int x0, int x1) {
            const int n = x1 - x0;
            std::vector<int> sum(static_cast<size_t>(n) * 4, 0);
            std::vector<uint32_t> src(static_cast<size_t>(h) * static_cast<size_t>(n));
            for (int y = 0; y < h; ++y)
                std::copy(base + y * stride + x0, base + y * stride + x1,
                    src.begin() + std::ptrdiff_t(size_t(y) * size_t(n)));
            auto add = [&](int y, int sign) {
                const uint32_t *row = src.data() + size_t(y) * size_t(n);
                for (int i = 0; i < n; ++i) {
                    const uint32_t c = row[i];
                    int *s = &sum[size_t(i) * 4];
                    s[0] += sign * qAlpha(c);
                    s[1] += sign * qRed(c);
                    s[2] += sign * qGreen(c);
                    s[3] += sign * qBlue(c);
                }
            };
            for (int y = 0; y <= radius && y < h; ++y)
                add(y, 1);
            for (int y = 0; y < h; ++y) {
                uint32_t *dst = base + y * stride + x0;
                for (int i = 0; i < n; ++i) {
                    const int *s = &sum[size_t(i) * 4];
                    dst[i] = qRgba(int((uint64_t(s[1]) * inv) >> 24),
                        int((uint64_t(s[2]) * inv) >> 24), int((uint64_t(s[3]) * inv) >> 24),
                        int((uint64_t(s[0]) * inv) >> 24));
                }
                if (y - radius >= 0)
                    add(y - radius, -1);
                if (y + radius + 1 < h)
                    add(y + radius + 1, 1);
            }
        });
    }

} // namespace

void boxBlur(QImage &image, int radiusX, int radiusY, int passes)
{
    if (image.isNull())
        return;
    ensurePremultiplied(image);
    if (gpu::computeBlur(image, radiusX, radiusY, passes))
        return;
    image.detach();
    for (int i = 0; i < passes; ++i) {
        if (radiusX > 0)
            boxPassH(image, radiusX);
        if (radiusY > 0)
            boxPassV(image, radiusY);
    }
}

void blur(QImage &image, double radiusPx)
{
    const int r = std::clamp(int(std::lround(radiusPx / 3.0)), 0, 400);
    if (r < 1)
        return;
    boxBlur(image, r, r, 3);
}

} // namespace wp::fx
