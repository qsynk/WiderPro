#include "render/Effects.h"

#include "render/fx/FxUtil.h"

#include <QCoreApplication>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace wp {

namespace {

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

    void filmGrain(QImage &img, const Params &p, double ppu, int frame)
    {
        const double amount = std::clamp(p.num("amount", 0.08), 0.0, 1.0);
        if (amount <= 0.0)
            return;
        const int cell = std::max(1, int(std::lround(p.num("size", 1.0) * std::max(1.0, ppu))));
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
                    d[x] = qRgba(mul255(qRed(c), inv) + (wr ? a : 0),
                        mul255(qGreen(c), inv) + (wg ? a : 0), mul255(qBlue(c), inv) + (wb ? a : 0),
                        mul255(qAlpha(c), inv) + a);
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

    void paperTexture(QImage &img, const Params &p, double ppu)
    {
        const float amount = float(std::clamp(p.num("amount", 0.15), 0.0, 1.0));
        const float scale = float(std::max(0.05, p.num("scale", 1.0)) * std::max(0.25, ppu));
        const uint32_t seed = uint32_t(p.num("seed", 11));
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

    void vignette(QImage &img, const Params &p)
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
                    d[x] = qRgba((qRed(c) * inv + cr * ta) >> 8, (qGreen(c) * inv + cg * ta) >> 8,
                        (qBlue(c) * inv + cb * ta) >> 8, std::min(255, (qAlpha(c) * inv + 255 * ta) >> 8));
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
        QImage src = img.copy();
        if (spacing > 1.5) {
            // Blur along the motion direction only.
            const double r = spacing * 0.5;
            boxBlur(src, int(r * std::abs(std::cos(ang))), int(r * std::abs(std::sin(ang))), 1);
        }
        std::vector<int> ox(size_t(n) + 1), oy(size_t(n) + 1);
        for (int i = 0; i <= n; ++i) {
            const double t = (double(i) / n - 0.5) * dist;
            ox[size_t(i)] = int(std::lround(std::cos(ang) * t));
            oy[size_t(i)] = int(std::lround(std::sin(ang) * t));
        }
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

    void posterize(QImage &img, const Params &p)
    {
        const int levels = std::clamp(int(std::lround(p.num("levels", 6))), 2, 255);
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

bool effectChangesOverTime(const LayerEffect &effect)
{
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
    case T::Posterize:
        return false;
    case T::FilmGrain:
        return effect.params.value(QStringLiteral("animated"), true).toBool();
    }
    return true;
}

bool applyExtendedEffect(QImage &image, const LayerEffect &effect, double pixelsPerUnit, int frame)
{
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
    case T::Posterize:
        break;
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
        filmGrain(image, p, ppu, frame);
        break;
    case T::PaperTexture:
        paperTexture(image, p, ppu);
        break;
    case T::Vignette:
        vignette(image, p);
        break;
    case T::MotionBlur:
        motionBlur(image, p, ppu);
        break;
    case T::ColorGrade:
        colorGrade(image, p);
        break;
    case T::Outline:
        outline(image, p, ppu);
        break;
    case T::Posterize:
        posterize(image, p);
        break;
    default:
        break;
    }
    return true;
}

} // namespace wp
