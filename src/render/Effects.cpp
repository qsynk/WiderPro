#include "render/Effects.h"
#include "render/PaintMath.h"
#include "render/fx/VolumeLight.h"

#include <array>

#include "core/BrushLibrary.h"
#include "core/EffectCatalog.h"
#include "core/EffectParams.h"
#include "widerpro_rs.h"
#include <QBitArray>
#include <utility>
#include "render/fx/FxUtil.h"
#include "render/gpu/ComputeBlur.h"

#include <QCoreApplication>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>
#include <vector>

namespace wp {

namespace {

    // Rounds a (possibly NaN / huge, from untrusted JSON) double into [lo, hi] without UB.
    inline int safeRound(double v, int lo, int hi)
    {
        if (!(v == v))
            return lo;
        return int(std::lround(std::clamp(v, double(lo), double(hi))));
    }

    // A stored seed as uint32 without UB: NaN -> 0, out-of-range values clamp.
    inline uint32_t seedFrom(double v)
    {
        if (!(v == v))
            return 0;
        return uint32_t(std::clamp(v, 0.0, 4294967295.0));
    }

    using namespace fx;

    struct Params {
        const LayerEffect &e;
        double num(const char *key, double def) const
        {
            const QVariant v = e.params.value(QLatin1String(key));
            return v.isValid() ? v.toDouble() : def;
        }
        QColor col(const char *key, const QColor &def) const
        {
            const QVariant v = e.params.value(QLatin1String(key));
            return v.canConvert<QColor>() ? v.value<QColor>() : def;
        }
        bool flag(const char *key, bool def) const
        {
            const QVariant v = e.params.value(QLatin1String(key));
            return v.isValid() ? v.toBool() : def;
        }
    };

    inline uint32_t *rowOf(QImage &img, int y)
    {
        // Not scanLine(): the non-const overload may detach, which is not
        // safe from worker threads. Callers detach before going parallel.
        return reinterpret_cast<uint32_t *>(
            const_cast<uchar *>(img.constBits()) + qsizetype(y) * img.bytesPerLine());
    }
    inline const uint32_t *rowOf(const QImage &img, int y)
    {
        return reinterpret_cast<const uint32_t *>(img.constScanLine(y));
    }

    // Luminance (0..255) of the straight colour of a premultiplied pixel.
    inline int straightLuma(uint32_t c)
    {
        const int a = qAlpha(c);
        if (a == 0)
            return 0;
        const int l = (qRed(c) * 54 + qGreen(c) * 183 + qBlue(c) * 19) >> 8;
        return std::min(255, l * 255 / a);
    }

    // Keeps only pixels brighter than `threshold` (0..1), scaling softly.
    void brightPass(QImage &img, double threshold)
    {
        if (threshold <= 0.0)
            return;
        const double t = std::min(threshold, 0.999);
        const int th = int(t * 255.0);
        const int range = std::max(1, 255 - th);
        std::vector<uint16_t> lut(256);
        for (int l = 0; l < 256; ++l)
            lut[size_t(l)] = uint16_t(std::clamp((l - th) * 256 / range, 0, 256));
        parallelRows(img.height(), [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                uint32_t *p = rowOf(img, y);
                for (int x = 0; x < img.width(); ++x) {
                    const uint32_t c = p[x];
                    if (qAlpha(c) == 0)
                        continue;
                    const int f = lut[size_t(straightLuma(c))];
                    p[x] = f == 0 ? 0u
                                  : qRgba((qRed(c) * f) >> 8, (qGreen(c) * f) >> 8,
                                      (qBlue(c) * f) >> 8, (qAlpha(c) * f) >> 8);
                }
            }
        });
    }

    // dst = screen(dst, glow * intensity) or lighten, premultiplied.
    void compositeGlow(QImage &dst, const QImage &glow, double intensity, bool lighten)
    {
        const int k = int(std::clamp(intensity, 0.0, 8.0) * 256.0);
        parallelRows(dst.height(), [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                uint32_t *d = rowOf(dst, y);
                const uint32_t *g = rowOf(glow, y);
                for (int x = 0; x < dst.width(); ++x) {
                    const uint32_t s = g[x];
                    if (s == 0)
                        continue;
                    const uint32_t dc = d[x];
                    int sa = std::min(255, (qAlpha(s) * k) >> 8);
                    int sr = std::min(sa, (qRed(s) * k) >> 8);
                    int sg = std::min(sa, (qGreen(s) * k) >> 8);
                    int sb = std::min(sa, (qBlue(s) * k) >> 8);
                    if (lighten) {
                        d[x] = qRgba(std::max(sr, qRed(dc)), std::max(sg, qGreen(dc)),
                            std::max(sb, qBlue(dc)), std::max(sa, qAlpha(dc)));
                    } else {
                        d[x] = qRgba(sr + qRed(dc) - mul255(sr, qRed(dc)),
                            sg + qGreen(dc) - mul255(sg, qGreen(dc)),
                            sb + qBlue(dc) - mul255(sb, qBlue(dc)),
                            sa + qAlpha(dc) - mul255(sa, qAlpha(dc)));
                    }
                }
            }
        });
    }

    // dst += glow * tint * intensity (premultiplied, colour clamped to alpha).
    void addGlow(QImage &dst, const QImage &glow, const QColor &tint, double intensity)
    {
        const int k = int(std::clamp(intensity, 0.0, 8.0) * 256.0);
        const int tr = tint.red(), tg = tint.green(), tb = tint.blue();
        parallelRows(dst.height(), [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                uint32_t *d = rowOf(dst, y);
                const uint32_t *g = rowOf(glow, y);
                for (int x = 0; x < dst.width(); ++x) {
                    const uint32_t s = g[x];
                    if (s == 0)
                        continue;
                    const uint32_t dc = d[x];
                    const int ga = std::min(255, (qAlpha(s) * k) >> 8);
                    const int gr = std::min(255, (mul255(qRed(s), tr) * k) >> 8);
                    const int gg = std::min(255, (mul255(qGreen(s), tg) * k) >> 8);
                    const int gb = std::min(255, (mul255(qBlue(s), tb) * k) >> 8);
                    const int a = qAlpha(dc) + ga - mul255(qAlpha(dc), ga);
                    d[x] = qRgba(std::min(a, qRed(dc) + gr), std::min(a, qGreen(dc) + gg),
                        std::min(a, qBlue(dc) + gb), a);
                }
            }
        });
    }

    // ---- Effects --------------------------------------------------------------

    // fx::blur() does nothing below this radius; glow effects must then do nothing too.
    inline bool blurIsNoop(double radiusPx)
    {
        return std::lround(radiusPx / 3.0) < 1;
    }

    // Nearby silhouettes share a density field. Blur premultiplied colour
    // alongside alpha so a bridge carries the colours of both neighbours.
    void liquidShapes(QImage &img, const Params &p, double ppu)
    {
        auto bounded = [&](const char *key, double fallback, double lo, double hi) {
            const double value = p.num(key, fallback);
            return std::isfinite(value) ? std::clamp(value, lo, hi) : fallback;
        };
        const double radius = std::min(1200., bounded("radius", 16., 0., 400.) * ppu);
        if (blurIsNoop(radius))
            return;
        const double threshold = bounded("threshold", .38, .05, .95);
        const double softness = bounded("softness", .08, 0., 1.);
        const double low = std::max(0., threshold - softness * .5);
        const double high = std::min(1., threshold + softness * .5);
        // Map density to coverage once per possible input alpha, including
        // the hard edge setting. Zero coverage must stay transparent.
        std::array<int, 256> coverage {};
        for (int a = 1; a < 256; ++a) {
            const double density = a / 255.;
            const double t = high > low ? std::clamp((density - low) / (high - low), 0., 1.)
                                        : double(density >= threshold);
            coverage[a] = qRound(255. * t * t * (3. - 2. * t));
        }
        blur(img, radius);
        parallelRows(img.height(), [&](int first, int end) {
            for (int y = first; y < end; ++y) {
                auto *line = rowOf(img, y);
                for (int x = 0; x < img.width(); ++x) {
                    const auto c = line[x];
                    const int a = qAlpha(c), out = coverage[a];
                    if (out == a)
                        continue;
                    if (!out) {
                        line[x] = 0;
                        continue;
                    }
                    auto rescale = [=](int v) { return (v * out + a / 2) / a; };
                    line[x] = qRgba(rescale(qRed(c)), rescale(qGreen(c)), rescale(qBlue(c)), out);
                }
            }
        });
    }

    void diffusion(QImage &img, const Params &p, double ppu)
    {
        const double radius = p.num("radius", 18) * ppu;
        if (blurIsNoop(radius))
            return;
        const double intensity = p.num("intensity", 0.5);
        const QVariant m = p.e.params.value(QStringLiteral("mode"));
        bool lighten = false;
        if (m.typeId() == QMetaType::QString)
            lighten = m.toString().compare(QLatin1String("Lighten"), Qt::CaseInsensitive) == 0
                || m.toString() == QCoreApplication::translate("wp::Params", "Lighten");
        else
            lighten = m.toInt() == 1;
        QImage glow = img;
        glow.detach();
        brightPass(glow, p.num("threshold", 0.0));
        blur(glow, radius);
        compositeGlow(img, glow, intensity, lighten);
    }

    void bloom(QImage &img, const Params &p, double ppu)
    {
        if (blurIsNoop(p.num("radius", 24) * ppu))
            return;
        QImage glow = img;
        glow.detach();
        brightPass(glow, p.num("threshold", 0.75));
        blur(glow, p.num("radius", 24) * ppu);
        // A second, wider blur adds the soft halo.
        QImage wide = glow;
        wide.detach();
        blur(wide, p.num("radius", 24) * ppu * 2.5);
        const QColor tint = p.col("color", Qt::white);
        const double intensity = p.num("intensity", 1.0);
        addGlow(img, glow, tint, intensity * 0.8);
        addGlow(img, wide, tint, intensity * 0.6);
    }

    inline uint32_t sampleBilinear(
        const QImage &src, int w, int h, int x0, int y0, int fx, int fy)
    {
        // fx, fy in 0..256: weight of the pixel at +1.
        const int xa = std::clamp(x0, 0, w - 1), xb = std::clamp(x0 + 1, 0, w - 1);
        const int ya = std::clamp(y0, 0, h - 1), yb = std::clamp(y0 + 1, 0, h - 1);
        const uint32_t *r0 = rowOf(src, ya);
        const uint32_t *r1 = rowOf(src, yb);
        const uint32_t a = r0[xa], b = r0[xb], c = r1[xa], d = r1[xb];
        const int w00 = (256 - fx) * (256 - fy), w10 = fx * (256 - fy), w01 = (256 - fx) * fy,
                  w11 = fx * fy;
        auto mix = [&](int ca, int cb, int cc, int cd) {
            return (ca * w00 + cb * w10 + cc * w01 + cd * w11) >> 16;
        };
        return qRgba(mix(qRed(a), qRed(b), qRed(c), qRed(d)),
            mix(qGreen(a), qGreen(b), qGreen(c), qGreen(d)),
            mix(qBlue(a), qBlue(b), qBlue(c), qBlue(d)),
            mix(qAlpha(a), qAlpha(b), qAlpha(c), qAlpha(d)));
    }

    void chromaticAberration(QImage &img, const Params &p, double ppu)
    {
        const double amount = p.num("amount", 3) * ppu;
        if (amount < 0.01)
            return;
        const double ang = qDegreesToRadians(p.num("angle", 0));
        const double dx = std::cos(ang) * amount, dy = std::sin(ang) * amount;
        const QImage src = img.copy();
        const int w = img.width(), h = img.height();
        // Output(x) = src(x - shift): the red channel moves by +d, blue by -d.
        auto split = [](double v, int &whole, int &frac) {
            const double fl = std::floor(v);
            whole = int(fl);
            frac = int((v - fl) * 256.0);
        };
        int rx, rfx, ry, rfy, bx, bfx, by, bfy;
        split(-dx, rx, rfx);
        split(-dy, ry, rfy);
        split(dx, bx, bfx);
        split(dy, by, bfy);
        parallelRows(h, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                uint32_t *d = rowOf(img, y);
                const uint32_t *s = rowOf(src, y);
                for (int x = 0; x < w; ++x) {
                    const uint32_t r = sampleBilinear(src, w, h, x + rx, y + ry, rfx, rfy);
                    const uint32_t b = sampleBilinear(src, w, h, x + bx, y + by, bfx, bfy);
                    const uint32_t g = s[x];
                    const int a = std::max({ qAlpha(r), qAlpha(g), qAlpha(b) });
                    d[x] = qRgba(std::min(a, qRed(r)), std::min(a, qGreen(g)),
                        std::min(a, qBlue(b)), a);
                }
            }
        });
    }

    void filmGrain(QImage &img, const Params &p, double ppu, int frame, bool keepAlpha)
    {
        const double amount = std::clamp(p.num("amount", 0.08), 0.0, 1.0);
        if (amount <= 0.0)
            return;
        const int cell = std::max(1, safeRound(p.num("size", 1.0) * std::max(1.0, ppu), 1, 100000));
        const bool mono = p.flag("monochrome", true);
        const uint32_t seed = p.flag("animated", true) ? uint32_t(frame) * 7919u + 17u : 17u;
        const int k = int(amount * 256.0);
        parallelRows(img.height(), [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                uint32_t *d = rowOf(img, y);
                const int cy = y / cell;
                for (int x = 0; x < img.width(); ++x) {
                    const int cx = x / cell;
                    const uint32_t h = hash2(cx, cy, seed);
                    // Triangular distribution in [-1, 1] from two 8 bit uniforms.
                    const int n1 = int(h & 0xFF) + int((h >> 8) & 0xFF) - 255;
                    int t, wr, wg, wb;
                    if (mono) {
                        t = std::abs(n1);
                        wr = wg = wb = n1 > 0 ? 1 : 0;
                    } else {
                        const int n2 = int((h >> 16) & 0xFF) + int((h >> 24) & 0xFF) - 255;
                        const int n3 = int(hash32(h) & 0xFF) * 2 - 255;
                        t = (std::abs(n1) + std::abs(n2) + std::abs(n3)) / 3;
                        wr = n1 > 0;
                        wg = n2 > 0;
                        wb = n3 > 0;
                    }
                    const int a = std::min(255, (t * k) >> 8);
                    if (a == 0)
                        continue;
                    const uint32_t c = d[x];
                    const int inv = 255 - a;
                    const int ca = qAlpha(c);
                    const int add = keepAlpha ? mul255(a, ca) : a; // Grain only on the art
                    const int na = keepAlpha ? ca : mul255(ca, inv) + a;
                    d[x] = qRgba(std::min(na, mul255(qRed(c), inv) + (wr ? add : 0)),
                        std::min(na, mul255(qGreen(c), inv) + (wg ? add : 0)),
                        std::min(na, mul255(qBlue(c), inv) + (wb ? add : 0)), na);
                }
            }
        });
    }

    // Paper grain in 0..1 (0.5 = neutral) at device pixel (x, y).
    inline float paperAt(float x, float y, float scale, uint32_t seed)
    {
        const float s = 1.0f / scale;
        // Soft mottling over two octaves.
        const float v = 0.6f * valueNoise(x * s * 0.05f, y * s * 0.05f, seed)
            + 0.4f * valueNoise(x * s * 0.21f, y * s * 0.21f, seed + 1);
        // Fine tooth.
        const float tooth = unit(
            hash2(int(std::floor(x * s * 0.8f)), int(std::floor(y * s * 0.8f)), seed + 3));
        // Fibres: noise stretched along two diagonal directions.
        const float u1 = (x + y) * 0.7071f * s, w1 = (x - y) * 0.7071f * s;
        const float fibres
            = std::max(valueNoise(u1 * 0.9f, w1 * 0.07f, seed + 4), valueNoise(w1 * 0.9f, u1 * 0.07f, seed + 5));
        const float fibreMask = std::clamp((fibres - 0.6f) * 4.0f, 0.0f, 1.0f);
        const float g = 0.6f * v + 0.3f * tooth + 0.05f + (tooth - 0.5f) * fibreMask * 0.5f;
        return std::clamp(g, 0.0f, 1.0f);
    }

    // Work in drawing coordinates relative to each connected colour island.
    // A cel replacement can move one island without moving the layer or the
    // other islands. No history is needed for seeking or out-of-order export.
    void zoneTexture(QImage &img, const Params &p, const QTransform &localToPixel)
    {
        const QColor target = p.col("zoneColor", Qt::black);
        const int tolerance = safeRound(p.num("tolerance", 12), 0, 255);
        const double amount = std::clamp(p.num("amount", .15), 0., 1.);
        const double scale = std::clamp(p.num("scale", 1.), .2, 8.);
        const uint32_t seed = seedFrom(p.num("seed", 11));
        bool ok = false;
        const auto inverse = localToPixel.inverted(&ok);
        if (!ok || !(amount > 0) || !std::isfinite(scale) || !target.isValid())
            return;
        const int mode = safeRound(p.num("grain", 0), 0, 2);
        // Use the immutable built-ins, never the user's mutable brush library
        // from a render thread.
        static const auto grains = [] {
            std::array<QImage, 3> tiles;
            for (const auto &brush : builtinBrushPresets()) {
                if (brush.id == "builtin.charcoal")
                    tiles[1] = brush.texture.image;
                if (brush.id == "builtin.oil")
                    tiles[2] = brush.texture.image;
            }
            return tiles;
        }();
        const QImage &tile = grains[mode];
        const int w = img.width(), h = img.height();
        QBitArray pending(qsizetype(w) * h);
        for (int y = 0; y < h; ++y) {
            const auto *line = rowOf(img, y);
            for (int x = 0; x < w; ++x) {
                if (!qAlpha(line[x]))
                    continue;
                const auto c = qUnpremultiply(line[x]);
                if (std::abs(qRed(c) - target.red()) <= tolerance
                    && std::abs(qGreen(c) - target.green()) <= tolerance
                    && std::abs(qBlue(c) - target.blue()) <= tolerance)
                    pending.setBit(qsizetype(y) * w + x);
            }
        }

        // Queue horizontal spans instead of a point per pixel on large flats.
        struct Span {
            int left, right, y;
        };
        QVector<Span> runs;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                if (!pending.testBit(qsizetype(y) * w + x))
                    continue;
                runs.clear();
                QPointF sum;
                double count = 0;
                auto take = [&](int u, int v) {
                    const qsizetype base = qsizetype(v) * w;
                    int left = u, right = u;
                    while (left && pending.testBit(base + left - 1))
                        --left;
                    while (right < w - 1 && pending.testBit(base + right + 1))
                        ++right;
                    for (int i = left; i <= right; ++i)
                        pending.clearBit(base + i);
                    const int n = right - left + 1;
                    sum += QPointF((double(left) + right) * .5, v) * n;
                    count += n;
                    runs.append(Span { left, right, v });
                    return right;
                };
                take(x, y);
                for (qsizetype i = 0; i < runs.size(); ++i) {
                    const Span r = runs[i];
                    for (int v : { r.y - 1, r.y + 1 }) {
                        if (v < 0 || v >= h)
                            continue;
                        for (int u = r.left; u <= r.right; ++u)
                            if (pending.testBit(qsizetype(v) * w + u))
                                u = take(u, v);
                    }
                }
                const QPointF origin = inverse.map(sum / count);
                for (const auto &r : std::as_const(runs)) {
                    auto *line = rowOf(img, r.y);
                    for (int u = r.left; u <= r.right; ++u) {
                        QPointF pos = (inverse.map(QPointF(u, r.y)) - origin) / scale;
                        if (!(std::abs(pos.x()) < 1.e8 && std::abs(pos.y()) < 1.e8))
                            continue;
                        double value;
                        if (tile.isNull())
                            value = paperAt(float(pos.x()), float(pos.y()), 1, seed);
                        else {
                            auto wrap = [](double v, int size) {
                                return (int(std::floor(v)) % size + size) % size;
                            };
                            value = tile.constScanLine(wrap(pos.y() + seed,
                                        tile.height()))[wrap(pos.x() + seed * 7., tile.width())]
                                / 255.;
                        }
                        const auto c = line[u];
                        const int a = qAlpha(c);
                        const int delta = qRound((value - .5) * amount * a);
                        auto tint = [&](int k) { return std::clamp(k + delta, 0, a); };
                        line[u] = qRgba(tint(qRed(c)), tint(qGreen(c)), tint(qBlue(c)), a);
                    }
                }
            }
        }
    }

    void paperTexture(QImage &img, const Params &p, double ppu)
    {
        const float amount = float(std::clamp(p.num("amount", 0.15), 0.0, 1.0));
        const float scale = float(std::max(0.05, p.num("scale", 1.0)) * std::max(0.25, ppu));
        const uint32_t seed = seedFrom(p.num("seed", 11));
        parallelRows(img.height(), [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                uint32_t *d = rowOf(img, y);
                for (int x = 0; x < img.width(); ++x) {
                    const uint32_t c = d[x];
                    const int a = qAlpha(c);
                    if (a == 0)
                        continue;
                    const float v = paperAt(float(x), float(y), scale, seed);
                    const int f = int((1.0f + amount * (v - 0.5f) * 1.8f) * 256.0f);
                    d[x] = qRgba(std::min(a, (qRed(c) * f) >> 8), std::min(a, (qGreen(c) * f) >> 8),
                        std::min(a, (qBlue(c) * f) >> 8), a);
                }
            }
        });
    }

    void vignette(QImage &img, const Params &p, bool keepAlpha)
    {
        const double amount = std::clamp(p.num("amount", 0.4), 0.0, 1.0);
        const double softness = std::clamp(p.num("softness", 0.6), 0.0, 1.0);
        const QColor col = p.col("color", Qt::black);
        const double strength = amount * col.alphaF();
        if (strength <= 0.0)
            return;
        const int w = img.width(), h = img.height();
        const double cx = (w - 1) * 0.5, cy = (h - 1) * 0.5;
        const double R = std::max(1.0, std::sqrt(cx * cx + cy * cy));
        const double e0 = 0.95 - softness * 0.9, e1 = 1.05;
        const int cr = col.red(), cg = col.green(), cb = col.blue();
        parallelRows(h, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                uint32_t *d = rowOf(img, y);
                const double dy = (y - cy) / R;
                for (int x = 0; x < w; ++x) {
                    const double dx = (x - cx) / R;
                    const double r = std::sqrt(dx * dx + dy * dy);
                    double t = std::clamp((r - e0) / (e1 - e0), 0.0, 1.0);
                    if (t <= 0.0)
                        continue;
                    t = t * t * (3.0 - 2.0 * t) * strength;
                    const int ta = int(t * 256.0 + 0.5);
                    const int inv = 256 - ta;
                    const uint32_t c = d[x];
                    const int a = qAlpha(c);
                    const int na = keepAlpha ? a : std::min(255, (a * inv + 255 * ta) >> 8);
                    const int vr = keepAlpha ? mul255(cr, a) : cr;
                    const int vg = keepAlpha ? mul255(cg, a) : cg;
                    const int vb = keepAlpha ? mul255(cb, a) : cb;
                    d[x] = qRgba(std::min(na, (qRed(c) * inv + vr * ta) >> 8),
                        std::min(na, (qGreen(c) * inv + vg * ta) >> 8),
                        std::min(na, (qBlue(c) * inv + vb * ta) >> 8), na);
                }
            }
        });
    }

    void motionBlur(QImage &img, const Params &p, double ppu)
    {
        double dist = p.num("distance", 24) * ppu;
        if (!(dist >= 1.0)) // Also rejects NaN
            return;
        // Offsets are ints and index the source image: bound them.
        dist = std::min(dist, 4096.0);
        const double ang = qDegreesToRadians(p.num("angle", 0));
        const int n = int(std::clamp(std::lround(dist / 2.0), 2L, 20L));
        const double spacing = dist / n;
        const double r = spacing > 1.5 ? spacing * 0.5 : 0.0;
        const int rx = int(r * std::abs(std::cos(ang)));
        const int ry = int(r * std::abs(std::sin(ang)));
        std::vector<int> ox(size_t(n) + 1), oy(size_t(n) + 1);
        for (int i = 0; i <= n; ++i) {
            const double t = (double(i) / n - 0.5) * dist;
            ox[size_t(i)] = int(std::lround(std::cos(ang) * t));
            oy[size_t(i)] = int(std::lround(std::sin(ang) * t));
        }
        // Keep offset rounding on the CPU. A single transfer handles the
        // optional prefilter and the distinct clamp-to-edge motion samples.
        if (gpu::computeBlur(img, rx, ry, 1, nullptr, { ox, oy }))
            return;
        QImage src = img.copy();
        if (rx || ry)
            boxBlur(src, rx, ry, 1);
        const int w = img.width(), h = img.height();
        const int cnt = n + 1;
        const uint32_t *srcBits = reinterpret_cast<const uint32_t *>(src.constBits());
        const size_t stride = size_t(src.bytesPerLine() / 4);
        parallelRows(h, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                uint32_t *d = rowOf(img, y);
                int minox = 0, maxox = 0;
                bool rowsOk = true;
                for (int i = 0; i < cnt; ++i) {
                    minox = std::min(minox, ox[size_t(i)]);
                    maxox = std::max(maxox, ox[size_t(i)]);
                    const int yy = y + oy[size_t(i)];
                    rowsOk = rowsOk && yy >= 0 && yy < h;
                }
                const int xa = rowsOk ? std::min(w, -minox) : w;
                const int xb = rowsOk ? std::max(xa, w - maxox) : w;
                auto sample = [&](int x, bool safe) {
                    uint32_t rb = 0, ag = 0; // Two packed 16-bit lanes each
                    for (int i = 0; i < cnt; ++i) {
                        int xx = x + ox[size_t(i)];
                        int yy = y + oy[size_t(i)];
                        if (!safe) {
                            xx = std::clamp(xx, 0, w - 1);
                            yy = std::clamp(yy, 0, h - 1);
                        }
                        const uint32_t c = srcBits[size_t(yy) * stride + size_t(xx)];
                        rb += c & 0x00ff00ffU;
                        ag += (c >> 8) & 0x00ff00ffU;
                    }
                    const uint32_t n32 = uint32_t(cnt);
                    d[x] = (((ag >> 16) / n32) << 24) | (((rb >> 16) / n32) << 16)
                        | (((ag & 0xffffU) / n32) << 8) | ((rb & 0xffffU) / n32);
                };
                for (int x = 0; x < xa; ++x)
                    sample(x, false);
                for (int x = xa; x < xb; ++x)
                    sample(x, true);
                for (int x = xb; x < w; ++x)
                    sample(x, false);
            }
        });
    }

    void colorGrade(QImage &img, const Params &p)
    {
        const QColor lift = p.col("lift", QColor(0, 0, 0));
        const QColor gamma = p.col("gamma", QColor(128, 128, 128));
        const QColor gain = p.col("gain", QColor(255, 255, 255));
        const float sat = float(p.num("saturation", 1.0));
        const float temp = float(p.num("temperature", 0.0)) / 100.0f;
        const float tint = float(p.num("tint", 0.0)) / 100.0f;
        const int lifts[3] = { lift.red(), lift.green(), lift.blue() };
        const int gammas[3] = { gamma.red(), gamma.green(), gamma.blue() };
        const int gains[3] = { gain.red(), gain.green(), gain.blue() };
        std::vector<float> lut(3 * 256);
        for (int ch = 0; ch < 3; ++ch) {
            const float lf = lifts[ch] / 255.0f, gn = gains[ch] / 255.0f;
            const float gm = std::max(0.05f, gammas[ch] / 128.0f);
            for (int i = 0; i < 256; ++i) {
                const float in = i / 255.0f;
                float v = lf + in * (gn - lf);
                v = std::pow(std::clamp(v, 0.0f, 1.0f), 1.0f / gm);
                lut[size_t(ch * 256 + i)] = v;
            }
        }
        const float *lr = lut.data(), *lg = lut.data() + 256, *lb = lut.data() + 512;
        parallelRows(img.height(), [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                uint32_t *d = rowOf(img, y);
                for (int x = 0; x < img.width(); ++x) {
                    const uint32_t c = d[x];
                    const int a = qAlpha(c);
                    if (a == 0)
                        continue;
                    int r = qRed(c), g = qGreen(c), b = qBlue(c);
                    if (a != 255) {
                        r = std::min(255, (r * 255 + a / 2) / a);
                        g = std::min(255, (g * 255 + a / 2) / a);
                        b = std::min(255, (b * 255 + a / 2) / a);
                    }
                    float fr = lr[r], fg = lg[g], fb = lb[b];
                    const float l = 0.2126f * fr + 0.7152f * fg + 0.0722f * fb;
                    fr = l + (fr - l) * sat;
                    fg = l + (fg - l) * sat;
                    fb = l + (fb - l) * sat;
                    fr *= 1.0f + 0.25f * temp;
                    fb *= 1.0f - 0.25f * temp;
                    fg *= 1.0f - 0.2f * tint;
                    fr *= 1.0f + 0.1f * tint;
                    fb *= 1.0f + 0.1f * tint;
                    const int ir = clamp255(int(fr * 255.0f + 0.5f));
                    const int ig = clamp255(int(fg * 255.0f + 0.5f));
                    const int ib = clamp255(int(fb * 255.0f + 0.5f));
                    d[x] = a == 255 ? qRgba(ir, ig, ib, 255)
                                    : qRgba(mul255(ir, a), mul255(ig, a), mul255(ib, a), a);
                }
            }
        });
    }


    // ---- Colour adjustments ---------------------------------------------------

    // Calls f(r, g, b) on the straight (unpremultiplied) colour of every
    // non-transparent pixel and stores the result premultiplied again.
    template <class F> void mapStraight(QImage &img, F f)
    {
        parallelRows(img.height(), [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                uint32_t *d = rowOf(img, y);
                for (int x = 0; x < img.width(); ++x) {
                    const uint32_t c = d[x];
                    const int a = qAlpha(c);
                    if (a == 0)
                        continue;
                    int r = qRed(c), g = qGreen(c), b = qBlue(c);
                    if (a != 255) {
                        r = std::min(255, (r * 255 + a / 2) / a);
                        g = std::min(255, (g * 255 + a / 2) / a);
                        b = std::min(255, (b * 255 + a / 2) / a);
                    }
                    f(r, g, b);
                    d[x] = a == 255 ? qRgba(r, g, b, 255)
                                    : qRgba(mul255(r, a), mul255(g, a), mul255(b, a), a);
                }
            }
        });
    }

    void toneCurve(QImage &img, const Params &p)
    {
        const ResponseCurve master = curveFromVariant(p.e.params.value(QStringLiteral("master")));
        const ResponseCurve chans[3] = { curveFromVariant(p.e.params.value(QStringLiteral("red"))),
            curveFromVariant(p.e.params.value(QStringLiteral("green"))),
            curveFromVariant(p.e.params.value(QStringLiteral("blue"))) };
        if (master.isLinear() && chans[0].isLinear() && chans[1].isLinear() && chans[2].isLinear())
            return;
        // Channel curve first, then the master curve.
        uint8_t lut[3][256];
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < 256; ++i)
                lut[c][i] = uint8_t(std::clamp(
                    int(std::lround(master.map(chans[c].map(i / 255.0)) * 255.0)), 0, 255));
        mapStraight(img, [&](int &r, int &g, int &b) {
            r = lut[0][r];
            g = lut[1][g];
            b = lut[2][b];
        });
    }

    void levels(QImage &img, const Params &p)
    {
        const int channel = std::clamp(safeRound(p.num("channel", 0), 0, 3), 0, 3);
        const double inB = std::clamp(p.num("inBlack", 0), 0.0, 254.0);
        const double inW = std::clamp(p.num("inWhite", 255), inB + 1.0, 255.0);
        const double gamma = std::clamp(p.num("gamma", 1.0), 0.1, 10.0);
        const double outB = std::clamp(p.num("outBlack", 0), 0.0, 255.0);
        const double outW = std::clamp(p.num("outWhite", 255), 0.0, 255.0);
        uint8_t lut[256];
        for (int i = 0; i < 256; ++i) {
            const double v = std::clamp((i - inB) / (inW - inB), 0.0, 1.0);
            const double o = outB + std::pow(v, 1.0 / gamma) * (outW - outB);
            lut[i] = uint8_t(std::clamp(int(std::lround(o)), 0, 255));
        }
        mapStraight(img, [&](int &r, int &g, int &b) {
            if (channel == 0 || channel == 1)
                r = lut[r];
            if (channel == 0 || channel == 2)
                g = lut[g];
            if (channel == 0 || channel == 3)
                b = lut[b];
        });
    }

    // Weights of the shadow, midtone and highlight ranges at channel value v
    // (0..1), each reaching 0.7 at its peak.
    struct ToneWeights {
        double shadows, midtones, highlights;
    };
    inline ToneWeights toneWeights(double v)
    {
        constexpr double a = 0.25, b = 1.0 / 3.0, scale = 0.7;
        const double s = std::clamp((v - b) / -a + 0.5, 0.0, 1.0) * scale;
        const double m = std::clamp((v - b) / a + 0.5, 0.0, 1.0)
            * std::clamp((v + b - 1.0) / -a + 0.5, 0.0, 1.0) * scale;
        const double h = std::clamp((v + b - 1.0) / a + 0.5, 0.0, 1.0) * scale;
        return { s, m, h };
    }

    inline double hslLightness(double r, double g, double b)
    {
        return (std::max({ r, g, b }) + std::min({ r, g, b })) * 0.5;
    }

    // Sets the HSL lightness of (r, g, b) to `l` keeping hue and saturation.
    void setLightness(double &r, double &g, double &b, double l)
    {
        const double mx = std::max({ r, g, b }), mn = std::min({ r, g, b });
        const double d = mx - mn;
        double h = 0, s = 0;
        const double l0 = (mx + mn) * 0.5;
        if (d > 1e-9) {
            s = l0 > 0.5 ? d / (2.0 - mx - mn) : d / (mx + mn);
            if (mx == r)
                h = (g - b) / d + (g < b ? 6.0 : 0.0);
            else if (mx == g)
                h = (b - r) / d + 2.0;
            else
                h = (r - g) / d + 4.0;
            h /= 6.0;
        }
        if (s <= 0.0) {
            r = g = b = l;
            return;
        }
        const double q = l < 0.5 ? l * (1.0 + s) : l + s - l * s;
        const double pp = 2.0 * l - q;
        auto chan = [&](double t) {
            t = std::fmod(t + 1.0, 1.0);
            if (t < 1.0 / 6.0)
                return pp + (q - pp) * 6.0 * t;
            if (t < 0.5)
                return q;
            if (t < 2.0 / 3.0)
                return pp + (q - pp) * (2.0 / 3.0 - t) * 6.0;
            return pp;
        };
        r = chan(h + 1.0 / 3.0);
        g = chan(h);
        b = chan(h - 1.0 / 3.0);
    }

    void colorBalance(QImage &img, const Params &p)
    {
        // [range][channel]: cyan-red, magenta-green, yellow-blue
        static const char *const keys[3][3] = { { "shadowsCR", "shadowsMG", "shadowsYB" },
            { "midtonesCR", "midtonesMG", "midtonesYB" },
            { "highlightsCR", "highlightsMG", "highlightsYB" } };
        double amount[3][3];
        bool any = false;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) {
                amount[r][c] = std::clamp(p.num(keys[r][c], 0.0), -100.0, 100.0) / 100.0;
                any = any || amount[r][c] != 0.0;
            }
        if (!any)
            return;
        const bool preserve = p.flag("preserveLuminosity", true);
        // Offset added to a channel value, per channel and input value.
        float add[3][256];
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < 256; ++i) {
                const ToneWeights w = toneWeights(i / 255.0);
                add[c][i] = float(amount[0][c] * w.shadows + amount[1][c] * w.midtones
                    + amount[2][c] * w.highlights);
            }
        mapStraight(img, [&](int &ri, int &gi, int &bi) {
            double r = ri / 255.0, g = gi / 255.0, b = bi / 255.0;
            const double l0 = hslLightness(r, g, b);
            r = std::clamp(r + add[0][ri], 0.0, 1.0);
            g = std::clamp(g + add[1][gi], 0.0, 1.0);
            b = std::clamp(b + add[2][bi], 0.0, 1.0);
            if (preserve)
                setLightness(r, g, b, l0);
            ri = clamp255(int(std::lround(r * 255.0)));
            gi = clamp255(int(std::lround(g * 255.0)));
            bi = clamp255(int(std::lround(b * 255.0)));
        });
    }

    // ---- Radial and spin blur ---------------------------------------------------

    // Bilinear sample of a premultiplied image at continuous pixel coordinates
    // (pixel centres at +0.5); outside the image is transparent. Adds
    // weight * (a, r, g, b) to acc.
    inline void accumulateBilinear(const QImage &src, int w, int h, float px, float py, float acc[4])
    {
        const float fx = px - 0.5f, fy = py - 0.5f;
        const float flx = std::floor(fx), fly = std::floor(fy);
        const int x0 = int(flx), y0 = int(fly);
        const float tx = fx - flx, ty = fy - fly;
        const float wgt[4] = { (1 - tx) * (1 - ty), tx * (1 - ty), (1 - tx) * ty, tx * ty };
        for (int k = 0; k < 4; ++k) {
            const int x = x0 + (k & 1), y = y0 + (k >> 1);
            if (x < 0 || y < 0 || x >= w || y >= h)
                continue;
            const uint32_t c = rowOf(src, y)[x];
            acc[0] += wgt[k] * qAlpha(c);
            acc[1] += wgt[k] * qRed(c);
            acc[2] += wgt[k] * qGreen(c);
            acc[3] += wgt[k] * qBlue(c);
        }
    }

    QRect paintedBounds(const QImage &img); // Below, with the effects that need it

    // Most samples per pixel, by quality (draft, good, best).
    constexpr int kBlurSamples[3] = { 8, 20, 48 };

    // Shared by radial (zoom) and spin blur: each output pixel averages samples
    // taken along a ray through the centre (radial) or an arc around it (spin).
    void centreBlur(QImage &img, const Params &p, double ppu, const QTransform *s2p, bool spin)
    {
        const int w = img.width(), h = img.height();
        const QPointF stageCentre(p.num("centerX", 0), p.num("centerY", 0));
        const QPointF c = s2p ? s2p->map(stageCentre)
                              : QPointF(w * 0.5, h * 0.5) + stageCentre * ppu;
        const int quality = std::clamp(safeRound(p.num("quality", 1), 0, 2), 0, 2);
        // Extent: zoom fraction of the distance, or the arc angle in radians.
        const double extent = spin ? qDegreesToRadians(std::clamp(p.num("angle", 20), 0.0, 180.0))
                                   : std::clamp(p.num("amount", 20), 0.0, 100.0) / 100.0;
        if (extent <= 0.0 || w == 0 || h == 0)
            return;
        double maxR = 0;
        for (const QPointF &corner : { QPointF(0, 0), QPointF(w, 0), QPointF(0, h), QPointF(w, h) })
            maxR = std::max(maxR, std::hypot(corner.x() - c.x(), corner.y() - c.y()));
        // Pixels the farthest sample moves; no point taking more samples than that.
        const double travel = extent * maxR;
        if (travel < 0.5)
            return;
        const int n = std::clamp(int(std::ceil(travel)), 2, kBlurSamples[quality]);
        const size_t count = size_t(n);
        std::vector<float> cs(count), sn(count), sc(count);
        for (int i = 0; i < n; ++i) {
            const double t = double(i) / (n - 1) - 0.5;
            sc[size_t(i)] = float(1.0 + extent * t); // Radial scale
            cs[size_t(i)] = float(std::cos(extent * t)); // Spin rotation
            sn[size_t(i)] = float(std::sin(extent * t));
        }
        const QImage src = img.copy();
        // Samples off the art add nothing: a pixel whose ray or arc stays
        // clear of it is clear, without taking a single sample. Art seldom
        // fills the picture, so most pixels are done here.
        const QRect painted = paintedBounds(src);
        if (painted.isEmpty())
            return;
        const float left = painted.left() - 2.0f, right = painted.left() + painted.width() + 2.0f;
        const float top = painted.top() - 2.0f, bottom = painted.top() + painted.height() + 2.0f;
        const float nearest = float(1.0 - extent * 0.5), farthest = float(1.0 + extent * 0.5);
        const float ec = float(std::cos(extent * 0.5)), es = float(std::sin(extent * 0.5));
        const float cx = float(c.x()), cy = float(c.y());
        const float inv = 1.0f / float(n);
        parallelRows(h, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                uint32_t *d = rowOf(img, y);
                for (int x = 0; x < w; ++x) {
                    const float vx = x + 0.5f - cx, vy = y + 0.5f - cy;
                    // The ends of what is sampled, and how far an arc bulges
                    // beyond the straight line between them.
                    float ax, ay, bx, by, bulge = 0;
                    if (spin) {
                        ax = cx + vx * ec + vy * es;
                        ay = cy - vx * es + vy * ec;
                        bx = cx + vx * ec - vy * es;
                        by = cy + vx * es + vy * ec;
                        bulge = std::sqrt(vx * vx + vy * vy) * (1.0f - ec);
                    } else {
                        ax = cx + vx * nearest;
                        ay = cy + vy * nearest;
                        bx = cx + vx * farthest;
                        by = cy + vy * farthest;
                    }
                    if (std::max(ax, bx) + bulge < left || std::min(ax, bx) - bulge > right
                        || std::max(ay, by) + bulge < top || std::min(ay, by) - bulge > bottom) {
                        d[x] = 0;
                        continue;
                    }
                    float acc[4] = { 0, 0, 0, 0 };
                    for (int i = 0; i < n; ++i) {
                        float qx, qy;
                        if (spin) {
                            qx = cx + vx * cs[size_t(i)] - vy * sn[size_t(i)];
                            qy = cy + vx * sn[size_t(i)] + vy * cs[size_t(i)];
                        } else {
                            qx = cx + vx * sc[size_t(i)];
                            qy = cy + vy * sc[size_t(i)];
                        }
                        accumulateBilinear(src, w, h, qx, qy, acc);
                    }
                    const int a = std::clamp(int(acc[0] * inv + 0.5f), 0, 255);
                    d[x] = qRgba(std::min(a, int(acc[1] * inv + 0.5f)),
                        std::min(a, int(acc[2] * inv + 0.5f)), std::min(a, int(acc[3] * inv + 0.5f)), a);
                }
            }
        });
    }

    // Felzenszwalb squared Euclidean distance transform, one dimension.
    void edt1d(const float *f, float *d, int n, int *v, float *z)
    {
        int k = 0;
        v[0] = 0;
        z[0] = -1e30f;
        z[1] = 1e30f;
        auto intersect = [&](int q, int p) {
            return ((f[q] + float(q) * float(q)) - (f[p] + float(p) * float(p)))
                / float(2 * q - 2 * p);
        };
        for (int q = 1; q < n; ++q) {
            float s = intersect(q, v[k]);
            while (s <= z[k]) {
                --k;
                s = intersect(q, v[k]);
            }
            ++k;
            v[k] = q;
            z[k] = s;
            z[k + 1] = 1e30f;
        }
        k = 0;
        for (int q = 0; q < n; ++q) {
            while (z[k + 1] < float(q))
                ++k;
            const float dq = float(q - v[k]);
            d[q] = dq * dq + f[v[k]];
        }
    }

    void outline(QImage &img, const Params &p, double ppu)
    {
        const double width = std::clamp(p.num("width", 3) * ppu, 0.0, 200.0);
        const QColor col = p.col("color", Qt::white);
        if (width <= 0.0 || col.alpha() == 0)
            return;
        const int w = img.width(), h = img.height();
        const float INF = 1e10f;
        std::vector<float> dist(size_t(w) * size_t(h));
        std::vector<char> any(size_t(h), 0);
        parallelRows(h, [&](int y0, int y1) {
            std::vector<int> v(size_t(w) + 1);
            std::vector<float> z(size_t(w) + 2);
            std::vector<float> out(static_cast<size_t>(w));
            for (int y = y0; y < y1; ++y) {
                const uint32_t *s = rowOf(img, y);
                float *f = dist.data() + size_t(y) * size_t(w);
                bool has = false;
                for (int x = 0; x < w; ++x) {
                    const bool solid = qAlpha(s[x]) >= 64;
                    f[x] = solid ? 0.0f : INF;
                    has = has || solid;
                }
                any[size_t(y)] = has;
                if (has) {
                    edt1d(f, out.data(), w, v.data(), z.data());
                    std::copy(out.begin(), out.end(), f);
                }
            }
        });
        if (std::none_of(any.begin(), any.end(), [](char c) { return c != 0; }))
            return;
        parallelBands(w, 32, [&](int x0, int x1) {
            std::vector<int> v(size_t(h) + 1);
            std::vector<float> z(size_t(h) + 2);
            std::vector<float> col1(static_cast<size_t>(h));
            std::vector<float> out(static_cast<size_t>(h));
            for (int x = x0; x < x1; ++x) {
                for (int y = 0; y < h; ++y)
                    col1[size_t(y)] = dist[size_t(y) * size_t(w) + size_t(x)];
                edt1d(col1.data(), out.data(), h, v.data(), z.data());
                for (int y = 0; y < h; ++y)
                    dist[size_t(y) * size_t(w) + size_t(x)] = out[size_t(y)];
            }
        });
        const float r = float(width);
        const int cr = col.red(), cg = col.green(), cb = col.blue();
        const float ca = float(col.alphaF());
        parallelRows(h, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                uint32_t *d = rowOf(img, y);
                const float *f = dist.data() + size_t(y) * size_t(w);
                for (int x = 0; x < w; ++x) {
                    const uint32_t c = d[x];
                    if (qAlpha(c) == 255 || f[x] > (r + 1.0f) * (r + 1.0f))
                        continue;
                    const float cov = std::clamp(r + 0.5f - std::sqrt(f[x]), 0.0f, 1.0f) * ca;
                    if (cov <= 0.0f)
                        continue;
                    // Outline colour behind the existing pixel.
                    const int oa = int(cov * 255.0f + 0.5f);
                    const int room = 255 - qAlpha(c);
                    const int k = mul255(oa, room);
                    d[x] = qRgba(qRed(c) + mul255(cr, k), qGreen(c) + mul255(cg, k),
                        qBlue(c) + mul255(cb, k), qAlpha(c) + k);
                }
            }
        });
    }

    void adjustLuminance(QImage &img, const Params &p)
    {
        using T = LayerEffect::Type;
        const auto mode = p.e.type;
        const auto threshold = safeRound(p.num("threshold", 128), 0, 255);
        const auto amount = safeRound(p.num("amount", 1) * 255, 0, 255);
        std::array<QRgb, 256> lut {};
        if (mode == T::GradientMap) {
            const QColor dark = p.col("shadow", Qt::black), light = p.col("highlight", Qt::white);
            for (int i = 0; i < 256; ++i)
                lut[i] = qPremultiply(paint::interpolate(dark, light, i / 255., false).rgba());
        }
        parallelRows(img.height(), [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                auto *row = rowOf(img, y);
                for (int x = 0; x < img.width(); ++x) {
                    const auto px = row[x];
                    const int a = qAlpha(px);
                    if (!a)
                        continue;
                    if (mode == T::InvertColours) {
                        const auto inv = [=](int c) {
                            return (c * (255 - amount) + (a - c) * amount + 127) / 255;
                        };
                        row[x] = qRgba(inv(qRed(px)), inv(qGreen(px)), inv(qBlue(px)), a);
                        continue;
                    }
                    const auto rgb = qUnpremultiply(px);
                    const int v = (54 * qRed(rgb) + 183 * qGreen(rgb) + 19 * qBlue(rgb) + 128) >> 8;
                    if (mode == T::Binarization) {
                        const int c = v >= threshold ? a : 0;
                        row[x] = qRgba(c, c, c, a);
                    } else {
                        const auto c = lut[v];
                        row[x] = qRgba(mul255(qRed(c), a), mul255(qGreen(c), a),
                            mul255(qBlue(c), a), mul255(qAlpha(c), a));
                    }
                }
            }
        });
    }

    void posterize(QImage &img, const Params &p)
    {
        const int levels = std::clamp(safeRound(p.num("levels", 6), 2, 255), 2, 255);
        uint8_t lut[256];
        for (int i = 0; i < 256; ++i)
            lut[i] = uint8_t(std::lround(std::floor(i * (levels - 1) / 255.0 + 0.5) * 255.0 / (levels - 1)));
        parallelRows(img.height(), [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                uint32_t *d = rowOf(img, y);
                for (int x = 0; x < img.width(); ++x) {
                    const uint32_t c = d[x];
                    const int a = qAlpha(c);
                    if (a == 0)
                        continue;
                    if (a == 255) {
                        d[x] = qRgba(lut[qRed(c)], lut[qGreen(c)], lut[qBlue(c)], 255);
                        continue;
                    }
                    const int r = lut[std::min(255, (qRed(c) * 255 + a / 2) / a)];
                    const int g = lut[std::min(255, (qGreen(c) * 255 + a / 2) / a)];
                    const int b = lut[std::min(255, (qBlue(c) * 255 + a / 2) / a)];
                    d[x] = qRgba(mul255(r, a), mul255(g, a), mul255(b, a), a);
                }
            }
        });
    }

} // namespace

namespace {

    // The parameters in the order of the catalogue, as the library wants them.
    QVector<double> rustValues(const EffectInfo &info, const LayerEffect &effect)
    {
        QVector<double> out;
        out.reserve(info.params.size());
        for (const ParamSpec &s : info.params) {
            const QVariant v = effect.params.value(s.key, info.defaults.value(s.key));
            if (s.kind == ParamSpec::Kind::Color) {
                const QColor c = v.value<QColor>();
                out << double(c.isValid() ? c.rgba() : info.defaults.value(s.key).value<QColor>().rgba());
            } else {
                const double n = v.toDouble(); // Files can hold anything
                out << (std::isfinite(n) ? n : info.defaults.value(s.key).toDouble());
            }
        }
        return out;
    }

    // The part of the picture that is not clear.
    QRect paintedBounds(const QImage &img)
    {
        const int w = img.width(), h = img.height();
        auto row = [&](int y) { return reinterpret_cast<const QRgb *>(img.constScanLine(y)); };
        auto clear = [&](int y) {
            const QRgb *p = row(y);
            return std::all_of(p, p + w, [](QRgb c) { return c == 0; });
        };
        int top = 0, bottom = h - 1;
        while (top < h && clear(top))
            ++top;
        if (top == h)
            return {};
        while (clear(bottom))
            --bottom;
        int left = w, right = -1;
        for (int y = top; y <= bottom; ++y) {
            const QRgb *p = row(y);
            for (int x = 0; x < left; ++x)
                if (p[x]) {
                    left = x;
                    break;
                }
            for (int x = w - 1; x > right; --x)
                if (p[x]) {
                    right = x;
                    break;
                }
        }
        return QRect(QPoint(left, top), QPoint(right, bottom));
    }

    WpFxView rustView(const QImage &image, double ppu, int frame, const QTransform *stageToPixel,
        bool keepAlpha, double fps)
    {
        const QTransform t = stageToPixel
            ? *stageToPixel
            : QTransform(ppu, 0, 0, ppu, image.width() / 2.0, image.height() / 2.0);
        return { ppu, { t.m11(), t.m12(), t.m21(), t.m22(), t.dx(), t.dy() }, double(frame), fps,
            keepAlpha ? 1 : 0 };
    }

    void applyRust(QImage &image, const EffectInfo &info, const LayerEffect &effect, double ppu,
        int frame, const QTransform *stageToPixel, bool keepAlpha, double fps)
    {
        ensurePremultiplied(image);
        const QVector<double> values = rustValues(info, effect);
        WpFxView view = rustView(image, ppu, frame, stageToPixel, keepAlpha, fps);
        const int kind = int(info.type), count = int(values.size());
        // Most drawings fill a small part of the picture, and the effect needs
        // only that part and what it can reach from there.
        const double reach = wp_fx_reach(kind, values.constData(), count, &view);
        QRect part = image.rect();
        if (reach >= 0) {
            const QRect painted = paintedBounds(image);
            if (painted.isEmpty())
                return;
            const int r = int(std::min(100000.0, std::ceil(reach))) + 1;
            part = painted.adjusted(-r, -r, r, r).intersected(image.rect());
        }
        const bool whole = double(part.width()) * part.height()
            > 0.8 * double(image.width()) * image.height();
        if (whole) {
            wp_fx_apply(kind, reinterpret_cast<uint32_t *>(image.bits()), image.width(), image.height(),
                values.constData(), count, &view);
            return;
        }
        QImage piece = image.copy(part);
        view.to_pixel[4] -= part.x();
        view.to_pixel[5] -= part.y();
        if (piece.isNull()
            || wp_fx_apply(kind, reinterpret_cast<uint32_t *>(piece.bits()), piece.width(),
                   piece.height(), values.constData(), count, &view)
                != 1)
            return;
        for (int y = 0; y < piece.height(); ++y)
            std::memcpy(image.scanLine(part.y() + y) + part.x() * 4, piece.constScanLine(y),
                size_t(piece.width()) * 4);
    }

} // namespace

double rustEffectReach(const LayerEffect &effect, double pixelsPerUnit)
{
    const EffectInfo *info = effectInfo(effect.type);
    if (!info || !info->inRust)
        return 0;
    const QVector<double> values = rustValues(*info, effect);
    const WpFxView view { pixelsPerUnit, { pixelsPerUnit, 0, 0, pixelsPerUnit, 0, 0 }, 0, 24, 0 };
    return wp_fx_reach(int(effect.type), values.constData(), int(values.size()), &view);
}

bool effectChangesOverTime(const LayerEffect &effect)
{
    if (effect.isAnimated())
        return true;
    if (const EffectInfo *info = effectInfo(effect.type); !info || info->inRust) {
        if (!info)
            return false; // Made by a newer version: nothing is drawn
        const QVector<double> values = rustValues(*info, effect);
        return wp_fx_moves(int(effect.type), values.constData(), int(values.size())) != 0;
    }
    using T = LayerEffect::Type;
    switch (effect.type) {
    case T::Blur:
    case T::Glow:
    case T::DropShadow:
    case T::ColorAdjust:
    case T::Tint:
    case T::Diffusion:
    case T::Bloom:
    case T::ChromaticAberration:
    case T::PaperTexture:
    case T::Vignette:
    case T::MotionBlur:
    case T::ColorGrade:
    case T::Outline:
    case T::LiquidShapes:
    case T::GradientMap:
    case T::Binarization:
    case T::InvertColours:
    case T::Posterize:
    case T::ToneCurve:
    case T::Levels:
    case T::ColorBalance:
    case T::RadialBlur:
    case T::SpinBlur:
    case T::MatteTone: // Depends on another layer, which the caches handle (layerReadsOtherLayers)
    case T::ColourOverride:
        return false;
    case T::VolumeLight:
        return fx::movingLight(effect);
    case T::FilmGrain:
        return effect.params.value(QStringLiteral("animated"), true).toBool();
    }
    return true;
}

bool applyExtendedEffect(QImage &image, const LayerEffect &effect, double pixelsPerUnit, int frame,
    const QTransform *stageToPixel, bool keepAlpha, double fps)
{
    if (const EffectInfo *info = effectInfo(effect.type); !info || info->inRust) {
        if (info && !image.isNull())
            applyRust(image, *info, effect, pixelsPerUnit > 0 ? pixelsPerUnit : 1.0, frame,
                stageToPixel, keepAlpha, fps);
        return true;
    }
    using T = LayerEffect::Type;
    switch (effect.type) {
    case T::Diffusion:
    case T::Bloom:
    case T::ChromaticAberration:
    case T::FilmGrain:
    case T::PaperTexture:
    case T::Vignette:
    case T::MotionBlur:
    case T::ColorGrade:
    case T::Outline:
    case T::LiquidShapes:
    case T::GradientMap:
    case T::Binarization:
    case T::InvertColours:
    case T::Posterize:
    case T::ToneCurve:
    case T::Levels:
    case T::ColorBalance:
    case T::RadialBlur:
    case T::SpinBlur:
        break;
    case T::VolumeLight:
        if (!image.isNull()) {
            ensurePremultiplied(image);
            fx::volumeLight(image, effect, pixelsPerUnit, frame, stageToPixel);
        }
        return true;
    case T::MatteTone:
    case T::ColourOverride:
        return true; // Not image filters: the renderer applies them (needs scene / drawing)
    default:
        return false;
    }
    if (image.isNull())
        return true;
    ensurePremultiplied(image);
    image.detach();
    const Params p { effect };
    const double ppu = pixelsPerUnit > 0 ? pixelsPerUnit : 1.0;
    switch (effect.type) {
    case T::Diffusion:
        diffusion(image, p, ppu);
        break;
    case T::Bloom:
        bloom(image, p, ppu);
        break;
    case T::ChromaticAberration:
        chromaticAberration(image, p, ppu);
        break;
    case T::FilmGrain:
        filmGrain(image, p, ppu, frame, keepAlpha);
        break;
    case T::PaperTexture:
        if (p.flag("followZone", false))
            zoneTexture(image, p, stageToPixel ? *stageToPixel : QTransform::fromScale(ppu, ppu));
        else
            paperTexture(image, p, ppu);
        break;
    case T::Vignette:
        vignette(image, p, keepAlpha);
        break;
    case T::MotionBlur:
        motionBlur(image, p, ppu);
        break;
    case T::ColorGrade:
        colorGrade(image, p);
        break;
    case T::LiquidShapes:
        liquidShapes(image, p, ppu);
        break;
    case T::Outline:
        outline(image, p, ppu);
        break;
    case T::GradientMap:
    case T::Binarization:
    case T::InvertColours:
        adjustLuminance(image, p);
        break;
    case T::Posterize:
        posterize(image, p);
        break;
    case T::ToneCurve:
        toneCurve(image, p);
        break;
    case T::Levels:
        levels(image, p);
        break;
    case T::ColorBalance:
        colorBalance(image, p);
        break;
    case T::RadialBlur:
        centreBlur(image, p, ppu, stageToPixel, false);
        break;
    case T::SpinBlur:
        centreBlur(image, p, ppu, stageToPixel, true);
        break;
    default:
        break;
    }
    return true;
}

void applyMatteTone(QImage &image, const QImage &matteIn, const LayerEffect &effect,
    double pixelsPerUnit, double matteOpacity)
{
    if (image.isNull() || matteIn.size() != image.size())
        return;
    ensurePremultiplied(image);
    image.detach();
    const Params p { effect };
    const double ppu = pixelsPerUnit > 0 ? pixelsPerUnit : 1.0;
    QImage matte = matteIn;
    ensurePremultiplied(matte);
    matte.detach();
    const double softness = std::clamp(p.num("softness", 0), 0.0, 400.0) * ppu;
    if (!blurIsNoop(softness))
        blur(matte, softness);
    const QColor col = p.col("color", QColor(90, 100, 160));
    const bool highlight = choiceParam(effect.params, QStringLiteral("mode"),
                               { QStringLiteral("tone"), QStringLiteral("highlight") }, 0)
        == 1;
    const double strength = std::clamp(p.num("opacity", 1.0), 0.0, 1.0) * col.alphaF()
        * std::clamp(matteOpacity, 0.0, 1.0);
    if (strength <= 0.0)
        return;
    const int cr = col.red(), cg = col.green(), cb = col.blue();
    parallelRows(image.height(), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            uint32_t *d = rowOf(image, y);
            const uint32_t *m = rowOf(matte, y);
            for (int x = 0; x < image.width(); ++x) {
                const int ma = qAlpha(m[x]);
                const uint32_t c = d[x];
                const int a = qAlpha(c);
                if (ma == 0 || a == 0)
                    continue;
                const double k = ma / 255.0 * strength;
                // Premultiplied channels: tone scales them by the shadow colour,
                // highlight screens the colour in (over the pixel's own alpha).
                auto mix = [&](int pc, int tone) {
                    const double t = tone / 255.0;
                    const double v = highlight ? pc + k * t * (a - pc) : pc * (1.0 - k + k * t);
                    return std::clamp(int(std::lround(v)), 0, a);
                };
                d[x] = qRgba(mix(qRed(c), cr), mix(qGreen(c), cg), mix(qBlue(c), cb), a);
            }
        }
    });
}

} // namespace wp
