#include "render/LayerBlend.h"

#include "render/fx/FxUtil.h"

#include <algorithm>
#include <array>
#include <type_traits>

namespace wp {
namespace {

    using RGB = std::array<double, 3>;

    double unit(double x)
    {
        return std::clamp(x, 0.0, 1.0);
    }

    double luminance(const RGB &c)
    {
        return .30 * c[0] + .59 * c[1] + .11 * c[2];
    }

    double saturation(const RGB &c)
    {
        const auto [lo, hi] = std::minmax_element(c.begin(), c.end());
        return *hi - *lo;
    }

    // PDF/W3C non-separable modes. Scale around the requested luminance to
    // stay in gamut without shifting hue (independent channel clipping would).
    RGB setLum(RGB c, double lum)
    {
        const double shift = lum - luminance(c);
        for (double &v : c)
            v += shift;
        const double low = std::min({ c[0], c[1], c[2] });
        const double high = std::max({ c[0], c[1], c[2] });
        if (low < 0 || high > 1) {
            const double scale = low < 0 ? lum / (lum - low) : (1 - lum) / (high - lum);
            for (double &v : c)
                v = lum + (v - lum) * scale;
        }
        return c;
    }

    RGB setSat(RGB c, double sat)
    {
        const double minValue = std::min({ c[0], c[1], c[2] });
        const double span = saturation(c);
        for (double &v : c)
            v = span > 0 ? (v - minValue) * sat / span : 0;
        return c;
    }

    double dodge(double b, double s)
    {
        return b <= 0 ? 0 : s >= 1 ? 1 : unit(b / (1 - s));
    }

    double vivid(double b, double s)
    {
        return s < .5 ? 1 - dodge(1 - b, 1 - 2 * s) : dodge(b, 2 * s - 1);
    }

    double channel(BlendMode mode, double b, double s, double coverage)
    {
        switch (mode) {
        case BlendMode::LinearBurn:
            return unit(b + s - 1);
        case BlendMode::Subtract:
            return unit(b - s);
        case BlendMode::Divide:
            return s == 0 ? 1 : unit(b / s);
        // Glow modes attenuate the light before clipping. Return the equivalent
        // source colour for the source-over operation, which applies coverage.
        case BlendMode::GlowDodge:
            return b + (dodge(b, coverage * s) - b) / coverage;
        case BlendMode::AddGlow:
            return b + s;
        case BlendMode::VividLight:
            return vivid(b, s);
        case BlendMode::LinearLight:
            return unit(b + 2 * s - 1);
        case BlendMode::PinLight:
            return s < .5 ? std::min(b, 2 * s) : std::max(b, 2 * s - 1);
        case BlendMode::HardMix:
            return vivid(b, s) < .5 ? 0 : 1;
        default:
            return s;
        }
    }

    RGB blend(BlendMode mode, RGB b, RGB s, double coverage)
    {
        switch (mode) {
        case BlendMode::Hue:
            return setLum(setSat(s, saturation(b)), luminance(b));
        case BlendMode::Saturation:
            return setLum(setSat(b, saturation(s)), luminance(b));
        case BlendMode::Color:
            return setLum(s, luminance(b));
        case BlendMode::Brightness:
            return setLum(b, luminance(s));
        case BlendMode::DarkerColor:
            return luminance(s) < luminance(b) ? s : b;
        case BlendMode::LighterColor:
            return luminance(s) > luminance(b) ? s : b;
        default:
            for (int i = 0; i < 3; ++i)
                s[i] = channel(mode, b[i], s[i], coverage);
            return s;
        }
    }

    RGB straight(QRgb p)
    {
        const double a = qAlpha(p);
        return { qRed(p) / a, qGreen(p) / a, qBlue(p) / a };
    }

    template <class Pixel> Pixel composite(Pixel dst, QRgb src, BlendMode mode, double opacity)
    {
        const double sa = qAlpha(src) * opacity / 255;
        if (sa <= 0)
            return dst;
        const RGB s = straight(src);
        constexpr bool deep = std::is_same_v<Pixel, QRgba64>;
        constexpr int maxValue = deep ? 65535 : 255;
        double da;
        RGB b { };
        if constexpr (deep) {
            const double a = dst.alpha();
            da = a / maxValue;
            if (a)
                b = { dst.red() / a, dst.green() / a, dst.blue() / a };
        } else {
            da = double(qAlpha(dst)) / maxValue;
            if (da)
                b = straight(dst);
        }
        const RGB mixed = blend(mode, b, s, sa);
        const int alpha = qRound(maxValue * (sa + da * (1 - sa)));
        auto out = [&](int i) {
            const double value = da * (1 - sa) * b[i] + sa * ((1 - da) * s[i] + da * mixed[i]);
            return std::clamp(qRound(maxValue * value), 0, alpha);
        };
        if constexpr (deep)
            return QRgba64::fromRgba64(out(0), out(1), out(2), alpha);
        else
            return qRgba(out(0), out(1), out(2), alpha);
    }

} // namespace

void compositeLayer(QPainter &p, QImage source, BlendMode mode)
{
    if (mode <= BlendMode::Add || mode == BlendMode::PassThrough
        || p.device()->devType() != QInternal::Image) {
        p.setCompositionMode(toCompositionMode(mode));
        p.drawImage(QPointF(), source);
        return;
    }
    const auto &dst = *static_cast<const QImage *>(p.device());
    if (source.size() != dst.size() || source.format() != QImage::Format_ARGB32_Premultiplied)
        return;
    const double opacity = p.opacity();
    if (dst.format() == QImage::Format_RGBA64_Premultiplied) {
        // Never quantize the backdrop of a 16-bit export through ARGB32.
        QImage result = dst.copy();
        if (result.isNull())
            return;
        uchar *rows = result.bits(); // Detaches here, not in the threads
        const qsizetype stride = result.bytesPerLine();
        fx::parallelRows(result.height(), [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                auto *row = reinterpret_cast<QRgba64 *>(rows + y * stride);
                const auto *src = reinterpret_cast<const QRgb *>(source.constScanLine(y));
                for (int x = 0; x < result.width(); ++x)
                    if (qAlpha(src[x]))
                        row[x] = composite(row[x], src[x], mode, opacity);
            }
        });
        source = std::move(result);
    } else {
        const QImage converted = dst.format() == QImage::Format_ARGB32_Premultiplied
            ? QImage()
            : dst.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        const QImage &back = converted.isNull() ? dst : converted;
        if (back.format() != QImage::Format_ARGB32_Premultiplied)
            return;
        uchar *rows = source.bits(); // Detaches here, not in the threads
        const qsizetype stride = source.bytesPerLine();
        const int width = source.width();
        fx::parallelRows(source.height(), [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                auto *row = reinterpret_cast<QRgb *>(rows + y * stride);
                const auto *base = reinterpret_cast<const QRgb *>(back.constScanLine(y));
                for (int x = 0; x < width; ++x)
                    row[x] = qAlpha(row[x]) ? composite(base[x], row[x], mode, opacity) : base[x];
            }
        });
    }
    // Replace through the painter so the device's clip is still respected.
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.setOpacity(1);
    p.drawImage(QPointF(), source);
}

bool directGroupBlend(const Layer &layer)
{
    if (layer.blend == BlendMode::Normal)
        return true;
    if (layer.blend != BlendMode::PassThrough || !layer.isContainer())
        return false;
    const auto &opacity = layer.transform.channel(Channel::Opacity);
    return !opacity.isAnimated() && opacity.baseValue() == 100;
}

namespace {

    // Whether anything in `layer`, looking through Pass Through folders, reads
    // what lies below it. Hidden layers count: matte renders can draw them.
    bool readsBackdrop(const Layer &layer, bool direct)
    {
        return std::any_of(layer.children.begin(), layer.children.end(), [direct](const auto &c) {
            if (c->blend != BlendMode::Normal && c->blend != BlendMode::PassThrough)
                return true;
            // A direct adjustment child is composited apart by the folder itself.
            if (!direct && c->type == LayerType::Adjustment
                && std::any_of(c->effects.begin(), c->effects.end(),
                    [](const LayerEffect &e) { return e.enabled; }))
                return true;
            return c->blend == BlendMode::PassThrough && c->isContainer() && readsBackdrop(*c, false);
        });
    }

    bool hasPassThroughChild(const Layer &layer)
    {
        return std::any_of(layer.children.begin(), layer.children.end(),
            [](const auto &c) { return c->blend == BlendMode::PassThrough; });
    }

    // Below full opacity an isolated group fades as one picture; keep that look.
    bool fullyOpaque(const Layer &layer)
    {
        for (const Layer *l = &layer; l; l = l->parent) {
            const auto &opacity = l->transform.channel(Channel::Opacity);
            if (opacity.isAnimated() || opacity.baseValue() != 100)
                return false;
        }
        return true;
    }

} // namespace

// A plain group only needs a separate surface if a child can read the
// backdrop. The invisible scene root always draws onto the canvas itself.
bool isolatesChildBlends(const Layer &layer)
{
    return layer.parent && layer.type == LayerType::Group && layer.blend == BlendMode::Normal
        && (readsBackdrop(layer, true) || (hasPassThroughChild(layer) && !fullyOpaque(layer)));
}

void thresholdMonochrome(QImage &image)
{
    if (image.isNull())
        return;
    uchar *const rows = image.bits(); // Detaches here, not in the threads
    const qsizetype stride = image.bytesPerLine();
    const int width = image.width();
    fx::parallelRows(image.height(), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            auto *row = reinterpret_cast<QRgb *>(rows + y * stride);
            for (int x = 0; x < width; ++x) {
                const QRgb v = row[x];
                row[x] = qAlpha(v) < 128        ? 0
                    : qGray(v) * 2 >= qAlpha(v) ? qRgb(255, 255, 255)
                                                : qRgb(0, 0, 0);
            }
        }
    });
}

} // namespace wp
