#include "BitmapFilters.h"

#include <QColorSpace>
#include <QObject>
#include <QVector>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace wp::filters {
namespace {
    using K = Kind;
    constexpr double pi = std::numbers::pi;
    constexpr auto format = QImage::Format_ARGB32_Premultiplied;
    bool stopped(const std::atomic_bool *c)
    {
        return c && c->load(std::memory_order_relaxed);
    }
    const QRgb *row(const QImage &i, int y)
    {
        return reinterpret_cast<const QRgb *>(i.constScanLine(y));
    }
    QRgb *output(QImage &i, int y)
    {
        return reinterpret_cast<QRgb *>(i.scanLine(y));
    }
    QRgb at(const QImage &i, int x, int y)
    {
        return row(i, std::clamp(y, 0, i.height() - 1))[std::clamp(x, 0, i.width() - 1)];
    }
    int light(QRgb p)
    {
        return qGray(p) + 255 - qAlpha(p);
    }
    QRgb mix(QRgb a, QRgb b, double t)
    {
        auto m = [t](int u, int v) { return int(u + (v - u) * t + 0.5); };
        return qRgba(m(qRed(a), qRed(b)), m(qGreen(a), qGreen(b)), m(qBlue(a), qBlue(b)),
            m(qAlpha(a), qAlpha(b)));
    }
    QRgb sample(const QImage &i, double x, double y, double sharpen = 0)
    {
        x = std::clamp(x, 0., i.width() - 1.);
        y = std::clamp(y, 0., i.height() - 1.);
        int u = int(x), v = int(y);
        auto edge = [sharpen](QRgb a, QRgb b, double t) {
            // Steepen the interpolation curve only across high-contrast edges.
            double contrast = std::min(
                1., (std::abs(light(a) - light(b)) + std::abs(qAlpha(a) - qAlpha(b))) / 128.);
            return mix(a, b, t + sharpen * contrast * t * (1 - t) * (2 * t - 1));
        };
        return edge(edge(at(i, u, v), at(i, u + 1, v), x - u),
            edge(at(i, u, v + 1), at(i, u + 1, v + 1), x - u), y - v);
    }

    // Circular aperture, not a separable box. Rolling scanline prefix sums
    // keep each pixel O(radius) even with a different focus distance per pixel.
    struct Sum {
        int r = 0, g = 0, b = 0, a = 0;
        Sum operator+(Sum o) const { return { r + o.r, g + o.g, b + o.b, a + o.a }; }
        Sum operator-(Sum o) const { return { r - o.r, g - o.g, b - o.b, a - o.a }; }
        QRgb mean(int n) const
        {
            return qRgba((r + n / 2) / n, (g + n / 2) / n, (b + n / 2) / n, (a + n / 2) / n);
        }
    };
    void lens(const QImage &src, QImage &dst, const Settings &s, const std::atomic_bool *c)
    {
        const int w = src.width(), h = src.height(), span = 2 * s.radius + 1;
        QVector<Sum> sums(span * (w + 1));
        auto prefix = [&](int y) { return sums.data() + (y % span) * (w + 1); };
        int chord[33][33] = { };
        for (int r = 0; r <= s.radius; ++r)
            for (int dy = 0; dy <= r; ++dy)
                chord[r][dy] = int(std::sqrt(r * r - dy * dy));
        int next = 0;
        for (int y = 0; y < h; ++y) {
            if (stopped(c))
                return;
            while (next < h && next <= y + s.radius) {
                auto *p = prefix(next);
                auto *line = row(src, next++);
                for (int x = 0; x < w; ++x) {
                    auto v = line[x];
                    p[x + 1] = p[x] + Sum { qRed(v), qGreen(v), qBlue(v), qAlpha(v) };
                }
            }
            auto *out = output(dst, y);
            for (int x = 0; x < w; ++x) {
                int r = s.radius;
                if (!s.depth.isNull()) {
                    int z = qGray(s.depth.pixel(int(qint64(x) * s.depth.width() / w),
                        int(qint64(y) * s.depth.height() / h)));
                    r = qRound(
                        r * std::abs(z - s.focus) / double(std::max(s.focus, 255 - s.focus)));
                }
                Sum sum;
                int n = 0;
                for (int j = std::max(0, y - r); j <= std::min(h - 1, y + r); ++j) {
                    int dx = chord[r][std::abs(j - y)], lo = std::max(0, x - dx),
                        hi = std::min(w, x + dx + 1);
                    auto *p = prefix(j);
                    sum = sum + (p[hi] - p[lo]);
                    n += hi - lo;
                }
                out[x] = sum.mean(n);
            }
        }
    }

    QRgb warp(const QImage &i, int x, int y, const Settings &s)
    {
        const double cx = (i.width() - 1) * .5, cy = (i.height() - 1) * .5;
        double dx = x - cx, dy = y - cy;
        const double a = s.amount * .01, period = 2 * pi / s.wavelength;
        if (s.kind == K::Wave)
            return sample(i, x + a * s.wavelength * .5 * std::sin(period * y), y);
        const double radius = std::hypot(dx, dy), limit = std::min(i.width(), i.height()) * .5;
        const double t = radius / limit;
        if (s.kind == K::Polar) {
            // Positive wraps a rectangular strip around the centre. Negative unwraps.
            double u, v;
            if (a > 0) {
                u = (std::atan2(dy, dx) / (2 * pi) + .5) * (i.width() - 1);
                v = t * (i.height() - 1);
            } else {
                double angle = 2 * pi * (x / double(std::max(1, i.width() - 1)) - .5);
                double r = limit * y / std::max(1, i.height() - 1);
                u = cx + r * std::cos(angle);
                v = cy + r * std::sin(angle);
            }
            return sample(
                i, std::lerp(double(x), u, std::abs(a)), std::lerp(double(y), v, std::abs(a)));
        }
        if (radius == 0)
            return row(i, y)[x];
        if (s.kind == K::Ripple) {
            double k = 1 + a * s.wavelength * .25 * std::sin(radius * period) / radius;
            return sample(i, cx + dx * k, cy + dy * k);
        }
        if (t >= 1)
            return row(i, y)[x];
        if (s.kind == K::Twirl) {
            double angle = a * 2 * pi * (1 - t) * (1 - t), sn = std::sin(angle),
                   cs = std::cos(angle);
            return sample(i, cx + dx * cs - dy * sn, cy + dy * cs + dx * sn);
        }
        double k
            = s.kind == K::Pinch ? std::pow(t, std::pow(2., -a) - 1.) : 1. - a * (1. - t * t) * .48;
        return sample(i, cx + dx * k, cy + dy * k);
    }

    // Bilateral prefilter rejects neighbours across colour and alpha edges.
    QImage denoise(const QImage &src, int amount, const std::atomic_bool *c)
    {
        if (!amount)
            return src;
        QImage result(src.size(), format);
        if (result.isNull())
            return { };
        const double sigma = 4 + amount * .45;
        for (int y = 0; y < src.height(); ++y) {
            if (stopped(c))
                return { };
            auto *out = output(result, y);
            for (int x = 0; x < src.width(); ++x) {
                auto p = row(src, y)[x];
                double r = 0, g = 0, b = 0, a = 0, total = 0;
                for (int j = -1; j <= 1; ++j)
                    for (int k = -1; k <= 1; ++k) {
                        auto v = at(src, x + k, y + j);
                        auto sq = [](int d) { return d * d; };
                        int d = sq(qRed(v) - qRed(p)) + sq(qGreen(v) - qGreen(p))
                            + sq(qBlue(v) - qBlue(p)) + sq(qAlpha(v) - qAlpha(p));
                        double weight
                            = (j ? 1 : 2) * (k ? 1 : 2) * std::exp(-d / (6 * sigma * sigma));
                        total += weight;
                        r += weight * qRed(v);
                        g += weight * qGreen(v);
                        b += weight * qBlue(v);
                        a += weight * qAlpha(v);
                    }
                out[x] = mix(p,
                    qRgba(
                        qRound(r / total), qRound(g / total), qRound(b / total), qRound(a / total)),
                    amount * .01);
            }
        }
        return result;
    }
    // A sliding box keeps full precision until the final division. Averaging
    // premultiplied channels over summed alpha excludes transparent neighbours.
    void sharpen(const QImage &src, QImage &dst, const Settings &s, const std::atomic_bool *cancel)
    {
        const int radius = s.kind == K::Sharpen ? 1 : s.radius;
        const int threshold = s.kind == K::Sharpen ? 0 : s.threshold;
        const int w = src.width(), h = src.height();
        QVector<Sum> columns(w);
        auto update = [&](int y, int sign) {
            const auto *line = row(src, std::clamp(y, 0, h - 1));
            for (int x = 0; x < w; ++x) {
                const auto p = line[x];
                const Sum pixel { qRed(p), qGreen(p), qBlue(p), qAlpha(p) };
                columns[x] = sign > 0 ? columns[x] + pixel : columns[x] - pixel;
            }
        };
        for (int j = -radius; j <= radius; ++j)
            update(j, 1);
        for (int y = 0; y < h && !stopped(cancel); ++y) {
            if (y) {
                update(y - radius - 1, -1);
                update(y + radius, 1);
            }
            Sum box;
            for (int j = -radius; j <= radius; ++j)
                box = box + columns[std::clamp(j, 0, w - 1)];
            auto *out = output(dst, y);
            for (int x = 0; x < w; ++x) {
                if (x) {
                    box = box - columns[std::max(0, x - radius - 1)];
                    box = box + columns[std::min(w - 1, x + radius)];
                }
                const auto p = row(src, y)[x];
                const int a = qAlpha(p);
                if (!a) {
                    out[x] = 0;
                    continue;
                }
                auto channel = [&](int v, int sum) {
                    const double detail = v - double(sum) * a / box.a;
                    if (std::abs(detail) * 255 <= threshold * a)
                        return v;
                    return std::clamp(qRound(v + detail * s.strength / 100.), 0, a);
                };
                out[x] = qRgba(channel(qRed(p), box.r), channel(qGreen(p), box.g),
                    channel(qBlue(p), box.b), a);
            }
        }
    }
    QRgb ink(const QImage &src, int x, int y, const Settings &s)
    {
        auto l = [&](int dx, int dy) { return light(at(src, x + dx, y + dy)); };
        int gx = l(1, -1) + 2 * l(1, 0) + l(1, 1) - l(-1, -1) - 2 * l(-1, 0) - l(-1, 1);
        int gy = l(-1, 1) + 2 * l(0, 1) + l(1, 1) - l(-1, -1) - 2 * l(0, -1) - l(1, -1);
        double edge = std::clamp((std::hypot(gx, gy) / 4 - s.threshold) / 32., 0., 1.);
        if (s.kind == K::Tones) {
            // A 45 degree clustered-dot screen. Invert the dots in the shadows.
            double pitch = s.spacing * std::sqrt(2.);
            double u = std::remainder((x + y) / pitch, 1.), v = std::remainder((x - y) / pitch, 1.);
            double density = 1. - l(0, 0) / 255.;
            bool shadow = density > .5;
            if (shadow) {
                u = .5 - std::abs(u);
                v = .5 - std::abs(v);
                density = 1 - density;
            }
            double dot = density == 0
                ? 0.
                : std::clamp(.5 + s.spacing * (std::sqrt(density / pi) - std::hypot(u, v)), 0., 1.);
            edge = std::max(edge, shadow ? 1. - dot : dot);
        }
        return qRgba(0, 0, 0, qRound(edge * 255));
    }
}
Result process(const QImage &input, const Settings &s, const std::atomic_bool *c)
{
    if (input.isNull() || s.kind < K::Lens || s.kind > K::Unsharp || s.strength < 0
        || s.strength > 500 || (s.kind == K::Unsharp && !s.radius) || s.radius < 0 || s.radius > 32
        || s.focus < 0 || s.focus > 255 || s.amount < -100 || s.amount > 100 || s.wavelength < 2
        || s.wavelength > 2048 || s.factor < 2 || s.factor > 4 || s.smoothing < 0
        || s.smoothing > 100 || s.threshold < 0 || s.threshold > 255 || s.spacing < 2
        || s.spacing > 128)
        return { { }, QObject::tr("Invalid bitmap or filter parameters.") };
    int factor = s.kind == K::Smooth ? s.factor : 1;
    if (input.width() > 32768 / factor || input.height() > 32768 / factor
        || qint64(input.width()) * input.height() * factor * factor > 64000000)
        return { { }, QObject::tr("Output exceeds 32,768 pixels per side or 64 megapixels.") };
    if (stopped(c))
        return { { }, QObject::tr("Cancelled") };
    QImage src = input.convertToFormat(format);
    QImage dst(input.size() * factor, format);
    if (src.isNull() || dst.isNull())
        return { { }, QObject::tr("Insufficient memory for filter.") };
    if (s.kind == K::Smooth)
        src = denoise(src, s.smoothing, c);
    if (stopped(c))
        return { { }, QObject::tr("Cancelled") };
    if (src.isNull())
        return { { }, QObject::tr("Insufficient memory for smoothing.") };
    if (s.kind == K::Lens)
        lens(src, dst, s, c);
    else if (s.kind == K::Sharpen || s.kind == K::Unsharp)
        sharpen(src, dst, s, c);
    else
        for (int y = 0; y < dst.height(); ++y) {
            if (stopped(c))
                break;
            auto *out = output(dst, y);
            for (int x = 0; x < dst.width(); ++x) {
                if (s.kind == K::Smooth)
                    out[x] = sample(
                        src, (x + .5) / factor - .5, (y + .5) / factor - .5, s.smoothing * .01);
                else if (s.kind == K::Lines || s.kind == K::Tones)
                    out[x] = ink(src, x, y, s);
                else
                    out[x] = warp(src, x, y, s);
            }
        }
    if (stopped(c))
        return { { }, QObject::tr("Cancelled") };
    dst.setColorSpace(input.colorSpace());
    return { dst, { }, factor };
}
}
