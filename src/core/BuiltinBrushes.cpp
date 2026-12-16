// The built-in brush presets and groups. Tips and textures are generated
// here, so nothing but code ships with the app.

#include "core/BrushLibrary.h"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {
    QString tr(const char *text) { return QCoreApplication::translate("wp::Brush", text); }

    // Deterministic value noise, tiling with the given period.
    double hashNoise(int x, int y, int seed)
    {
        uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + uint32_t(seed) * 2246822519u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return double((h ^ (h >> 16)) & 0xffff) / 65535.0;
    }

    double valueNoise(double x, double y, int period, int seed)
    {
        const int x0 = int(std::floor(x)), y0 = int(std::floor(y));
        const double fx = x - x0, fy = y - y0;
        auto at = [&](int ix, int iy) {
            return hashNoise(((ix % period) + period) % period, ((iy % period) + period) % period,
                seed);
        };
        const double sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
        const double a = at(x0, y0) + (at(x0 + 1, y0) - at(x0, y0)) * sx;
        const double b = at(x0, y0 + 1) + (at(x0 + 1, y0 + 1) - at(x0, y0 + 1)) * sx;
        return a + (b - a) * sy;
    }

    // Paper grain tile: fine fibres plus coarser tooth, white = paint passes.
    QImage paperGrain(int size, double coarse, int seed)
    {
        QImage img(size, size, QImage::Format_Grayscale8);
        for (int y = 0; y < size; ++y) {
            uchar *row = img.scanLine(y);
            for (int x = 0; x < size; ++x) {
                double v = 0.0, amp = 1.0, total = 0.0;
                for (int o = 0; o < 4; ++o) {
                    const int period = (size / 8) << o;
                    const double f = double(period) / size;
                    v += amp * valueNoise(x * f, y * f, period, seed + o);
                    total += amp;
                    amp *= coarse;
                }
                v /= total;
                row[x] = uchar(std::clamp((v - 0.25) / 0.5, 0.0, 1.0) * 255.0);
            }
        }
        return img;
    }

    // Image tip of scattered dots (spray, chalk).
    QImage dotsTip(int size, int count, int seed)
    {
        QImage img(size, size, QImage::Format_Grayscale8);
        img.fill(0);
        const double c = size / 2.0;
        for (int i = 0; i < count; ++i) {
            const double a = hashNoise(i, 1, seed) * 6.283185307179586;
            const double r = std::sqrt(hashNoise(i, 2, seed)) * (c - 2);
            const int px = int(c + std::cos(a) * r), py = int(c + std::sin(a) * r);
            const int v = 120 + int(hashNoise(i, 3, seed) * 135);
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int x = px + dx, y = py + dy;
                    if (x < 0 || y < 0 || x >= size || y >= size)
                        continue;
                    const int w = (dx == 0 && dy == 0) ? v : v / 3;
                    uchar &p = img.scanLine(y)[x];
                    p = uchar(std::max<int>(p, w));
                }
        }
        return img;
    }

    BrushDynamic pressure(double minimum, ResponseCurve curve = {})
    {
        BrushDynamic d;
        d.input = PenInput::Pressure;
        d.minimum = minimum;
        d.curve = curve;
        return d;
    }

    BrushPreset make(const char *id, const char *name, const char *group)
    {
        BrushPreset p;
        p.id = QStringLiteral("builtin.") + QLatin1String(id);
        p.name = tr(name);
        p.group = QLatin1String(group);
        p.builtin = true;
        return p;
    }
} // namespace

QVector<BrushGroup> builtinBrushGroups()
{
    return {
        { QLatin1String(brushgroup::Pen), tr("Pen"), QStringLiteral("tools/brush") },
        { QLatin1String(brushgroup::Pencil), tr("Pencil"), QStringLiteral("tools/pencil") },
        { QLatin1String(brushgroup::Ink), tr("Ink & Marker"), QStringLiteral("tools/stroke") },
        { QLatin1String(brushgroup::Paint), tr("Paint"), QStringLiteral("tools/paint") },
        { QLatin1String(brushgroup::Watercolor), tr("Watercolor"), QStringLiteral("tools/paint") },
        { QLatin1String(brushgroup::Airbrush), tr("Airbrush"), QStringLiteral("tools/brush") },
        { QLatin1String(brushgroup::Blend), tr("Blend"), QStringLiteral("tools/smooth-editor") },
        { QLatin1String(brushgroup::Eraser), tr("Eraser"), QStringLiteral("tools/eraser") },
        { QLatin1String(brushgroup::Decoration), tr("Decoration"), QStringLiteral("actions/effects") },
    };
}

QVector<BrushPreset> builtinBrushPresets()
{
    QVector<BrushPreset> out;

    { // The anime inking pen: hard, strongly pressure-sensitive.
        BrushPreset p = make("g-pen", QT_TRANSLATE_NOOP("wp::Brush", "G-pen"), brushgroup::Pen);
        p.tip.hardness = 0.95;
        p.size = 8;
        p.sizeDynamic = pressure(0.1, ResponseCurve({ { 0, 0 }, { 0.5, 0.42 }, { 1, 1 } }));
        p.spacing = 0.08;
        out.push_back(p);
    }
    { // Fine lines, very thin at light pressure.
        BrushPreset p = make("mapping-pen", QT_TRANSLATE_NOOP("wp::Brush", "Mapping pen"),
            brushgroup::Pen);
        p.tip.hardness = 0.95;
        p.size = 3;
        p.sizeDynamic = pressure(0.05);
        p.spacing = 0.08;
        out.push_back(p);
    }
    { // Graphite on paper: grain, light touches stay faint, tilt shades.
        BrushPreset p = make("pencil", QT_TRANSLATE_NOOP("wp::Brush", "Real pencil"),
            brushgroup::Pencil);
        p.tip.hardness = 0.7;
        p.size = 4;
        p.sizeDynamic = pressure(0.6);
        p.flow = 0.85;
        p.flowDynamic = pressure(0.1, ResponseCurve::power(1.4));
        p.tip.roundnessDynamic.input = PenInput::TiltAltitude;
        p.tip.roundnessDynamic.minimum = 0.35;
        p.tip.angleInput = PenInput::TiltDirection;
        p.spacing = 0.1;
        p.texture.image = paperGrain(256, 0.55, 11);
        p.texture.strength = 0.85;
        p.texture.strengthDynamic = pressure(0.4, ResponseCurve({ { 0, 1 }, { 1, 0 } }));
        p.stabilizerAmount = 0.1;
        out.push_back(p);
    }
    { // A marker: flat colour that does not darken where strokes overlap.
        BrushPreset p = make("marker", QT_TRANSLATE_NOOP("wp::Brush", "Marker"), brushgroup::Ink);
        p.tip.hardness = 0.85;
        p.size = 14;
        p.opacity = 0.8;
        p.spacing = 0.06;
        out.push_back(p);
    }
    { // Soft, slow build-up.
        BrushPreset p = make("airbrush", QT_TRANSLATE_NOOP("wp::Brush", "Soft airbrush"),
            brushgroup::Airbrush);
        p.tip.hardness = 0.0;
        p.size = 80;
        p.flow = 0.08;
        p.flowDynamic = pressure(0.0);
        p.spacing = 0.05;
        p.stabilizerMode = 0;
        out.push_back(p);
    }
    {
        BrushPreset p = make("spray", QT_TRANSLATE_NOOP("wp::Brush", "Spray"), brushgroup::Airbrush);
        p.tip.shape = BrushTip::Shape::Image;
        p.tip.image = dotsTip(128, 90, 5);
        p.tip.angleJitter = 180;
        p.size = 60;
        p.flowDynamic = pressure(0.2);
        p.spacing = 0.3;
        p.scatter = 0.2;
        p.stabilizerMode = 0;
        out.push_back(p);
    }
    { // Drags the colour under the tip.
        BrushPreset p = make("blend", QT_TRANSLATE_NOOP("wp::Brush", "Blend"), brushgroup::Blend);
        p.tip.hardness = 0.3;
        p.size = 40;
        p.blend = BrushBlend::Smudge;
        p.mixing = 0.6;
        p.flowDynamic = pressure(0.2);
        p.spacing = 0.08;
        out.push_back(p);
    }
    {
        BrushPreset p = make("blur", QT_TRANSLATE_NOOP("wp::Brush", "Blur"), brushgroup::Blend);
        p.tip.hardness = 0.2;
        p.size = 50;
        p.blend = BrushBlend::Blur;
        p.flowDynamic = pressure(0.3);
        p.spacing = 0.1;
        out.push_back(p);
    }
    {
        BrushPreset p = make("eraser-hard", QT_TRANSLATE_NOOP("wp::Brush", "Hard eraser"),
            brushgroup::Eraser);
        p.tip.hardness = 0.95;
        p.size = 20;
        p.blend = BrushBlend::Erase;
        p.spacing = 0.08;
        out.push_back(p);
    }
    {
        BrushPreset p = make("eraser-soft", QT_TRANSLATE_NOOP("wp::Brush", "Soft eraser"),
            brushgroup::Eraser);
        p.tip.hardness = 0.1;
        p.size = 60;
        p.blend = BrushBlend::Erase;
        p.flow = 0.4;
        p.flowDynamic = pressure(0.1);
        p.spacing = 0.06;
        out.push_back(p);
    }
    return out;
}

} // namespace wp
