#include "VolumeLight.h"

#include "render/fx/FxUtil.h"

#include <algorithm>
#include <cmath>

namespace wp::fx {
namespace {
    struct Light {
        QPointF from, to;
        int start, end;
        double strength;
        bool moving() const { return strength > 0 && end > start && from != to; }
        QPointF at(int frame) const
        {
            if (!moving())
                return from;
            const double t = std::clamp((double(frame) - start) / (end - start), 0., 1.);
            return from + (to - from) * t;
        }
    };

    double number(const LayerEffect &e, const char *key, double fallback, double low, double high)
    {
        double v = e.params.value(QLatin1String(key), fallback).toDouble();
        return std::isfinite(v) ? std::clamp(v, low, high) : fallback;
    }
    Light lightFor(const LayerEffect &e)
    {
        auto pos = [&](const char *key, double def) { return number(e, key, def, -50000, 50000); };
        return { { pos("fromX", -400), pos("fromY", -180) }, { pos("toX", 400), pos("toY", -180) },
            qRound(number(e, "startFrame", 1, 1, 100000)) - 1,
            qRound(number(e, "endFrame", 48, 1, 100000)) - 1, number(e, "strength", .8, 0, 1) };
    }
}

bool movingLight(const LayerEffect &e)
{
    return lightFor(e).moving();
}

void volumeLight(
    QImage &image, const LayerEffect &e, double ppu, int frame, const QTransform *stageToPixel)
{
    const auto light = lightFor(e);
    if (!light.strength || !std::isfinite(ppu) || ppu <= 0)
        return;
    const int w = image.width(), h = image.height();
    const QTransform transform
        = stageToPixel ? *stageToPixel : QTransform(ppu, 0, 0, ppu, w * .5, h * .5);
    bool valid = false;
    const auto pixelToStage = transform.inverted(&valid);
    if (!valid)
        return;
    const QPointF source = light.at(frame);
    const double z = number(e, "lightZ", 240, 1, 10000);
    const double depth = number(e, "depth", 32, 0, 1000);
    const double radius = number(e, "radius", 24, 0, 400);
    QColor colour = e.params.value("lightColor").value<QColor>();
    if (!colour.isValid())
        colour = Qt::white;

    // A smoothed silhouette gives the cel rounded edges. Premultiplied
    // luminance also gives painted internal detail a height above the base.
    QImage field = image.copy();
    if (field.isNull())
        return;
    blur(field, std::min(1200., radius * ppu));
    const bool luma = e.params.value("volume").toInt() == 1;
    auto height = [&](int x, int y) {
        const auto v = reinterpret_cast<const QRgb *>(field.constScanLine(y))[x];
        return (luma ? qGray(v) : qAlpha(v)) * (depth / 255.);
    };
    auto *bits = image.bits();
    const auto stride = image.bytesPerLine();
    if (!bits)
        return;
    parallelRows(h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            auto *row = reinterpret_cast<QRgb *>(bits + y * stride);
            for (int x = 0; x < w; ++x) {
                const QRgb p = row[x];
                const int a = qAlpha(p);
                if (!a)
                    continue;
                // Gradients transform with the transpose of the stage-to-pixel
                // linear map. This keeps the light in stage space as the camera moves.
                const double gx
                    = .5 * (height(std::min(x + 1, w - 1), y) - height(std::max(x - 1, 0), y));
                const double gy
                    = .5 * (height(x, std::min(y + 1, h - 1)) - height(x, std::max(y - 1, 0)));
                const double nx = -(gx * transform.m11() + gy * transform.m12());
                const double ny = -(gx * transform.m21() + gy * transform.m22());
                auto d = source - pixelToStage.map(QPointF(x + .5, y + .5));
                const double dz = z - height(x, y);
                const double length = std::sqrt(
                    (1 + nx * nx + ny * ny) * (d.x() * d.x() + d.y() * d.y() + dz * dz));
                if (!(length > 0) || !std::isfinite(length))
                    continue;
                const double diffuse = std::clamp((nx * d.x() + ny * d.y() + dz) / length, 0., 1.);
                // Keep ambient light in shadow, add a small sheen even on dark paint.
                auto shade = [&](int channel, double tint) {
                    const double lit = channel * .35 + (.8 * channel + .12 * a) * diffuse * tint;
                    return std::clamp(
                        qRound(std::lerp(double(channel), lit, light.strength)), 0, a);
                };
                row[x] = qRgba(shade(qRed(p), colour.redF()), shade(qGreen(p), colour.greenF()),
                    shade(qBlue(p), colour.blueF()), a);
            }
        }
    });
}
}
