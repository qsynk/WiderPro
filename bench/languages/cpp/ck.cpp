// The same three kernels as wpk/lib.blood.
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <thread>
#include <vector>

#define API extern "C" __attribute__((visibility("default")))

namespace {

inline uint32_t argb(uint32_t sa, uint32_t sr, uint32_t sg, uint32_t sb, uint64_t inv)
{
    auto f = [inv](uint32_t v) { return uint32_t((uint64_t(v) * inv) >> 24); };
    return (f(sa) << 24) | (f(sr) << 16) | (f(sg) << 8) | f(sb);
}

void blurLine(uint32_t *line, uint32_t *tmp, size_t w, size_t r, uint64_t inv)
{
    std::memcpy(tmp, line, w * 4);
    uint32_t sa = 0, sr = 0, sg = 0, sb = 0;
    for (size_t k = 0; k < 2 * r + 1; ++k) {
        const uint32_t c = tmp[k < r ? 0 : std::min(k - r, w - 1)];
        sa += c >> 24;
        sr += (c >> 16) & 255;
        sg += (c >> 8) & 255;
        sb += c & 255;
    }
    for (size_t x = 0; x < w; ++x) {
        line[x] = argb(sa, sr, sg, sb, inv);
        const uint32_t o = tmp[x < r ? 0 : x - r];
        const uint32_t n = tmp[std::min(x + r + 1, w - 1)];
        sa += (n >> 24) - (o >> 24);
        sr += ((n >> 16) & 255) - ((o >> 16) & 255);
        sg += ((n >> 8) & 255) - ((o >> 8) & 255);
        sb += (n & 255) - (o & 255);
    }
}

void blurH(uint32_t *rows, size_t n, size_t w, size_t r, uint64_t inv)
{
    std::vector<uint32_t> tmp(w);
    for (size_t y = 0; y < n / w; ++y)
        blurLine(rows + y * w, tmp.data(), w, r, inv);
}

void blurV(uint32_t *out, size_t on, const uint32_t *src, size_t w, size_t h, size_t y0, size_t r,
    uint64_t inv)
{
    std::vector<uint32_t> sum(w * 4, 0);
    uint32_t *s = sum.data();
    for (size_t k = 0; k < 2 * r + 1; ++k) {
        const size_t at = y0 + k;
        const size_t y = at < r ? 0 : std::min(at - r, h - 1);
        const uint32_t *row = src + y * w;
        for (size_t x = 0; x < w; ++x) {
            const uint32_t c = row[x];
            s[x * 4] += c >> 24;
            s[x * 4 + 1] += (c >> 16) & 255;
            s[x * 4 + 2] += (c >> 8) & 255;
            s[x * 4 + 3] += c & 255;
        }
    }
    for (size_t j = 0; j < on / w; ++j) {
        const size_t y = y0 + j;
        uint32_t *dst = out + j * w;
        for (size_t x = 0; x < w; ++x)
            dst[x] = argb(s[x * 4], s[x * 4 + 1], s[x * 4 + 2], s[x * 4 + 3], inv);
        const uint32_t *old = src + (y < r ? 0 : y - r) * w;
        const uint32_t *nw = src + std::min(y + r + 1, h - 1) * w;
        for (size_t x = 0; x < w; ++x) {
            const uint32_t o = old[x], n = nw[x];
            s[x * 4] += (n >> 24) - (o >> 24);
            s[x * 4 + 1] += ((n >> 16) & 255) - ((o >> 16) & 255);
            s[x * 4 + 2] += ((n >> 8) & 255) - ((o >> 8) & 255);
            s[x * 4 + 3] += (n & 255) - (o & 255);
        }
    }
}

template <class F> void parChunks(uint32_t *px, size_t n, size_t len, uint32_t threads, F f)
{
    std::atomic<size_t> next { 0 };
    const size_t count = (n + len - 1) / len;
    std::vector<std::thread> pool;
    for (uint32_t t = 0; t < threads; ++t)
        pool.emplace_back([&] {
            for (size_t i; (i = next.fetch_add(1)) < count;)
                f(i, px + i * len, std::min(len, n - i * len));
        });
    for (auto &t : pool)
        t.join();
}

inline size_t bandRows(size_t h, uint32_t threads)
{
    const size_t bands = size_t(threads) * 4;
    return (h + bands - 1) / bands;
}

inline uint32_t div255(uint32_t v) { return (v + 127) / 255; }

inline size_t ceilU(float v)
{
    const size_t t = size_t(v);
    return float(t) < v ? t + 1 : t;
}

void fillBand(uint32_t *px, size_t pn, size_t w, size_t top, const float *xy, const uint32_t *start,
    const uint32_t *colour, size_t nc)
{
    const size_t bottom = top + pn / w;
    std::vector<float> cover(w, 0.0f);
    std::vector<float> xs;
    xs.reserve(64);
    const float wf = float(w);
    for (size_t s = 0; s < nc; ++s) {
        const uint32_t col = colour[s];
        const size_t a = start[s], b = start[s + 1];
        if (b - a < 3)
            continue;
        const float *pts = xy + a * 2;
        const size_t n = b - a;
        float minx = pts[0], maxx = pts[0], miny = pts[1], maxy = pts[1];
        for (size_t i = 1; i < n; ++i) {
            const float x = pts[i * 2], y = pts[i * 2 + 1];
            if (x < minx) minx = x;
            if (x > maxx) maxx = x;
            if (y < miny) miny = y;
            if (y > maxy) maxy = y;
        }
        if (maxx <= 0.0f || maxy <= 0.0f)
            continue;
        const size_t y0 = std::max(miny > 0.0f ? size_t(miny) : 0, top);
        const size_t y1 = std::min(ceilU(maxy), bottom);
        const size_t x0 = minx > 0.0f ? size_t(minx) : 0;
        const size_t x1 = std::min(ceilU(maxx), w);
        if (y0 >= y1 || x0 >= x1)
            continue;
        for (size_t y = y0; y < y1; ++y) {
            std::fill(cover.begin() + std::ptrdiff_t(x0), cover.begin() + std::ptrdiff_t(x1), 0.0f);
            for (int k = 0; k < 4; ++k) {
                const float sy = float(y) + (float(k) + 0.5f) * 0.25f;
                xs.clear();
                for (size_t i = 0; i < n; ++i) {
                    const size_t j = i + 1 == n ? 0 : i + 1;
                    const float yi = pts[i * 2 + 1], yj = pts[j * 2 + 1];
                    if ((yi <= sy) != (yj <= sy)) {
                        const float xi = pts[i * 2], xj = pts[j * 2];
                        const float at = xi + (xj - xi) * (sy - yi) / (yj - yi);
                        xs.push_back(at);
                        size_t p = xs.size() - 1;
                        while (p > 0 && xs[p - 1] > at) {
                            xs[p] = xs[p - 1];
                            --p;
                        }
                        xs[p] = at;
                    }
                }
                for (size_t p = 0; p + 1 < xs.size(); p += 2) {
                    const float l = xs[p] > 0.0f ? xs[p] : 0.0f;
                    const float r = xs[p + 1] < wf ? xs[p + 1] : wf;
                    if (r > l) {
                        const size_t il = size_t(l), ir = size_t(r);
                        if (il == ir) {
                            cover[il] += (r - l) * 0.25f;
                        } else {
                            cover[il] += (float(il + 1) - l) * 0.25f;
                            for (size_t x = il + 1; x < ir; ++x)
                                cover[x] += 0.25f;
                            if (ir < w)
                                cover[ir] += (r - float(ir)) * 0.25f;
                        }
                    }
                }
            }
            uint32_t *line = px + (y - top) * w;
            for (size_t x = x0; x < x1; ++x) {
                float c = cover[x];
                if (c <= 0.0f)
                    continue;
                if (c > 1.0f)
                    c = 1.0f;
                const uint32_t al = uint32_t(c * 255.0f + 0.5f);
                const uint32_t sa = div255((col >> 24) * al);
                const uint32_t sr = div255(((col >> 16) & 255) * al);
                const uint32_t sg = div255(((col >> 8) & 255) * al);
                const uint32_t sb = div255((col & 255) * al);
                const uint32_t inv = 255 - sa;
                const uint32_t d = line[x];
                const uint32_t na = sa + div255((d >> 24) * inv);
                const uint32_t nr = sr + div255(((d >> 16) & 255) * inv);
                const uint32_t ng = sg + div255(((d >> 8) & 255) * inv);
                const uint32_t nb = sb + div255((d & 255) * inv);
                line[x] = (na << 24) | (nr << 16) | (ng << 8) | nb;
            }
        }
    }
}

} // namespace

API void ck_blur(uint32_t *px, size_t len, uint32_t w, uint32_t h, uint32_t r, uint32_t passes, uint32_t threads)
{
    if (!w || !h || !r || len < size_t(w) * h)
        return;
    const uint64_t inv = (uint64_t(1) << 24) / (2 * uint64_t(r) + 1) + 1;
    const size_t n = size_t(w) * h;
    for (uint32_t p = 0; p < passes; ++p) {
        if (threads <= 1) {
            blurH(px, n, w, r, inv);
            const std::vector<uint32_t> src(px, px + n);
            blurV(px, n, src.data(), w, h, 0, r, inv);
        } else {
            const size_t rows = bandRows(h, threads);
            parChunks(px, n, rows * w, threads, [&](size_t, uint32_t *c, size_t cn) { blurH(c, cn, w, r, inv); });
            const std::vector<uint32_t> src(px, px + n);
            parChunks(px, n, rows * w, threads,
                [&](size_t i, uint32_t *c, size_t cn) { blurV(c, cn, src.data(), w, h, i * rows, r, inv); });
        }
    }
}

API uint64_t ck_diff(const uint32_t *before, size_t bn, const uint32_t *after, size_t an, uint32_t *out, size_t on)
{
    const size_t n = std::min(bn, an);
    if (on < n * 2)
        return 0;
    auto d = [&](size_t i) { return before[i] ^ after[i]; };
    size_t i = 0, at = 0;
    while (i < n) {
        const uint32_t v = d(i);
        size_t j = i + 1;
        while (j < n && d(j) == v)
            ++j;
        if (j - i >= 3) {
            out[at] = 0x80000000u | uint32_t(j - i);
            out[at + 1] = v;
            at += 2;
            i = j;
        } else {
            size_t k = i;
            while (k < n) {
                if (k + 2 < n && d(k) == d(k + 1) && d(k) == d(k + 2))
                    break;
                ++k;
            }
            out[at++] = uint32_t(k - i);
            while (i < k)
                out[at++] = d(i++);
        }
    }
    return at;
}

API void ck_fill(uint32_t *px, size_t len, uint32_t w, uint32_t h, const float *xy, size_t, const uint32_t *start,
    size_t ns, const uint32_t *colour, size_t nc, uint32_t threads)
{
    const size_t n = size_t(w) * h;
    if (!w || !h || len < n || ns <= nc)
        return;
    if (threads <= 1) {
        fillBand(px, n, w, 0, xy, start, colour, nc);
    } else {
        const size_t rows = bandRows(h, threads);
        parChunks(px, n, rows * w, threads,
            [&](size_t i, uint32_t *c, size_t cn) { fillBand(c, cn, w, i * rows, xy, start, colour, nc); });
    }
}
