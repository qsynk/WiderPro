#include "render/fx/FxUtil.h"

#include "widerpro_rs.h"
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

void boxBlur(QImage &image, int radiusX, int radiusY, int passes)
{
    if (image.isNull())
        return;
    ensurePremultiplied(image);
    if (gpu::computeBlur(image, radiusX, radiusY, passes))
        return;
    auto *pixels = reinterpret_cast<uint32_t *>(image.bits()); // Detaches
    wp_box_blur(pixels, int(image.bytesPerLine() / 4), image.width(), image.height(),
        std::clamp(radiusX, 0, 1000), std::clamp(radiusY, 0, 1000), passes);
}

void blur(QImage &image, double radiusPx)
{
    const int r = std::clamp(int(std::lround(radiusPx / 3.0)), 0, 400);
    if (r < 1)
        return;
    boxBlur(image, r, r, 3);
}

} // namespace wp::fx
