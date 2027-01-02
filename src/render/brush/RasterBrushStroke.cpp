// Raster brush engine. See RasterBrushStroke.h and docs/BRUSHES.md.
//
// Coordinates: the stroke works in "reference pixels": the pixel grid of the
// canvas as it was when the stroke began. BitmapCanvas::ensureCovers may
// grow the image and move its origin by whole pixels mid-stroke; the shift
// between the reference grid and the current image is recomputed per dab, so
// the coverage buffer and the saved original pixels stay valid.
//
// Normal/Behind/Erase: blocks of 64 x 64 pixels, made where the stroke goes,
// hold the stroke's coverage (0..1, float) and the pixels as they were before
// the stroke. Each dab raises the coverage towards the dab's opacity ceiling and the
// affected canvas pixels are recomposed from `orig` (exactly, however many
// dabs overlap). Smudge and Blur work on the canvas pixels directly.

#include "render/brush/RasterBrushStroke.h"

#include "render/AlphaLock.h"
#include "render/PaintMath.h"

#include <widerpro_rs.h>

#include <QCache>
#include <QColor>
#include <QImage>
#include <QLineF>
#include <QMutex>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <new>
#include <unordered_map>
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

};

// Tip pictures made ready for stamping, kept between strokes: halving large
// ones anew at every stroke would delay the first stamp. The memory they may
// take is limited; the least recently used go first.
std::shared_ptr<const TipImage> readyTip(const QImage &image)
{
    constexpr int kMostKiB = 64 * 1024;
    static QMutex mutex;
    static QCache<qint64, std::shared_ptr<const TipImage>> ready(kMostKiB);
    const qint64 key = image.cacheKey();
    {
        const QMutexLocker lock(&mutex);
        if (const auto *found = ready.object(key))
            return *found;
    }
    auto tip = std::make_shared<TipImage>();
    if (!tip->build(image))
        return nullptr;
    qsizetype bytes = 0;
    for (const QImage &level : tip->levels)
        bytes += level.sizeInBytes();
    const QMutexLocker lock(&mutex);
    ready.insert(key, new std::shared_ptr<const TipImage>(tip), int(bytes / 1024) + 1);
    return tip;
}

// Coverage and original pixels of one block of the stroke.
constexpr int kTile = 64;
struct Tile {
    float cov[kTile * kTile];
    quint32 orig[kTile * kTile];
    std::unique_ptr<quint32[]> rgb; // Only with colour variation
};

// How the grain answers for each of its 256 greys, after contrast and inversion.
std::array<float, 256> grainTable(const BrushTexture &texture)
{
    std::array<float, 256> table {};
    const double c = std::clamp(texture.contrast, -1.0, 1.0);
    const double gain = c >= 0 ? 1.0 / std::max(0.02, 1.0 - c) : 1.0 + c;
    for (int i = 0; i < 256; ++i) {
        float t = i * (1.0f / 255.0f);
        if (c != 0)
            t = float(std::clamp((t - 0.5) * gain + 0.5, 0.0, 1.0));
        table[size_t(i)] = texture.invert ? 1.0f - t : t;
    }
    return table;
}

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

    // Per-stroke buffers (reference px), in blocks made where the stroke goes.
    std::unordered_map<quint64, std::unique_ptr<Tile>> tiles;
    size_t tileCount = 0;
    bool jitter = false; // Stamps differ in colour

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

    std::vector<std::shared_ptr<const TipImage>> tips;
    bool imageTip = false;
    std::vector<float> mask; // Scratch
    std::array<float, 256> grain {};
    std::vector<float> greys; // One row of the grain under a stamp
    QPointF stampCentre; // Of the stamp being painted, reference px
    int stamps = 0; // So far, for shapes taken in order
    int tipIndex = 0;
    bool flipX = false, flipY = false;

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
    // The picture's own bytes, detached once per stamp in syncShift's wake.
    uchar *bits = nullptr;
    qsizetype stride = 0;
    quint32 *canvasRow(int refY, int refX)
    {
        return reinterpret_cast<quint32 *>(bits + qsizetype(refY - shift.y()) * stride)
            + (refX - shift.x());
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

    // ---- stroke buffers --------------------------------------------------

    // The block at (bx, by), filled with the canvas as it is: nothing in it has
    // been painted yet. Null when memory has run out.
    Tile *tile(int bx, int by)
    {
        const quint64 key = (quint64(quint32(bx)) << 32) | quint32(by);
        auto &slot = tiles[key];
        if (slot)
            return slot.get();
        constexpr size_t kMaxTiles = (qint64(64) * 1024 * 1024) / (kTile * kTile); // As BitmapCanvas
        if (tileCount >= kMaxTiles)
            return nullptr;
        slot.reset(new (std::nothrow) Tile);
        if (!slot)
            return nullptr;
        if (jitter) {
            slot->rgb.reset(new (std::nothrow) quint32[kTile * kTile]());
            if (!slot->rgb) {
                slot.reset();
                return nullptr;
            }
        }
        ++tileCount;
        std::memset(slot->cov, 0, sizeof(slot->cov));
        std::memset(slot->orig, 0, sizeof(slot->orig));
        const QRect block(bx * kTile, by * kTile, kTile, kTile);
        const QRect from = block.intersected(canvasRectRef());
        for (int y = from.top(); y <= from.bottom(); ++y)
            std::memcpy(&slot->orig[(y - block.top()) * kTile + (from.left() - block.left())],
                canvasRow(y, from.left()), size_t(from.width()) * 4);
        return slot.get();
    }

    static int blockOf(int v) { return v >= 0 ? v / kTile : -((-v + kTile - 1) / kTile); }

    // ---- masks -----------------------------------------------------------

    // Writes the dab's mask (0..1) for `rect` (reference px) into `mask`.
    // Returns false when the dab covers nothing.
    bool buildMask(const BrushDab &d, double sizePx, const QPointF &center, const QRect &rect,
        double &areaScale)
    {
        const int w = rect.width(), h = rect.height();
        mask.resize(size_t(w) * size_t(h)); // Every value is written below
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
            WpRound stamp;
            stamp.left = rect.left();
            stamp.top = rect.top();
            stamp.cx = cx;
            stamp.cy = cy;
            stamp.cos = ca;
            stamp.sin = sa;
            stamp.inv_rx = 1.0f / rx;
            stamp.inv_ry = 1.0f / ry;
            stamp.top_r = 1.0f + aaw * 0.5f;
            stamp.inv_ramp = 1.0f / ramp;
            stamp.hardness = hard;
            stamp.soft_edge = (1.0f - hard) > aaw;
            stamp.antialias = aa;
            wp_brush_round_mask(mask.data(), w, h, &stamp);
            return true;
        }

        // Image tip: fit into size x size keeping the aspect, rotated and squashed.
        const TipImage &tip = *tips[size_t(tipIndex) % tips.size()];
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
        WpTip stamp;
        stamp.left = rect.left();
        stamp.top = rect.top();
        stamp.cx = cx;
        stamp.cy = cy;
        stamp.cos = ca;
        stamp.sin = sa;
        stamp.roundness = rnd;
        stamp.half_w = float(tip.width) / float(L) * float(sizeEff) * 0.5f;
        stamp.half_h = float(tip.height) / float(L) * float(sizeEff) * 0.5f;
        stamp.to_x = float(double(L) / sizeEff) * float(img.width()) / float(tip.width);
        stamp.to_y = float(double(L) / sizeEff) * float(img.height()) / float(tip.height);
        stamp.antialias = aa;
        stamp.flip_x = flipX;
        stamp.flip_y = flipY;
        wp_brush_tip_mask(mask.data(), w, h, &stamp, img.constBits(), img.width(), img.height(),
            int(img.bytesPerLine()));
        return true;
    }

    // Multiplies the mask by the paper grain, in canvas space (or, for a grain
    // that moves with the stroke, from the middle of the stamp).
    void applyTexture(const QRect &rect, double strength)
    {
        const QImage &tex = preset.texture.image;
        const int tw = tex.width(), th = tex.height();
        const double scale = std::max(0.01, preset.texture.scale);
        const float s = float(strength);
        const BrushTexture::Mode mode = preset.texture.mode;
        // Absolute canvas pixel position, independent of canvas growth.
        double offX = refOrigin.x() / canvas->scale;
        double offY = refOrigin.y() / canvas->scale;
        if (preset.texture.moving) {
            offX = -stampCentre.x();
            offY = -stampCentre.y();
        }
        const int w = rect.width(), h = rect.height();
        const bool unit = std::abs(scale - 1.0) < 1e-9;
        const long long ox = std::llround(offX), oy = std::llround(offY);
        const bool intOrigin = std::abs(offX - double(ox)) < 1e-6 && std::abs(offY - double(oy)) < 1e-6;
        const int how = int(mode);
        greys.resize(size_t(w));
        if (unit && intOrigin) {
            // One grain pixel for one canvas pixel: the tile row by row.
            int first = int((rect.left() + ox) % tw);
            if (first < 0)
                first += tw;
            for (int y = 0; y < h; ++y) {
                long long iy = (rect.top() + y + oy) % th;
                if (iy < 0)
                    iy += th;
                const uchar *line = tex.constScanLine(int(iy));
                for (int x = 0, ix = first; x < w; ++x) {
                    greys[size_t(x)] = grain[line[ix]];
                    if (++ix == tw)
                        ix = 0;
                }
                wp_brush_grain(&mask[size_t(y) * w], greys.data(), w, s, how);
            }
            return;
        }
        for (int y = 0; y < h; ++y) {
            float *row = &mask[size_t(y) * w];
            const double fy = (rect.top() + y + 0.5 + offY) * scale - 0.5;
            const double y0 = std::floor(fy);
            const float ay = float(fy - y0);
            long long iy0 = (long long)y0 % th;
            if (iy0 < 0)
                iy0 += th;
            const uchar *line0 = tex.constScanLine(int(iy0));
            const uchar *line1 = tex.constScanLine(int((iy0 + 1) % th));
            for (int x = 0; x < w; ++x) {
                greys[size_t(x)] = 1.0f;
                if (row[x] <= 0.0f)
                    continue;
                const double fx = (rect.left() + x + 0.5 + offX) * scale - 0.5;
                const double x0 = std::floor(fx);
                const float ax = float(fx - x0);
                long long ix0 = (long long)x0 % tw;
                if (ix0 < 0)
                    ix0 += tw;
                const long long ix1 = ix0 + 1 == tw ? 0 : ix0 + 1;
                const float a = float(line0[ix0]) * (1 - ax) + float(line0[ix1]) * ax;
                const float b = float(line1[ix0]) * (1 - ax) + float(line1[ix1]) * ax;
                float t = (a * (1 - ay) + b * ay) * (1.0f / 255.0f);
                if (preset.texture.contrast != 0)
                    t = grain[size_t(std::clamp(t * 255.0f + 0.5f, 0.0f, 255.0f))];
                else if (preset.texture.invert)
                    t = 1.0f - t;
                greys[size_t(x)] = t;
            }
            wp_brush_grain(row, greys.data(), w, s, how);
        }
    }

    // ---- dab -------------------------------------------------------------

    // The colour of one stamp. `pressure` and friends scale the second colour.
    QColor jitteredColor(const PenState &pen)
    {
        if (!jitter)
            return color;
        QColor base = color;
        if (preset.secondMix > 0 || preset.secondJitter > 0) {
            double mix = preset.secondMix * preset.secondDynamic.factor(pen);
            if (preset.secondJitter > 0)
                mix += preset.secondJitter * nextRandom();
            const float k = float(std::clamp(mix, 0.0, 1.0));
            const QColor other = QColor::fromRgb(preset.secondColor);
            base = QColor::fromRgbF(color.redF() + (other.redF() - color.redF()) * k,
                color.greenF() + (other.greenF() - color.greenF()) * k,
                color.blueF() + (other.blueF() - color.blueF()) * k, color.alphaF());
        }
        if (preset.hueJitter <= 0 && preset.saturationJitter <= 0 && preset.valueJitter <= 0)
            return base;
        double h = base.hsvHueF(), s = base.hsvSaturationF(), v = base.valueF();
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
        bits = canvas->image.bits(); // Detaches now, if it still has to
        stride = canvas->image.bytesPerLine();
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
        stampCentre = center;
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
        double sums[5] = {};
        for (int y = 0; y < h; ++y)
            wp_brush_colour_sums(&mask[size_t(y) * w], canvasRow(rect.top() + y, rect.left()), w, sums);
        const double sr = sums[0], sg = sums[1], sb = sums[2], sa = sums[3], sw = sums[4];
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
        WpInk ink;
        const float ca = float(dabColor.alphaF());
        ink.r = float(dabColor.red()) * ca;
        ink.g = float(dabColor.green()) * ca;
        ink.b = float(dabColor.blue()) * ca;
        ink.a = 255.0f * ca;
        ink.alpha = ca;
        double cap = d.opacity;
        double flow = d.flow;
        if (preset.build == BrushPreset::Build::StrongGlaze) {
            flow = 1.0 - (1.0 - flow) * (1.0 - flow) * (1.0 - flow);
        } else if (preset.build == BrushPreset::Build::BuildUp) {
            cap = 1.0;
            flow *= d.opacity;
        }
        ink.cap = float(cap);
        ink.flow = float(flow * areaScale);
        ink.mode = preset.blend == BrushBlend::Erase ? 2 : preset.blend == BrushBlend::Behind ? 1 : 0;
        ink.rgb = dabColor.rgb() | 0xff000000u;
        const int w = rect.width();
        for (int by = blockOf(rect.top()); by <= blockOf(rect.bottom()); ++by) {
            for (int bx = blockOf(rect.left()); bx <= blockOf(rect.right()); ++bx) {
                const QRect part = rect.intersected(QRect(bx * kTile, by * kTile, kTile, kTile));
                if (part.isEmpty())
                    continue;
                // Blocks the stamp does not reach (the corners of a round one) are not made.
                bool reached = false;
                for (int y = part.top(); y <= part.bottom() && !reached; ++y) {
                    const float *m = &mask[size_t(y - rect.top()) * w + (part.left() - rect.left())];
                    for (int x = 0; x < part.width(); ++x)
                        reached = reached || m[x] > 0.0f;
                }
                if (!reached)
                    continue;
                Tile *t = tile(bx, by);
                if (!t)
                    continue; // Out of memory: the stamp is left out
                for (int y = part.top(); y <= part.bottom(); ++y) {
                    const int at = (y - by * kTile) * kTile + (part.left() - bx * kTile);
                    wp_brush_compose(canvasRow(y, part.left()),
                        &mask[size_t(y - rect.top()) * w + (part.left() - rect.left())], t->cov + at,
                        t->orig + at, t->rgb ? t->rgb.get() + at : nullptr, part.width(), &ink);
                }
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

    // ---- ribbon ----------------------------------------------------------

    // A place on the line of a ribbon: reference pixels, half width, how far
    // along the picture (in whole pictures) and the ink there.
    struct Knot {
        QPointF at;
        double half = 0;
        double u = 0;
        double opacity = 1, flow = 1;
    };
    std::vector<Knot> knots; // The last three; a piece is painted once its end is known
    double knotStep = 2; // Drawing units

    bool isRibbon() const { return preset.tip.ribbon && imageTip && usesCoverage(); }

    void addKnot(const PenSample &s)
    {
        const PenState pen = penState(s);
        const BrushDab d = evaluateDab(preset, pen, s.pos, distance);
        const double sizePx = std::max(0.5, d.size * units / canvas->scale);
        syncShift();
        Knot k;
        k.at = toRefPx(s.pos);
        k.half = sizePx / 2;
        k.opacity = d.opacity;
        k.flow = d.flow;
        if (!knots.empty()) {
            const Knot &b = knots.back();
            const TipImage &tip = *tips.front();
            const double period = (k.half + b.half) * double(tip.width) / double(tip.height);
            k.u = b.u + std::hypot(k.at.x() - b.at.x(), k.at.y() - b.at.y()) / std::max(0.5, period);
        }
        knots.push_back(k);
        knotStep = std::max(1.5, sizePx * 0.15) * canvas->scale;
        if (knots.size() >= 3) {
            paintPiece(knots.size() >= 4 ? &knots[knots.size() - 4] : nullptr, knots[knots.size() - 3],
                knots[knots.size() - 2], &knots.back());
            if (knots.size() > 3)
                knots.erase(knots.begin());
        }
    }

    // The way across the line at `at`, long enough that neighbouring pieces meet.
    static QPointF across(const Knot *before, const Knot &at, const Knot *after)
    {
        const auto normal = [](const QPointF &a, const QPointF &b) {
            const QPointF d = b - a;
            const double length = std::hypot(d.x(), d.y());
            return length > 1e-9 ? QPointF(d.y() / length, -d.x() / length) : QPointF();
        };
        const QPointF in = before ? normal(before->at, at.at) : QPointF();
        const QPointF out = after ? normal(at.at, after->at) : QPointF();
        if (in.isNull())
            return out;
        if (out.isNull())
            return in;
        QPointF sum = in + out;
        const double length = std::hypot(sum.x(), sum.y());
        if (length < 1e-6)
            return out; // Straight back
        sum /= length;
        return sum / std::max(0.6, QPointF::dotProduct(sum, out));
    }

    void paintPiece(const Knot *before, const Knot &a, const Knot &b, const Knot *after)
    {
        const QPointF na = across(before, a, &b) * a.half;
        const QPointF nb = across(&a, b, after) * b.half;
        const QPointF quad[4] = { a.at + na, b.at + nb, b.at - nb, a.at - na };
        double left = quad[0].x(), right = left, top = quad[0].y(), bottom = top;
        for (const QPointF &q : quad) {
            left = std::min(left, q.x());
            right = std::max(right, q.x());
            top = std::min(top, q.y());
            bottom = std::max(bottom, q.y());
        }
        const QRectF area(QPointF(left - 1, top - 1), QPointF(right + 1, bottom + 1));
        canvas->ensureCovers(QRectF(refOrigin + area.topLeft() * canvas->scale,
            area.size() * canvas->scale));
        if (canvas->image.isNull())
            return;
        bits = canvas->image.bits();
        stride = canvas->image.bytesPerLine();
        syncShift();
        const QRect rect = area.toAlignedRect().intersected(canvasRectRef());
        if (rect.isEmpty())
            return;

        const TipImage &tip = *tips.front();
        int level = 0;
        while (level + 1 < int(tip.levels.size())
            && double(tip.height) / double(2 << level) >= a.half + b.half)
            ++level;
        const QImage &img = tip.levels[size_t(level)];
        const int iw = img.width(), ih = img.height();

        mask.assign(size_t(rect.width()) * size_t(rect.height()), 0.0f);
        // One half of the piece: a triangle with its place in the picture at
        // each corner.
        const auto triangle = [&](QPointF p0, QPointF uv0, QPointF p1, QPointF uv1, QPointF p2,
                                  QPointF uv2) {
            const double area2 = (p1.x() - p0.x()) * (p2.y() - p0.y())
                - (p2.x() - p0.x()) * (p1.y() - p0.y());
            if (std::abs(area2) < 1e-9)
                return;
            for (int y = rect.top(); y <= rect.bottom(); ++y) {
                float *row = &mask[size_t(y - rect.top()) * rect.width()];
                const double py = y + 0.5;
                for (int x = rect.left(); x <= rect.right(); ++x) {
                    const double px = x + 0.5;
                    const double w1 = ((px - p0.x()) * (p2.y() - p0.y())
                                          - (p2.x() - p0.x()) * (py - p0.y()))
                        / area2;
                    const double w2 = ((p1.x() - p0.x()) * (py - p0.y())
                                          - (px - p0.x()) * (p1.y() - p0.y()))
                        / area2;
                    const double w0 = 1 - w1 - w2;
                    if (w0 < -1e-9 || w1 < -1e-9 || w2 < -1e-9)
                        continue;
                    const double u = w0 * uv0.x() + w1 * uv1.x() + w2 * uv2.x();
                    const double v = w0 * uv0.y() + w1 * uv1.y() + w2 * uv2.y();
                    // Between the four nearest pixels; the picture repeats along
                    // the line and ends at its sides.
                    const double fx = fract(u) * iw - 0.5;
                    const double fy = std::clamp(v * ih - 0.5, 0.0, double(ih - 1));
                    const int x0 = int(std::floor(fx));
                    const int y0 = int(fy);
                    const double ax = fx - x0, ay = fy - y0;
                    const uchar *l0 = img.constScanLine(y0);
                    const uchar *l1 = img.constScanLine(std::min(ih - 1, y0 + 1));
                    const int xa = (x0 + iw) % iw, xb = (x0 + 1) % iw;
                    const double value = (l0[xa] * (1 - ax) + l0[xb] * ax) * (1 - ay)
                        + (l1[xa] * (1 - ax) + l1[xb] * ax) * ay;
                    row[x - rect.left()] = float(value / 255.0);
                }
            }
        };
        triangle(quad[0], { a.u, 0 }, quad[1], { b.u, 0 }, quad[2], { b.u, 1 });
        triangle(quad[0], { a.u, 0 }, quad[2], { b.u, 1 }, quad[3], { a.u, 1 });

        BrushDab d;
        d.opacity = (a.opacity + b.opacity) / 2;
        d.flow = (a.flow + b.flow) / 2;
        if (preset.texture.strength > 0 && !preset.texture.isNull()) {
            stampCentre = a.at;
            applyTexture(rect, preset.texture.strength);
        }
        std::unique_ptr<QImage> keep;
        if (clip)
            keep = std::make_unique<QImage>(canvas->image.copy(rect.translated(-shift)));
        doCoverage(d, rect, 1.0, color);
        if (lockAlpha)
            restoreAlpha(canvas->image, rect.translated(-shift), lockRef, shift);
        if (keep)
            clipDab(rect.translated(-shift), *keep, false);
        changed |= refPxToLocal(rect);
    }

    // The pieces still waiting for what comes after them.
    void endRibbon()
    {
        if (knots.size() >= 2)
            paintPiece(knots.size() >= 3 ? &knots[knots.size() - 3] : nullptr,
                knots[knots.size() - 2], knots.back(), nullptr);
        knots.clear();
    }

    // ---- wet edge --------------------------------------------------------

    // Darkens the rim of what this stroke painted: where its coverage is well
    // above the average round about.
    void wetEdge()
    {
        if (preset.wetEdge <= 0 || tiles.empty() || !canvas || canvas->image.isNull()
            || (preset.blend != BrushBlend::Normal && preset.blend != BrushBlend::Behind))
            return;
        const int r = std::clamp(
            int(std::lround(preset.wetEdgeWidth * units / canvas->scale / 2)), 1, 48);
        const int side = kTile + 2 * r;
        bits = canvas->image.bits();
        stride = canvas->image.bytesPerLine();
        syncShift();
        std::vector<float> cov(size_t(side) * side), along(size_t(side) * kTile);
        // As strong for a faint brush as for a full one.
        const float gain = 2.2f / float(std::clamp(preset.opacity, 0.05, 1.0));
        for (const auto &[key, t] : tiles) {
            if (!t)
                continue;
            const int bx = int(quint32(key >> 32)), by = int(quint32(key));
            // Coverage of this block and a margin of the blocks around it.
            std::fill(cov.begin(), cov.end(), 0.0f);
            for (int oy = blockOf(-r); oy <= blockOf(kTile - 1 + r); ++oy) {
                for (int ox = blockOf(-r); ox <= blockOf(kTile - 1 + r); ++ox) {
                    const auto other = tiles.find(
                        (quint64(quint32(bx + ox)) << 32) | quint32(by + oy));
                    if (other == tiles.end() || !other->second)
                        continue;
                    const QRect part = QRect(ox * kTile, oy * kTile, kTile, kTile)
                                           .intersected(QRect(-r, -r, side, side));
                    for (int y = part.top(); y <= part.bottom(); ++y)
                        std::memcpy(&cov[size_t(y + r) * side + size_t(part.left() + r)],
                            &other->second->cov[(y - oy * kTile) * kTile + (part.left() - ox * kTile)],
                            size_t(part.width()) * sizeof(float));
                }
            }
            // The mean over a square, along and then down, each by a running sum.
            const float share = 1.0f / float(2 * r + 1);
            for (int y = 0; y < side; ++y) {
                const float *in = &cov[size_t(y) * side];
                float sum = 0;
                for (int x = 0; x < 2 * r + 1; ++x)
                    sum += in[x];
                for (int x = 0; x < kTile; ++x) {
                    along[size_t(y) * kTile + x] = sum * share;
                    if (x + 2 * r + 1 < side)
                        sum += in[x + 2 * r + 1] - in[x];
                }
            }
            const QRect block(bx * kTile, by * kTile, kTile, kTile);
            const QRect part = block.intersected(canvasRectRef());
            if (part.isEmpty())
                continue;
            for (int x = part.left(); x <= part.right(); ++x) {
                const int tx = x - block.left();
                float sum = 0;
                for (int y = 0; y < 2 * r + 1; ++y)
                    sum += along[size_t(y) * kTile + tx];
                for (int ty = 0; ty < kTile; ++ty) {
                    const float mean = sum * share;
                    if (ty + 2 * r + 1 < side)
                        sum += along[size_t(ty + 2 * r + 1) * kTile + tx]
                            - along[size_t(ty) * kTile + tx];
                    const int y = block.top() + ty;
                    if (y < part.top() || y > part.bottom())
                        continue;
                    const float c = cov[size_t(ty + r) * side + size_t(tx + r)];
                    if (c <= 0)
                        continue;
                    float k = float(preset.wetEdge) * std::clamp((c - mean) * gain, 0.0f, 1.0f);
                    if (clip)
                        k *= float(std::clamp(clip(canvas->toLocal(QPointF(x - shift.x() + 0.5,
                                                  y - shift.y() + 0.5))),
                            0.0, 1.0));
                    if (k <= 0.004f)
                        continue;
                    quint32 *px = canvasRow(y, x);
                    const Rgbf p = unpack(*px);
                    if (p.a <= 0)
                        continue;
                    // More pigment: denser, and darker.
                    const float a = lockAlpha ? p.a : std::min(255.0f, p.a + (255.0f - p.a) * k * 0.7f);
                    const float dark = (a / p.a) * (1.0f - 0.45f * k);
                    *px = pack(p.r * dark, p.g * dark, p.b * dark, a);
                }
            }
            changed |= refPxToLocal(part);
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

    // Which shape and which way round the next stamp is.
    void chooseTip(const PenState &pen)
    {
        flipX = flipY = false;
        if (!imageTip)
            return;
        const int n = int(tips.size());
        if (n > 1) {
            switch (preset.tip.pick) {
            case BrushTip::Pick::Random:
                tipIndex = std::min(n - 1, int(nextRandom() * n));
                break;
            case BrushTip::Pick::InOrder:
                tipIndex = stamps % n;
                break;
            case BrushTip::Pick::Pressure:
                tipIndex = std::clamp(int(pen.pressure * n), 0, n - 1);
                break;
            }
        }
        if (preset.tip.flipXByChance)
            flipX = nextRandom() < 0.5;
        if (preset.tip.flipYByChance)
            flipY = nextRandom() < 0.5;
    }

    // Places the stamps of one step at the sample and sets the distance to the
    // next one.
    void placeDab(const PenSample &s, const QPointF &dirUnit)
    {
        if (isRibbon()) {
            addKnot(s);
            spacing = toNext = std::max(knotStep, 0.35 * canvas->scale);
            return;
        }
        PenState pen = penState(s);
        const BrushDab step = evaluateDab(preset, pen, s.pos, distance);
        int n = std::clamp(preset.count, 1, 16);
        if (n > 1) {
            double wanted = n * preset.countDynamic.factor(pen);
            if (preset.countJitter > 0)
                wanted *= 1.0 - preset.countJitter * nextRandom();
            n = std::clamp(int(std::lround(wanted)), 1, 16);
        }
        const double scatter = preset.scatter * preset.scatterDynamic.factor(pen);
        const double stepSize = step.size;
        for (int i = 0; i < n; ++i) {
            BrushDab d = step;
            if (i > 0) { // Every further stamp has its own chance
                pen.random = nextRandom();
                d = evaluateDab(preset, pen, s.pos, distance);
            }
            QPointF pos = s.pos;
            if (scatter > 0 && d.size > 0) {
                const double reach = scatter * d.size * units;
                const double off = (nextRandom() * 2 - 1) * reach;
                if (dirUnit.isNull()) { // No direction yet: scatter both ways
                    pos += QPointF(off, (nextRandom() * 2 - 1) * reach);
                } else {
                    const QPointF perp(-dirUnit.y(), dirUnit.x());
                    pos += perp * off;
                    if (preset.scatterAlong)
                        pos += dirUnit * ((nextRandom() * 2 - 1) * reach);
                }
            }
            if (preset.sizeJitter > 0)
                d.size *= 1.0 - preset.sizeJitter * nextRandom();
            if (preset.opacityJitter > 0)
                d.opacity *= 1.0 - preset.opacityJitter * nextRandom();
            chooseTip(pen);
            dab(d, pos, jitteredColor(pen));
            ++stamps;
        }
        const double sizeUnits = std::max(stepSize * units, 0.0);
        const double apart = preset.spacing * preset.spacingDynamic.factor(pen);
        spacing = std::max(sizeUnits * std::max(0.005, apart), 0.35 * canvas->scale);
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
    d->jitter = preset.variesColour();
    if (preset.tip.shape == BrushTip::Shape::Image) {
        auto add = [this](const QImage &image) {
            if (int(d->tips.size()) >= BrushTip::kMaxImages)
                return;
            if (auto tip = readyTip(image))
                d->tips.push_back(std::move(tip));
        };
        add(preset.tip.image);
        for (const QImage &image : preset.tip.moreImages)
            add(image);
        d->imageTip = !d->tips.empty();
    }
    d->grain = grainTable(preset.texture);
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
    d->tiles.clear();
    d->tileCount = 0;
    d->stamps = 0;
    d->tipIndex = 0;
    d->carryValid = false;
    d->carried = QColor();
    d->refOrigin = canvas.origin;
    d->shift = QPoint(0, 0);
    d->toNext = 0.0;
    d->spacing = 0.0;
    d->knots.clear();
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
    if (d->active) {
        if (d->isRibbon()) {
            // The line ends where the pen ended.
            if (!d->knots.empty()
                && QLineF(d->knots.back().at, d->toRefPx(d->last.pos)).length() > 0.5)
                d->addKnot(d->last);
            d->endRibbon();
        }
        d->wetEdge();
    }
    d->active = false;
    d->tiles.clear();
    d->tileCount = 0;
    d->mask = {};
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
