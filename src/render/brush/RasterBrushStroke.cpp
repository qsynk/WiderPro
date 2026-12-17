// Raster brush engine. See RasterBrushStroke.h and docs/BRUSHES.md.
//
// Coordinates: the stroke works in "reference pixels": the pixel grid of the
// canvas as it was when the stroke began. BitmapCanvas::ensureCovers may
// grow the image and move its origin by whole pixels mid-stroke; the shift
// between the reference grid and the current image is recomputed per dab, so
// the coverage buffer and the saved original pixels stay valid.
//
// Normal/Behind/Erase: `cov` holds the stroke's coverage (0..1, float) and
// `orig` the pixels as they were before the stroke, over the area touched.
// Each dab raises the coverage towards the dab's opacity ceiling and the
// affected canvas pixels are recomposed from `orig` (exactly, however many
// dabs overlap). Smudge and Blur work on the canvas pixels directly.

#include "render/brush/RasterBrushStroke.h"

#include "render/AlphaLock.h"
#include "render/PaintMath.h"

#include <QColor>
#include <QImage>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <new>
#include <vector>

namespace wp {

namespace {

constexpr double kPi = 3.14159265358979323846;

double fract(double v)
{
    return v - std::floor(v);
}

inline float smooth(float t)
{
    return t * t * (3.0f - 2.0f * t);
}

// Grayscale tip with a mip chain for good minification.
struct TipImage {
    std::vector<QImage> levels; // Format_Grayscale8
    int width = 0, height = 0;

    bool build(const QImage &src)
    {
        if (src.isNull() || src.width() < 1 || src.height() < 1)
            return false;
        QImage g = src.convertToFormat(QImage::Format_Grayscale8);
        if (g.width() > 2048 || g.height() > 2048)
            g = g.scaled(2048, 2048, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        width = g.width();
        height = g.height();
        levels.push_back(g);
        while (levels.back().width() > 4 && levels.back().height() > 4) {
            const QImage &p = levels.back();
            levels.push_back(p.scaled(std::max(1, p.width() / 2), std::max(1, p.height() / 2),
                Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        }
        return true;
    }

    // Bilinear sample at image-pixel coordinates of `level` (pixel centres at +0.5);
    // outside the image is 0.
    static float sample(const QImage &img, float x, float y)
    {
        x -= 0.5f;
        y -= 0.5f;
        const int x0 = int(std::floor(x)), y0 = int(std::floor(y));
        const float fx = x - x0, fy = y - y0;
        const int w = img.width(), h = img.height();
        auto at = [&](int ix, int iy) -> float {
            if (ix < 0 || iy < 0 || ix >= w || iy >= h)
                return 0.0f;
            return img.constScanLine(iy)[ix];
        };
        const float a = at(x0, y0) * (1 - fx) + at(x0 + 1, y0) * fx;
        const float b = at(x0, y0 + 1) * (1 - fx) + at(x0 + 1, y0 + 1) * fx;
        return (a * (1 - fy) + b * fy) * (1.0f / 255.0f);
    }
};

struct Rgbf {
    float r = 0, g = 0, b = 0, a = 0; // Premultiplied, 0..255
};

} // namespace

struct RasterBrushStroke::Impl {
    BrushPreset preset;
    QColor color;
    double units = 1.0;
    BitmapCanvas *canvas = nullptr;
    bool active = false;

    // Random
    quint32 random = 12345u;
    double nextRandom()
    {
        random = random * 1664525u + 1013904223u;
        quint32 x = random;
        x ^= x >> 15;
        return double(x >> 8) / double(1u << 24);
    }

    // Path state
    PenSample last;
    double toNext = 0.0; // Drawing units until the next dab
    double spacing = 0.0; // Distance between dabs as last assigned by placeDab
    double distance = 0.0; // Stage px
    double speed = 0.0; // Stage px / s, smoothed
    double dirValue = 0.0; // 0..1 stroke direction
    QRectF changed;

    // Reference grid
    QPointF refOrigin;
    QPoint shift; // reference px = canvas px + shift

    // Per-stroke buffers (reference px)
    QRect region;
    std::vector<float> cov;
    QImage orig;
    std::vector<QRgb> strokeRgb; // Only with colour jitter
    bool jitter = false;

    // Smudge
    Rgbf carry;
    bool carryValid = false;

    // Colour mixing of painting brushes (Normal blend, mixing > 0): the
    // colour the brush carries, premultiplied-free RGB 0..255.
    QColor carried;

    // doBlur scratch buffers, reused across dabs.
    std::vector<float> blurSrc, blurTmp, blurOut;

    // Lock transparent pixels: the canvas as it was when the stroke began
    // (reference px = its pixels).
    bool lockAlpha = false;
    std::function<double(const QPointF &)> clip; // Selection coverage
    QImage lockRef; // Also the reference for the selection clip

    TipImage tip;
    bool imageTip = false;
    std::vector<float> mask; // Scratch

    bool usesCoverage() const
    {
        return preset.blend == BrushBlend::Normal || preset.blend == BrushBlend::Behind
            || preset.blend == BrushBlend::Erase;
    }

    // ---- geometry helpers ------------------------------------------------

    void syncShift()
    {
        shift = QPoint(int(std::lround((canvas->origin.x() - refOrigin.x()) / canvas->scale)),
            int(std::lround((canvas->origin.y() - refOrigin.y()) / canvas->scale)));
    }
    QRect canvasRectRef() const
    {
        return QRect(QPoint(0, 0), canvas->image.size()).translated(shift);
    }
    QPointF toRefPx(const QPointF &local) const { return (local - refOrigin) / canvas->scale; }
    QRectF refPxToLocal(const QRect &r) const
    {
        return QRectF(refOrigin + QPointF(r.left(), r.top()) * canvas->scale,
            QSizeF(r.width() * canvas->scale, r.height() * canvas->scale));
    }
    quint32 *canvasRow(int refY, int refX)
    {
        return reinterpret_cast<quint32 *>(canvas->image.scanLine(refY - shift.y())) + (refX - shift.x());
    }

    // ---- pen state -------------------------------------------------------

    PenState penState(const PenSample &s)
    {
        PenState pen;
        pen.pressure = std::clamp(s.pressure, 0.0, 1.0);
        pen.tiltAltitude = PenState::altitudeFromTilt(s.tiltX, s.tiltY);
        pen.tiltDirection = PenState::directionFromTilt(s.tiltX, s.tiltY);
        pen.rotation = fract(s.rotation / 360.0);
        pen.strokeDirection = dirValue;
        pen.velocity = std::clamp(speed / std::max(1.0, preset.velocityRange), 0.0, 1.0);
        pen.random = nextRandom();
        pen.fade = std::clamp(distance / std::max(1.0, preset.fadeLength), 0.0, 1.0);
        return pen;
    }

    // ---- region buffers --------------------------------------------------

    // False when the buffers cannot be allocated (huge canvas, low memory):
    // the dab is then skipped instead of writing through a null image.
    bool ensureRegion(const QRect &need)
    {
        if (!region.isNull() && region.contains(need))
            return true;
        QRect target = need;
        if (!region.isNull())
            target = target.united(region);
        // Grow with headroom so long strokes do not reallocate per dab.
        target = target.adjusted(-48, -48, 48, 48).intersected(canvasRectRef().united(region));
        target = target.united(need);
        const int w = target.width(), h = target.height();
        constexpr qint64 kMaxRegionPixels = qint64(64) * 1024 * 1024; // As BitmapCanvas
        if (w <= 0 || h <= 0 || qint64(w) * h > kMaxRegionPixels)
            return false;
        std::vector<float> ncov;
        std::vector<QRgb> nrgb;
        try {
            ncov.assign(size_t(w) * size_t(h), 0.0f);
            if (jitter)
                nrgb.assign(size_t(w) * size_t(h), 0u);
        } catch (const std::bad_alloc &) {
            return false;
        }
        QImage norig(w, h, QImage::Format_ARGB32_Premultiplied);
        if (norig.isNull())
            return false;
        // Untouched canvas pixels are the originals.
        const QRect cr = canvasRectRef();
        norig.fill(Qt::transparent);
        const QRect fromCanvas = target.intersected(cr);
        for (int y = fromCanvas.top(); y <= fromCanvas.bottom(); ++y)
            std::memcpy(reinterpret_cast<quint32 *>(norig.scanLine(y - target.top()))
                    + (fromCanvas.left() - target.left()),
                canvasRow(y, fromCanvas.left()), size_t(fromCanvas.width()) * 4);
        if (!region.isNull()) {
            for (int y = region.top(); y <= region.bottom(); ++y) {
                const int oy = y - region.top(), ny = y - target.top();
                std::memcpy(reinterpret_cast<quint32 *>(norig.scanLine(ny))
                        + (region.left() - target.left()),
                    orig.constScanLine(oy), size_t(region.width()) * 4);
                std::memcpy(&ncov[size_t(ny) * w + (region.left() - target.left())],
                    &cov[size_t(oy) * region.width()], size_t(region.width()) * sizeof(float));
                if (jitter)
                    std::memcpy(&nrgb[size_t(ny) * w + (region.left() - target.left())],
                        &strokeRgb[size_t(oy) * region.width()], size_t(region.width()) * sizeof(QRgb));
            }
        }
        region = target;
        cov.swap(ncov);
        orig = norig;
        strokeRgb.swap(nrgb);
        return true;
    }

    // ---- masks -----------------------------------------------------------

    // Writes the dab's mask (0..1) for `rect` (reference px) into `mask`.
    // Returns false when the dab covers nothing.
    bool buildMask(const BrushDab &d, double sizePx, const QPointF &center, const QRect &rect,
        double &areaScale)
    {
        const int w = rect.width(), h = rect.height();
        mask.assign(size_t(w) * size_t(h), 0.0f);
        areaScale = 1.0;
        const bool aa = preset.antialias;
        const double ang = d.angle * kPi / 180.0;
        const float ca = float(std::cos(ang)), sa = float(std::sin(ang));
        const float cx = float(center.x()), cy = float(center.y());
        const float rnd = float(std::clamp(d.roundness, 0.05, 1.0));

        if (!imageTip) {
            double diameter = std::max(sizePx, 0.0);
            constexpr double kMinDiameter = 1.5;
            if (diameter < kMinDiameter) {
                areaScale = (diameter / kMinDiameter) * (diameter / kMinDiameter);
                diameter = kMinDiameter;
            }
            const float rx = float(diameter / 2.0);
            const float ry = std::max(0.5f, rx * rnd);
            const float aaw = 1.0f / std::max(0.5f, std::min(rx, ry)); // One pixel, normalised
            const float hard = float(std::clamp(preset.tip.hardness, 0.0, 1.0));
            const float ramp = std::max(aaw, 1.0f - hard);
            const float top = 1.0f + aaw * 0.5f;
            const float invRamp = 1.0f / ramp;
            const bool softEdge = (1.0f - hard) > aaw;
            const float limit = top * top;
            const float irx = 1.0f / rx, iry = 1.0f / ry;
            for (int y = 0; y < h; ++y) {
                const float dy = float(rect.top() + y) + 0.5f - cy;
                float *row = &mask[size_t(y) * w];
                for (int x = 0; x < w; ++x) {
                    const float dx = float(rect.left() + x) + 0.5f - cx;
                    const float u = (dx * ca - dy * sa) * irx;
                    const float v = (dx * sa + dy * ca) * iry;
                    const float r2 = u * u + v * v;
                    if (r2 >= limit)
                        continue;
                    if (!aa) {
                        // Hard binary mask; a soft tip is cut halfway down its falloff.
                        const float cut = hard + (1.0f - hard) * 0.5f;
                        row[x] = r2 <= cut * cut ? 1.0f : 0.0f;
                        continue;
                    }
                    const float r = std::sqrt(r2);
                    float t = std::clamp((top - r) * invRamp, 0.0f, 1.0f);
                    if (softEdge)
                        t = smooth(t);
                    row[x] = t;
                }
            }
            return true;
        }

        // Image tip: fit into size x size keeping the aspect, rotated and squashed.
        const int L = std::max(tip.width, tip.height);
        const double sizeEff = std::max(sizePx, 0.5);
        const double ratio = double(L) / sizeEff; // Image px per output px
        int level = 0;
        while (level + 1 < int(tip.levels.size()) && ratio / double(1 << (level + 1)) >= 1.0)
            ++level;
        const QImage &img = tip.levels[size_t(level)];
        // Levels are halved with floor division, so a level is not exactly
        // width / 2^level wide: map with the real size of the level or the tip
        // centre drifts for non-power-of-two images.
        const float toImgX = float(double(L) / sizeEff) * float(img.width()) / float(tip.width);
        const float toImgY = float(double(L) / sizeEff) * float(img.height()) / float(tip.height);
        const float hw = float(img.width()) * 0.5f;
        const float hh = float(img.height()) * 0.5f;
        const float halfW = float(tip.width) / float(L) * float(sizeEff) * 0.5f;
        const float halfH = float(tip.height) / float(L) * float(sizeEff) * 0.5f;
        for (int y = 0; y < h; ++y) {
            const float dy = float(rect.top() + y) + 0.5f - cy;
            float *row = &mask[size_t(y) * w];
            for (int x = 0; x < w; ++x) {
                const float dx = float(rect.left() + x) + 0.5f - cx;
                const float qx = dx * ca - dy * sa;
                const float qy = (dx * sa + dy * ca) / rnd;
                if (std::fabs(qx) > halfW + 1.0f || std::fabs(qy) > halfH + 1.0f)
                    continue;
                float v = TipImage::sample(img, qx * toImgX + hw, qy * toImgY + hh);
                if (!aa)
                    v = v >= 0.5f ? 1.0f : 0.0f;
                row[x] = v;
            }
        }
        return true;
    }

    // Multiplies the mask by the paper grain, in canvas space.
    void applyTexture(const QRect &rect, double strength)
    {
        const QImage &tex = preset.texture.image;
        const int tw = tex.width(), th = tex.height();
        const double scale = std::max(0.01, preset.texture.scale);
        const bool invert = preset.texture.invert;
        const float s = float(strength);
        // Absolute canvas pixel position, independent of canvas growth.
        const double offX = refOrigin.x() / canvas->scale;
        const double offY = refOrigin.y() / canvas->scale;
        const int w = rect.width(), h = rect.height();
        const bool unit = std::abs(scale - 1.0) < 1e-9;
        const long long ox = std::llround(offX), oy = std::llround(offY);
        const bool intOrigin = std::abs(offX - double(ox)) < 1e-6 && std::abs(offY - double(oy)) < 1e-6;
        for (int y = 0; y < h; ++y) {
            float *row = &mask[size_t(y) * w];
            for (int x = 0; x < w; ++x) {
                if (row[x] <= 0.0f)
                    continue;
                float t;
                if (unit && intOrigin) {
                    long long ix = (rect.left() + x + ox) % tw;
                    long long iy = (rect.top() + y + oy) % th;
                    if (ix < 0)
                        ix += tw;
                    if (iy < 0)
                        iy += th;
                    t = tex.constScanLine(int(iy))[ix] * (1.0f / 255.0f);
                } else {
                    const double fx = (rect.left() + x + 0.5 + offX) * scale - 0.5;
                    const double fy = (rect.top() + y + 0.5 + offY) * scale - 0.5;
                    const double x0 = std::floor(fx), y0 = std::floor(fy);
                    const float ax = float(fx - x0), ay = float(fy - y0);
                    auto at = [&](double gx, double gy) {
                        long long ix = (long long)gx % tw, iy = (long long)gy % th;
                        if (ix < 0)
                            ix += tw;
                        if (iy < 0)
                            iy += th;
                        return float(tex.constScanLine(int(iy))[ix]);
                    };
                    const float a = at(x0, y0) * (1 - ax) + at(x0 + 1, y0) * ax;
                    const float b = at(x0, y0 + 1) * (1 - ax) + at(x0 + 1, y0 + 1) * ax;
                    t = (a * (1 - ay) + b * ay) * (1.0f / 255.0f);
                }
                if (invert)
                    t = 1.0f - t;
                row[x] *= 1.0f + s * (t - 1.0f);
            }
        }
    }

    // ---- dab -------------------------------------------------------------

    QColor jitteredColor()
    {
        if (!jitter)
            return color;
        double h = color.hsvHueF(), s = color.hsvSaturationF(), v = color.valueF();
        if (h < 0)
            h = 0;
        h = fract(h + preset.hueJitter * (nextRandom() * 2 - 1));
        s = std::clamp(s + preset.saturationJitter * (nextRandom() * 2 - 1), 0.0, 1.0);
        v = std::clamp(v + preset.valueJitter * (nextRandom() * 2 - 1), 0.0, 1.0);
        QColor c = QColor::fromHsvF(float(h), float(s), float(v));
        c.setAlphaF(color.alphaF());
        return c;
    }

    // Returns the drawing-unit size of the dab for stepping; paints when `paint`.
    void dab(const BrushDab &d, const QPointF &pos, const QColor &dabColor)
    {
        const double sizeUnits = d.size * units;
        const double sizePx = sizeUnits / canvas->scale;
        if (sizePx < 0.05)
            return;
        double radius = sizePx * 0.5 * (imageTip ? 1.4143 : 1.0) + 1.5;
        radius = std::max(radius, 1.5);
        const QRectF area(pos - QPointF(radius, radius) * canvas->scale,
            QSizeF(radius * 2 * canvas->scale, radius * 2 * canvas->scale));
        canvas->ensureCovers(area); // May refuse: we clip to the real image below
        if (canvas->image.isNull())
            return;
        syncShift();
        const QPointF center = toRefPx(pos);
        QRect rect(int(std::floor(center.x() - radius)), int(std::floor(center.y() - radius)),
            int(std::ceil(radius * 2)) + 1, int(std::ceil(radius * 2)) + 1);
        rect = rect.intersected(canvasRectRef());
        if (rect.isEmpty())
            return;

        // With a selection clip only the pixels this dab changes are blended
        // back (earlier, already clipped pixels in the rect must not be again).
        QImage before;
        if (clip)
            before = canvas->image.copy(rect.translated(-shift));
        double areaScale = 1.0;
        buildMask(d, sizePx, center, rect, areaScale);
        if (d.textureStrength > 0 && !preset.texture.isNull())
            applyTexture(rect, d.textureStrength);

        bool painted = true;
        QColor paintColor = dabColor;
        if (preset.blend == BrushBlend::Normal && preset.mixing > 0.0)
            paintColor = mixedColor(rect, dabColor);

        switch (preset.blend) {
        case BrushBlend::Smudge:
            painted = doSmudge(d, rect, areaScale); // The first dab only picks up colour
            break;
        case BrushBlend::Blur:
            doBlur(d, rect, areaScale, sizePx);
            break;
        default:
            doCoverage(d, rect, areaScale, paintColor);
            break;
        }
        if (lockAlpha)
            restoreAlpha(canvas->image, rect.translated(-shift), lockRef, shift);
        if (clip)
            clipDab(rect.translated(-shift), before,
                preset.blend == BrushBlend::Smudge || preset.blend == BrushBlend::Blur);
        if (painted)
            changed |= refPxToLocal(rect);
    }

    // Blends the pixels of `r` (canvas px) back toward the stroke's start state.
    // `perDab`: smudge and blur change pixels relative to what is there, so
    // each dab is clipped against the pixels before that dab; blending back
    // to the stroke start every dab would decay earlier work by cov^N.
    void clipDab(const QRect &r, const QImage &beforeDab, bool perDab)
    {
        const QRect area = r.intersected(canvas->image.rect());
        for (int y = area.top(); y <= area.bottom(); ++y) {
            QRgb *row = reinterpret_cast<QRgb *>(canvas->image.scanLine(y));
            const int ry = y + shift.y();
            const QRgb *ref = (ry >= 0 && ry < lockRef.height())
                ? reinterpret_cast<const QRgb *>(lockRef.constScanLine(ry))
                : nullptr;
            for (int x = area.left(); x <= area.right(); ++x) {
                const int rx = x + shift.x();
                const QRgb prev = beforeDab.pixel(x - r.left(), y - r.top());
                const QRgb before = perDab ? prev
                    : ((ref && rx >= 0 && rx < lockRef.width()) ? ref[rx] : 0u);
                const QRgb cur = row[x];
                if (cur == before || cur == prev)
                    continue;
                const double cov = std::clamp(
                    clip(canvas->toLocal(QPointF(x + 0.5, y + 0.5))), 0.0, 1.0);
                if (cov >= 1.0)
                    continue;
                auto lerp = [cov](int a, int b) { return int(std::lround(a + (b - a) * cov)); };
                row[x] = qRgba(lerp(qRed(before), qRed(cur)), lerp(qGreen(before), qGreen(cur)),
                    lerp(qBlue(before), qBlue(cur)), lerp(qAlpha(before), qAlpha(cur)));
            }
        }
    }

    // Colour pickup like Clip Studio's colour mixing: the brush carries a
    // colour that drifts toward the paint under the tip (weighted by how much
    // paint is there), at the same rate as a smudge picks up. Transparent
    // canvas does not tint the brush.
    QColor mixedColor(const QRect &rect, const QColor &dabColor)
    {
        const int w = rect.width(), h = rect.height();
        double sr = 0, sg = 0, sb = 0, sa = 0, sw = 0;
        for (int y = 0; y < h; ++y) {
            const float *m = &mask[size_t(y) * w];
            const quint32 *px = canvasRow(rect.top() + y, rect.left());
            for (int x = 0; x < w; ++x) {
                if (m[x] <= 0.0f)
                    continue;
                const Rgbf p = unpack(px[x]);
                sr += p.r * m[x];
                sg += p.g * m[x];
                sb += p.b * m[x];
                sa += p.a * m[x];
                sw += m[x];
            }
        }
        const bool running = preset.inkMix == InkMixMode::Running;
        const bool smear = preset.inkMix == InkMixMode::Smear;
        const QColor base = color.toRgb();
        const QColor previous = carried;
        if (!running && !smear)
            carried = base;
        if (!carried.isValid())
            carried = base;
        if (sw > 0 && sa > 0) {
            const double cover = std::clamp(sa / (sw * 255.0), 0., 1.);
            const auto under = QColor::fromRgbF(std::clamp(sr / sa, 0., 1.),
                std::clamp(sg / sa, 0., 1.), std::clamp(sb / sa, 0., 1.));
            const double pick = running ? 0.05 + 0.25 * preset.mixing : preset.mixing;
            carried = paint::interpolate(carried, under, cover * pick, preset.perceptualMix);
        }
        // Smear deposits the colour loaded by the previous dab. Running
        // colour replenishes its reservoir, blend starts fresh at every dab.
        const auto loaded = smear && previous.isValid() ? previous : carried;
        const auto mixed = paint::interpolate(loaded, base, preset.paintAmount, preset.perceptualMix);
        if (running)
            carried = mixed;
        QColor c = QColor::fromRgb(std::clamp(mixed.red() + dabColor.red() - base.red(), 0, 255),
            std::clamp(mixed.green() + dabColor.green() - base.green(), 0, 255),
            std::clamp(mixed.blue() + dabColor.blue() - base.blue(), 0, 255));
        c.setAlphaF(dabColor.alphaF() * std::clamp(preset.paintDensity, 0., 1.));
        return c;
    }

    void doCoverage(const BrushDab &d, const QRect &rect, double areaScale, const QColor &dabColor)
    {
        if (!ensureRegion(rect))
            return;
        const float cap = float(d.opacity);
        const float flow = float(d.flow * areaScale);
        const int w = rect.width();
        const float ca = float(dabColor.alphaF());
        const float cr = float(dabColor.red()) * ca, cg = float(dabColor.green()) * ca,
                    cb = float(dabColor.blue()) * ca, cA = 255.0f * ca;
        const QRgb dabRgb = dabColor.rgb();
        const BrushBlend blend = preset.blend;
        for (int y = 0; y < rect.height(); ++y) {
            const int ry = rect.top() + y;
            const float *m = &mask[size_t(y) * w];
            const int ry0 = ry - region.top();
            float *covRow = &cov[size_t(ry0) * region.width()];
            const quint32 *origRow = reinterpret_cast<const quint32 *>(orig.constScanLine(ry0));
            quint32 *out = canvasRow(ry, rect.left());
            QRgb *rgbRow = jitter ? &strokeRgb[size_t(ry0) * region.width()] : nullptr;
            for (int x = 0; x < w; ++x) {
                const float a = m[x] * flow;
                if (a <= 0.0f)
                    continue;
                const int rx0 = rect.left() + x - region.left();
                float &c = covRow[rx0];
                if (c >= cap)
                    continue;
                const float oldC = c;
                c += (cap - c) * std::min(a, 1.0f);
                float fr = cr, fg = cg, fb = cb;
                if (jitter) {
                    QRgb &sr = rgbRow[rx0];
                    if (oldC <= 0.0f || sr == 0u) {
                        sr = dabRgb | 0xff000000u;
                    } else {
                        const float wgt = (c - oldC) / c;
                        const int r = int(qRed(sr) + (qRed(dabRgb) - qRed(sr)) * wgt + 0.5f);
                        const int g = int(qGreen(sr) + (qGreen(dabRgb) - qGreen(sr)) * wgt + 0.5f);
                        const int b = int(qBlue(sr) + (qBlue(dabRgb) - qBlue(sr)) * wgt + 0.5f);
                        sr = qRgb(r, g, b);
                    }
                    fr = float(qRed(sr)) * ca;
                    fg = float(qGreen(sr)) * ca;
                    fb = float(qBlue(sr)) * ca;
                }
                const quint32 o = origRow[rx0];
                const float oa = float(qAlpha(o)), orr = float(qRed(o)), og = float(qGreen(o)),
                            ob = float(qBlue(o));
                float nr, ng, nb, na;
                if (blend == BrushBlend::Erase) {
                    const float k = 1.0f - c;
                    nr = orr * k;
                    ng = og * k;
                    nb = ob * k;
                    na = oa * k;
                } else if (blend == BrushBlend::Behind) {
                    const float k = 1.0f - oa * (1.0f / 255.0f);
                    nr = orr + fr * c * k;
                    ng = og + fg * c * k;
                    nb = ob + fb * c * k;
                    na = oa + cA * c * k;
                } else {
                    const float k = 1.0f - c * ca;
                    nr = fr * c + orr * k;
                    ng = fg * c + og * k;
                    nb = fb * c + ob * k;
                    na = cA * c + oa * k;
                }
                const int iA = std::clamp(int(na + 0.5f), 0, 255);
                const int iR = std::clamp(int(nr + 0.5f), 0, iA);
                const int iG = std::clamp(int(ng + 0.5f), 0, iA);
                const int iB = std::clamp(int(nb + 0.5f), 0, iA);
                out[x] = (quint32(iA) << 24) | (quint32(iR) << 16) | (quint32(iG) << 8) | quint32(iB);
            }
        }
    }

    static inline Rgbf unpack(quint32 p)
    {
        return Rgbf { float(qRed(p)), float(qGreen(p)), float(qBlue(p)), float(qAlpha(p)) };
    }
    static inline quint32 pack(float r, float g, float b, float a)
    {
        const int iA = std::clamp(int(a + 0.5f), 0, 255);
        const int iR = std::clamp(int(r + 0.5f), 0, iA);
        const int iG = std::clamp(int(g + 0.5f), 0, iA);
        const int iB = std::clamp(int(b + 0.5f), 0, iA);
        return (quint32(iA) << 24) | (quint32(iR) << 16) | (quint32(iG) << 8) | quint32(iB);
    }

    bool doSmudge(const BrushDab &d, const QRect &rect, double areaScale)
    {
        const int w = rect.width(), h = rect.height();
        // Average colour under the tip (mask weighted).
        double sr = 0, sg = 0, sb = 0, sa = 0, sw = 0;
        for (int y = 0; y < h; ++y) {
            const float *m = &mask[size_t(y) * w];
            const quint32 *px = canvasRow(rect.top() + y, rect.left());
            for (int x = 0; x < w; ++x) {
                if (m[x] <= 0.0f)
                    continue;
                const Rgbf p = unpack(px[x]);
                sr += p.r * m[x];
                sg += p.g * m[x];
                sb += p.b * m[x];
                sa += p.a * m[x];
                sw += m[x];
            }
        }
        if (sw <= 0)
            return false;
        const Rgbf under { float(sr / sw), float(sg / sw), float(sb / sw), float(sa / sw) };
        if (!carryValid) {
            carry = under;
            carryValid = true;
            return false; // First dab only picks up
        }
        const float strength = float(std::clamp(d.flow * d.opacity * areaScale, 0.0, 1.0));
        for (int y = 0; y < h; ++y) {
            const float *m = &mask[size_t(y) * w];
            quint32 *px = canvasRow(rect.top() + y, rect.left());
            for (int x = 0; x < w; ++x) {
                const float k = m[x] * strength;
                if (k <= 0.0f)
                    continue;
                const Rgbf p = unpack(px[x]);
                px[x] = pack(p.r + (carry.r - p.r) * k, p.g + (carry.g - p.g) * k,
                    p.b + (carry.b - p.b) * k, p.a + (carry.a - p.a) * k);
            }
        }
        const float pick = float(std::clamp(0.05 + 0.25 * preset.mixing, 0.0, 1.0));
        carry.r += (under.r - carry.r) * pick;
        carry.g += (under.g - carry.g) * pick;
        carry.b += (under.b - carry.b) * pick;
        carry.a += (under.a - carry.a) * pick;
        return true;
    }

    void doBlur(const BrushDab &d, const QRect &rect, double areaScale, double sizePx)
    {
        const int radius = std::clamp(int(std::lround(std::max(1.0, sizePx * 0.08))), 1, 24);
        const QRect big = rect.adjusted(-radius, -radius, radius, radius).intersected(canvasRectRef());
        const int w = big.width(), h = big.height();
        const size_t cells = size_t(w) * size_t(h) * 4;
        blurSrc.resize(cells);
        blurTmp.resize(cells);
        blurOut.resize(cells);
        std::vector<float> &src = blurSrc, &tmp = blurTmp, &blurred = blurOut;
        for (int y = 0; y < h; ++y) {
            const quint32 *px = canvasRow(big.top() + y, big.left());
            for (int x = 0; x < w; ++x) {
                const Rgbf p = unpack(px[x]);
                float *o = &src[(size_t(y) * w + x) * 4];
                o[0] = p.r; o[1] = p.g; o[2] = p.b; o[3] = p.a;
            }
        }
        auto boxPass = [&](const std::vector<float> &in, std::vector<float> &out, bool horizontal) {
            const int n = horizontal ? w : h, lines = horizontal ? h : w;
            const size_t stride = horizontal ? 4 : size_t(w) * 4;
            const size_t lineStride = horizontal ? size_t(w) * 4 : 4;
            for (int l = 0; l < lines; ++l) {
                const float *i = &in[size_t(l) * lineStride];
                float *o = &out[size_t(l) * lineStride];
                float acc[4] = { 0, 0, 0, 0 };
                // Window [p - radius, p + radius], clamped at the edges.
                for (int k = -radius; k <= radius; ++k) {
                    const int idx = std::clamp(k, 0, n - 1);
                    for (int c = 0; c < 4; ++c)
                        acc[c] += i[size_t(idx) * stride + c];
                }
                const float inv = 1.0f / float(2 * radius + 1);
                for (int p = 0; p < n; ++p) {
                    for (int c = 0; c < 4; ++c)
                        o[size_t(p) * stride + c] = acc[c] * inv;
                    const int add = std::clamp(p + radius + 1, 0, n - 1);
                    const int sub = std::clamp(p - radius, 0, n - 1);
                    for (int c = 0; c < 4; ++c)
                        acc[c] += i[size_t(add) * stride + c] - i[size_t(sub) * stride + c];
                }
            }
        };
        boxPass(src, tmp, true);
        boxPass(tmp, blurred, false);
        boxPass(blurred, tmp, true);
        boxPass(tmp, blurred, false); // Two box passes each way ~ gaussian
        const float strength = float(std::clamp(d.flow * d.opacity * areaScale, 0.0, 1.0));
        const int mw = rect.width();
        for (int y = rect.top(); y <= rect.bottom(); ++y) {
            const float *m = &mask[size_t(y - rect.top()) * mw];
            quint32 *px = canvasRow(y, rect.left());
            for (int x = 0; x < mw; ++x) {
                const float k = std::min(1.0f, m[x] * strength);
                if (k <= 0.0f)
                    continue;
                const size_t i = (size_t(y - big.top()) * w + size_t(rect.left() + x - big.left())) * 4;
                const float *s = &src[i];
                const float *b = &blurred[i];
                px[x] = pack(s[0] + (b[0] - s[0]) * k, s[1] + (b[1] - s[1]) * k,
                    s[2] + (b[2] - s[2]) * k, s[3] + (b[3] - s[3]) * k);
            }
        }
    }

    // ---- path ------------------------------------------------------------

    static PenSample lerpSample(const PenSample &a, const PenSample &b, double f)
    {
        PenSample s;
        s.pos = a.pos + (b.pos - a.pos) * f;
        s.pressure = a.pressure + (b.pressure - a.pressure) * f;
        s.tiltX = a.tiltX + (b.tiltX - a.tiltX) * f;
        s.tiltY = a.tiltY + (b.tiltY - a.tiltY) * f;
        s.rotation = a.rotation + (b.rotation - a.rotation) * f;
        s.timeMs = a.timeMs + qint64(std::llround(double(b.timeMs - a.timeMs) * f));
        return s;
    }

    // Places a dab at the sample and sets the distance to the next one.
    void placeDab(const PenSample &s, const QPointF &dirUnit)
    {
        const PenState pen = penState(s);
        const BrushDab d = evaluateDab(preset, pen, s.pos, distance);
        QPointF pos = s.pos;
        if (preset.scatter > 0 && d.size > 0) {
            const double off = (nextRandom() * 2 - 1) * preset.scatter * d.size * units;
            if (dirUnit.isNull()) { // No direction yet: scatter both ways
                pos += QPointF(off, (nextRandom() * 2 - 1) * preset.scatter * d.size * units);
            } else {
                const QPointF perp(-dirUnit.y(), dirUnit.x());
                pos += perp * off;
            }
        }
        dab(d, pos, jitteredColor());
        const double sizeUnits = std::max(d.size * units, 0.0);
        spacing = std::max(sizeUnits * std::max(0.005, preset.spacing), 0.35 * canvas->scale);
        toNext = spacing;
    }
};

RasterBrushStroke::RasterBrushStroke(
    const BrushPreset &preset, const QColor &color, double unitsPerStagePixel)
    : d(std::make_unique<Impl>())
{
    d->preset = preset;
    d->color = color;
    d->units = std::max(1e-6, unitsPerStagePixel);
    d->jitter = preset.hueJitter > 0 || preset.saturationJitter > 0 || preset.valueJitter > 0;
    if (preset.tip.shape == BrushTip::Shape::Image)
        d->imageTip = d->tip.build(preset.tip.image);
    // Texture tile must be grayscale 8 for the sampler.
    if (!d->preset.texture.image.isNull()
        && d->preset.texture.image.format() != QImage::Format_Grayscale8)
        d->preset.texture.image = d->preset.texture.image.convertToFormat(QImage::Format_Grayscale8);
}

RasterBrushStroke::~RasterBrushStroke() = default;

void RasterBrushStroke::setRandomSeed(quint32 seed)
{
    d->random = seed ? seed : 1u;
}

void RasterBrushStroke::setLockAlpha(bool lock)
{
    d->lockAlpha = lock;
}

void RasterBrushStroke::setClip(std::function<double(const QPointF &)> coverage)
{
    d->clip = std::move(coverage);
}

namespace {
bool finitePos(const QPointF &p)
{
    return std::isfinite(p.x()) && std::isfinite(p.y()) && std::abs(p.x()) < 1e12
        && std::abs(p.y()) < 1e12;
}
} // namespace

void RasterBrushStroke::begin(BitmapCanvas &canvas, const PenSample &first)
{
    // A non-positive scale or a non-finite position would make the dab
    // stepping loop in add() run forever.
    if (!(canvas.scale > 0.0) || !std::isfinite(canvas.scale) || !finitePos(first.pos)) {
        d->active = false;
        return;
    }
    d->canvas = &canvas;
    d->lockRef = (d->lockAlpha || d->clip) ? canvas.image : QImage();
    d->active = true;
    d->last = first;
    d->distance = 0.0;
    d->speed = 0.0;
    d->dirValue = 0.0;
    d->region = QRect();
    d->cov.clear();
    d->strokeRgb.clear();
    d->orig = QImage();
    d->carryValid = false;
    d->carried = QColor();
    d->refOrigin = canvas.origin;
    d->shift = QPoint(0, 0);
    d->toNext = 0.0;
    d->spacing = 0.0;
    d->placeDab(first, QPointF());
}

void RasterBrushStroke::add(const PenSample &sample)
{
    if (!d->active || !finitePos(sample.pos))
        return;
    const QPointF delta = sample.pos - d->last.pos;
    const double length = std::hypot(delta.x(), delta.y());
    if (length <= 1e-9) {
        d->last = sample;
        return;
    }
    const QPointF dirUnit = delta / length;
    // Stroke direction counter-clockwise on screen (tips turn with it).
    d->dirValue = fract(std::atan2(-delta.y(), delta.x()) / (2.0 * kPi) + 1.0);
    const double dt = double(sample.timeMs - d->last.timeMs) / 1000.0;
    if (dt > 0) {
        const double inst = (length / d->units) / dt;
        d->speed += (inst - d->speed) * 0.35;
    }
    double s = 0.0;
    // A single segment cannot sensibly hold millions of dabs (a jump across
    // the canvas): skip the middle and paint only the last stretch.
    constexpr double kMaxDabsPerSegment = 20000.0;
    // Bound by the real dab spacing, not the (possibly tiny) remainder to the next dab.
    const double step = std::max(d->spacing, 1e-9);
    if (length / step > kMaxDabsPerSegment) {
        s = length - kMaxDabsPerSegment * step;
        d->distance += s / d->units;
        d->toNext = step;
    }
    while (d->toNext <= length - s) {
        s += d->toNext;
        d->distance += d->toNext / d->units;
        d->placeDab(Impl::lerpSample(d->last, sample, s / length), dirUnit);
    }
    d->toNext -= length - s;
    d->last = sample;
}

void RasterBrushStroke::end()
{
    d->active = false;
    d->cov.clear();
    d->cov.shrink_to_fit();
    d->strokeRgb.clear();
    d->strokeRgb.shrink_to_fit();
    d->orig = QImage();
    d->region = QRect();
    d->lockRef = QImage();
}

bool RasterBrushStroke::isActive() const
{
    return d->active;
}

QRectF RasterBrushStroke::takeChangedRect()
{
    const QRectF r = d->changed;
    d->changed = QRectF();
    return r;
}

} // namespace wp
