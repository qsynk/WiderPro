// The built-in brush presets and groups. Tips and textures are generated
// here, so nothing but code ships with the app.

#include "core/BrushLibrary.h"

#include <QCoreApplication>

#include <QPainter>
#include <functional>
#include <numbers>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <cstdint>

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

    constexpr double kTwoPi = 6.283185307179586;

    QImage blank(int size)
    {
        QImage img(size, size, QImage::Format_Grayscale8);
        img.fill(0);
        return img;
    }

    // Image tip of scattered dots (spray, chalk).
    QImage dotsTip(int size, int count, int seed)
    {
        QImage img = blank(size);
        const double c = size / 2.0;
        for (int i = 0; i < count; ++i) {
            const double a = hashNoise(i, 1, seed) * kTwoPi;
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

    // Canvas weave: crossing threads, white = paint passes.
    QImage canvasWeave(int size, int thread, int seed)
    {
        QImage img(size, size, QImage::Format_Grayscale8);
        for (int y = 0; y < size; ++y) {
            uchar *row = img.scanLine(y);
            for (int x = 0; x < size; ++x) {
                const double u = std::sin(x * kTwoPi / thread) * 0.5 + 0.5;
                const double v = std::sin(y * kTwoPi / thread) * 0.5 + 0.5;
                const bool over = ((x / thread + y / thread) & 1) != 0;
                double h = over ? 0.5 + 0.5 * u * (0.6 + 0.4 * v) : 0.5 + 0.5 * v * (0.6 + 0.4 * u);
                h = h * 0.8 + hashNoise(x, y, seed) * 0.2;
                row[x] = uchar(std::clamp((h - 0.3) / 0.6, 0.0, 1.0) * 255.0);
            }
        }
        return img;
    }

    // Charcoal / crayon: high-contrast, speckled grain with streaks.
    QImage charcoalNoise(int size, double streak, int seed)
    {
        QImage img(size, size, QImage::Format_Grayscale8);
        for (int y = 0; y < size; ++y) {
            uchar *row = img.scanLine(y);
            for (int x = 0; x < size; ++x) {
                const double fine = hashNoise(x, y, seed);
                const double coarse = valueNoise(x * streak, y * 0.12 * streak, size / 8, seed + 3);
                const double v = fine * 0.55 + coarse * 0.45;
                row[x] = uchar(std::clamp((v - 0.38) / 0.22, 0.0, 1.0) * 255.0);
            }
        }
        return img;
    }

    // Soft, wet-paper mottling for watercolour washes.
    QImage wetMottle(int size, int seed)
    {
        QImage img(size, size, QImage::Format_Grayscale8);
        for (int y = 0; y < size; ++y) {
            uchar *row = img.scanLine(y);
            for (int x = 0; x < size; ++x) {
                const double v = valueNoise(x / 6.0, y / 6.0, size / 6, seed) * 0.6
                    + valueNoise(x / 16.0, y / 16.0, size / 16, seed + 1) * 0.4;
                row[x] = uchar(std::clamp((v - 0.2) / 0.6, 0.0, 1.0) * 160.0 + 95);
            }
        }
        return img;
    }

    // Several parallel bristle dots in a row (flat brushes, dry brush).
    QImage bristleTip(int size, int bristles, int seed)
    {
        QImage img = blank(size);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        const double w = size * 0.9 / bristles;
        for (int i = 0; i < bristles; ++i) {
            const double cx = size * 0.05 + w * (i + 0.5);
            const double len = size * (0.55 + 0.4 * hashNoise(i, 1, seed));
            const int v = 150 + int(hashNoise(i, 2, seed) * 105);
            p.setBrush(QColor(v, v, v));
            p.drawRoundedRect(QRectF(cx - w * 0.42, (size - len) / 2, w * 0.84, len), w * 0.4, w * 0.4);
        }
        return img;
    }

    // Flat-ended bristle tip with ragged ends (round brushes have `bristles` dots on a circle).
    QImage bristleRoundTip(int size, int bristles, int seed)
    {
        QImage img = blank(size);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        const double c = size / 2.0;
        for (int i = 0; i < bristles; ++i) {
            const double a = hashNoise(i, 4, seed) * kTwoPi;
            const double r = std::sqrt(hashNoise(i, 5, seed)) * c * 0.8;
            const double d = size * (0.07 + 0.06 * hashNoise(i, 6, seed));
            const int v = 140 + int(hashNoise(i, 7, seed) * 115);
            p.setBrush(QColor(v, v, v));
            p.drawEllipse(QPointF(c + std::cos(a) * r, c + std::sin(a) * r), d, d);
        }
        return img;
    }

    QImage splatterTip(int size, int seed)
    {
        QImage img = blank(size);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(Qt::white);
        const double c = size / 2.0;
        p.drawEllipse(QPointF(c, c), size * 0.16, size * 0.16);
        for (int i = 0; i < 26; ++i) {
            const double a = hashNoise(i, 1, seed) * kTwoPi;
            const double r = (0.15 + 0.8 * hashNoise(i, 2, seed)) * c * 0.95;
            const double d = size * (0.01 + 0.045 * (1.0 - r / c) * hashNoise(i, 3, seed) * 2);
            p.drawEllipse(QPointF(c + std::cos(a) * r, c + std::sin(a) * r), d + 0.8, d + 0.8);
        }
        return img;
    }

    QImage starTip(int size, int points, double inner)
    {
        QImage img = blank(size);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(Qt::white);
        QPainterPath path;
        const double c = size / 2.0, R = c * 0.92;
        for (int i = 0; i < points * 2; ++i) {
            const double r = (i & 1) ? R * inner : R;
            const double a = -kTwoPi / 4 + i * kTwoPi / (points * 2);
            const QPointF pt(c + std::cos(a) * r, c + std::sin(a) * r);
            if (i == 0)
                path.moveTo(pt);
            else
                path.lineTo(pt);
        }
        path.closeSubpath();
        p.drawPath(path);
        return img;
    }

    // Four-pointed sparkle with a soft core.
    QImage sparkleTip(int size)
    {
        QImage img = blank(size);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        const double c = size / 2.0;
        QRadialGradient g(c, c, c * 0.45);
        g.setColorAt(0, Qt::white);
        g.setColorAt(1, Qt::black);
        p.setBrush(g);
        p.drawEllipse(QPointF(c, c), c * 0.45, c * 0.45);
        p.setBrush(Qt::white);
        QPainterPath path;
        const double R = c * 0.95, r = c * 0.08;
        path.moveTo(c, c - R);
        path.quadTo(c + r, c - r, c + R, c);
        path.quadTo(c + r, c + r, c, c + R);
        path.quadTo(c - r, c + r, c - R, c);
        path.quadTo(c - r, c - r, c, c - R);
        p.drawPath(path);
        return img;
    }

    QImage snowTip(int size)
    {
        QImage img = blank(size);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        const double c = size / 2.0;
        p.setPen(QPen(Qt::white, size * 0.045, Qt::SolidLine, Qt::RoundCap));
        for (int i = 0; i < 6; ++i) {
            p.save();
            p.translate(c, c);
            p.rotate(i * 60);
            p.drawLine(QPointF(0, 0), QPointF(0, -c * 0.9));
            p.drawLine(QPointF(0, -c * 0.55), QPointF(-c * 0.2, -c * 0.75));
            p.drawLine(QPointF(0, -c * 0.55), QPointF(c * 0.2, -c * 0.75));
            p.restore();
        }
        return img;
    }

    QImage leafTip(int size)
    {
        QImage img = blank(size);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(Qt::white);
        const double c = size / 2.0;
        QPainterPath path;
        path.moveTo(c, size * 0.06);
        path.cubicTo(size * 0.98, size * 0.3, size * 0.85, size * 0.78, c, size * 0.94);
        path.cubicTo(size * 0.15, size * 0.78, size * 0.02, size * 0.3, c, size * 0.06);
        p.drawPath(path);
        p.setPen(QPen(QColor(70, 70, 70), size * 0.022, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(c, size * 0.12), QPointF(c, size * 0.9));
        return img;
    }

    QImage grassTip(int size, int seed)
    {
        QImage img = blank(size);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(Qt::NoBrush);
        for (int i = 0; i < 7; ++i) {
            const double x0 = size * (0.2 + 0.6 * hashNoise(i, 1, seed));
            const double lean = (hashNoise(i, 2, seed) - 0.5) * size * 0.5;
            const double h = size * (0.55 + 0.4 * hashNoise(i, 3, seed));
            p.setPen(QPen(Qt::white, size * 0.035, Qt::SolidLine, Qt::RoundCap));
            QPainterPath path(QPointF(x0, size * 0.96));
            path.quadTo(x0, size * 0.96 - h * 0.6, x0 + lean, size * 0.96 - h);
            p.drawPath(path);
        }
        return img;
    }

    QImage discTip(int size, double radius, double softness)
    {
        QImage img = blank(size);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        const double c = size / 2.0, r = c * radius;
        QRadialGradient g(c, c, r);
        g.setColorAt(0, Qt::white);
        g.setColorAt(std::clamp(1.0 - softness, 0.0, 0.99), Qt::white);
        g.setColorAt(1, Qt::black);
        p.setBrush(g);
        p.drawEllipse(QPointF(c, c), r, r);
        return img;
    }

    BrushDynamic dyn(PenInput input, double minimum, ResponseCurve curve = {})
    {
        BrushDynamic d;
        d.input = input;
        d.minimum = minimum;
        d.curve = curve;
        return d;
    }

    BrushDynamic pressure(double minimum, ResponseCurve curve = {})
    {
        return dyn(PenInput::Pressure, minimum, curve);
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

    void setTexture(BrushPreset &p, QImage image, double scale, double strength,
        BrushDynamic strengthDynamic = {})
    {
        p.texture.image = std::move(image);
        p.texture.scale = scale;
        p.texture.strength = strength;
        p.texture.strengthDynamic = strengthDynamic;
    }

    // Pictures that run along a stroke: the left and right sides meet.
    QImage ribbonTip(int width, int height, const std::function<void(QPainter &, double, double)> &draw)
    {
        QImage img(width, height, QImage::Format_Grayscale8);
        img.fill(Qt::black);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        // Drawn three times over, so that what crosses a side comes in at the other.
        for (int i = -1; i <= 1; ++i) {
            p.save();
            p.translate(i * width, 0);
            draw(p, width, height);
            p.restore();
        }
        return img;
    }

    QImage chainTip()
    {
        return ribbonTip(160, 64, [](QPainter &p, double w, double h) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(Qt::white, h * 0.13));
            p.drawRoundedRect(QRectF(w * 0.04, h * 0.14, w * 0.57, h * 0.72), h * 0.36, h * 0.36);
            p.setPen(QPen(Qt::white, h * 0.2, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(w * 0.55, h / 2), QPointF(w * 1.1, h / 2));
        });
    }

    QImage laceTip()
    {
        return ribbonTip(96, 96, [](QPainter &p, double w, double h) {
            p.fillRect(QRectF(0, h * 0.06, w, h * 0.09), Qt::white);
            p.setPen(Qt::NoPen);
            p.setBrush(Qt::white);
            p.drawChord(QRectF(0, -h * 0.28, w, h * 1.2), 180 * 16, 180 * 16);
            p.setBrush(Qt::black);
            p.drawEllipse(QPointF(w / 2, h * 0.68), w * 0.11, w * 0.11);
            for (int i = 0; i < 5; ++i) {
                const double a = (i + 0.5) / 5.0 * std::numbers::pi;
                p.drawEllipse(QPointF(w / 2 - std::cos(a) * w * 0.31, h * 0.34 + std::sin(a) * h * 0.24),
                    w * 0.055, w * 0.055);
            }
        });
    }

    QImage ropeTip()
    {
        return ribbonTip(64, 64, [](QPainter &p, double w, double h) {
            p.setBrush(Qt::white);
            p.setPen(QPen(Qt::black, h * 0.07));
            QPainterPath strand;
            strand.moveTo(-w * 0.35, h * 0.86);
            strand.cubicTo(w * 0.15, h * 0.9, w * 0.35, h * 0.1, w * 1.05, h * 0.1);
            strand.cubicTo(w * 1.45, h * 0.18, w * 0.9, h * 0.92, w * 0.3, h * 0.92);
            strand.cubicTo(w * 0.0, h * 0.94, -w * 0.3, h * 0.94, -w * 0.35, h * 0.86);
            for (int i = -1; i <= 1; ++i)
                p.drawPath(strand.translated(i * w * 0.5, 0));
        });
    }

    QImage stitchTip()
    {
        return ribbonTip(96, 32, [](QPainter &p, double w, double h) {
            p.setPen(QPen(Qt::white, h * 0.32, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(w * 0.18, h / 2), QPointF(w * 0.74, h / 2));
        });
    }

    void setImageTip(BrushPreset &p, QImage image)
    {
        p.tip.shape = BrushTip::Shape::Image;
        p.tip.image = std::move(image);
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
    const ResponseCurve soft = ResponseCurve({ { 0, 0 }, { 0.5, 0.42 }, { 1, 1 } });
    const ResponseCurve fading = ResponseCurve({ { 0, 1 }, { 1, 0 } });

    // ---- Pen ---------------------------------------------------------------
    { // The anime inking pen: hard, strongly pressure-sensitive.
        BrushPreset p = make("g-pen", QT_TRANSLATE_NOOP("wp::Brush", "G-pen"), brushgroup::Pen);
        p.tip.hardness = 0.95;
        p.size = 8;
        p.sizeDynamic = pressure(0.1, soft);
        p.spacing = 0.08;
        p.taperStart = 6;
        p.taperEnd = 14;
        p.stabilizerAmount = 0.3;
        out.push_back(p);
    }
    { // Fine lines, very thin at light pressure.
        BrushPreset p = make("mapping-pen", QT_TRANSLATE_NOOP("wp::Brush", "Mapping pen"),
            brushgroup::Pen);
        p.tip.hardness = 0.95;
        p.size = 3;
        p.sizeDynamic = pressure(0.05);
        p.spacing = 0.08;
        p.taperEnd = 6;
        out.push_back(p);
    }
    // (Real pencil sits third: tests/tst_brushes.cpp pins builtinBrushPresets().at(2).)
    { // Graphite on paper: grain, light touches stay faint, tilt shades.
        BrushPreset p = make("pencil", QT_TRANSLATE_NOOP("wp::Brush", "Real pencil"),
            brushgroup::Pencil);
        p.tip.hardness = 0.7;
        p.size = 4;
        p.sizeDynamic = pressure(0.6);
        p.flow = 0.85;
        p.flowDynamic = pressure(0.1, ResponseCurve::power(1.4));
        p.tip.roundnessDynamic = dyn(PenInput::TiltAltitude, 0.35);
        p.tip.angleInput = PenInput::TiltDirection;
        p.spacing = 0.1;
        setTexture(p, paperGrain(256, 0.55, 11), 1.0, 0.85, pressure(0.4, fading));
        p.stabilizerAmount = 0.1;
        out.push_back(p);
    }
    { // Slightly softer response, rounder lines.
        BrushPreset p = make("turnip-pen", QT_TRANSLATE_NOOP("wp::Brush", "Turnip pen"),
            brushgroup::Pen);
        p.tip.hardness = 0.9;
        p.size = 10;
        p.sizeDynamic = pressure(0.05, ResponseCurve::power(0.8));
        p.spacing = 0.07;
        p.taperStart = 8;
        p.taperEnd = 18;
        p.stabilizerAmount = 0.3;
        out.push_back(p);
    }
    { // Even line, hardly any size change.
        BrushPreset p = make("round-pen", QT_TRANSLATE_NOOP("wp::Brush", "Round pen"),
            brushgroup::Pen);
        p.tip.hardness = 0.9;
        p.size = 5;
        p.sizeDynamic = pressure(0.6);
        p.spacing = 0.07;
        out.push_back(p);
    }
    { // Constant width technical pen.
        BrushPreset p = make("milli-pen", QT_TRANSLATE_NOOP("wp::Brush", "Milli pen"),
            brushgroup::Pen);
        p.tip.hardness = 1.0;
        p.size = 2;
        p.spacing = 0.06;
        p.stabilizerAmount = 0.35;
        out.push_back(p);
    }
    { // Felt pen: soft edge, slight transparency.
        BrushPreset p = make("felt-pen", QT_TRANSLATE_NOOP("wp::Brush", "Felt pen"),
            brushgroup::Pen);
        p.tip.hardness = 0.6;
        p.size = 6;
        p.opacity = 0.92;
        p.sizeDynamic = pressure(0.4);
        p.spacing = 0.06;
        out.push_back(p);
    }
    { // Flat nib that turns with the stroke.
        BrushPreset p = make("calligraphy", QT_TRANSLATE_NOOP("wp::Brush", "Calligraphy"),
            brushgroup::Pen);
        p.tip.hardness = 1.0;
        p.tip.roundness = 0.22;
        p.tip.angle = 45;
        p.size = 18;
        p.sizeDynamic = pressure(0.5);
        p.spacing = 0.05;
        p.stabilizerAmount = 0.4;
        out.push_back(p);
    }
    { // Round dots at a distance: dotted lines.
        BrushPreset p = make("dot-pen", QT_TRANSLATE_NOOP("wp::Brush", "Dot pen"),
            brushgroup::Pen);
        p.tip.hardness = 0.95;
        p.size = 6;
        p.sizeDynamic = pressure(0.4);
        p.spacing = 1.8;
        p.stabilizerAmount = 0.2;
        out.push_back(p);
    }

    // ---- Pencil ------------------------------------------------------------
    { // 2B-like lead: fine grain, darker, steady line.
        BrushPreset p = make("mechanical-pencil", QT_TRANSLATE_NOOP("wp::Brush", "Mechanical pencil"),
            brushgroup::Pencil);
        p.tip.hardness = 0.85;
        p.size = 2.5;
        p.sizeDynamic = pressure(0.75);
        p.flow = 0.9;
        p.flowDynamic = pressure(0.3, ResponseCurve::power(1.2));
        p.spacing = 0.08;
        setTexture(p, paperGrain(256, 0.4, 21), 0.7, 0.6, pressure(0.3, fading));
        p.stabilizerAmount = 0.15;
        out.push_back(p);
    }
    { // Waxy, slightly coarser, builds up with pressure.
        BrushPreset p = make("colored-pencil", QT_TRANSLATE_NOOP("wp::Brush", "Colored pencil"),
            brushgroup::Pencil);
        p.tip.hardness = 0.75;
        p.size = 5;
        p.sizeDynamic = pressure(0.7);
        p.flow = 0.7;
        p.flowDynamic = pressure(0.15, ResponseCurve::power(1.3));
        p.tip.roundnessDynamic = dyn(PenInput::TiltAltitude, 0.4);
        p.tip.angleInput = PenInput::TiltDirection;
        p.valueJitter = 0.03;
        p.spacing = 0.09;
        setTexture(p, paperGrain(256, 0.6, 33), 1.2, 0.8, pressure(0.35, fading));
        out.push_back(p);
    }
    { // Broad, crumbly, very grainy.
        BrushPreset p = make("charcoal", QT_TRANSLATE_NOOP("wp::Brush", "Charcoal"),
            brushgroup::Pencil);
        p.tip.hardness = 0.5;
        p.size = 22;
        p.sizeDynamic = pressure(0.5);
        p.flow = 0.7;
        p.flowDynamic = pressure(0.1, ResponseCurve::power(1.3));
        p.tip.roundnessDynamic = dyn(PenInput::TiltAltitude, 0.3);
        p.tip.angleInput = PenInput::TiltDirection;
        p.spacing = 0.1;
        setTexture(p, charcoalNoise(256, 0.5, 41), 1.0, 0.95, pressure(0.5, fading));
        out.push_back(p);
    }
    { // Thick, waxy and rough.
        BrushPreset p = make("crayon", QT_TRANSLATE_NOOP("wp::Brush", "Crayon"),
            brushgroup::Pencil);
        p.tip.hardness = 0.8;
        p.size = 14;
        p.sizeDynamic = pressure(0.7);
        p.flow = 0.8;
        p.flowDynamic = pressure(0.3);
        p.spacing = 0.09;
        p.valueJitter = 0.04;
        setTexture(p, charcoalNoise(256, 0.9, 51), 1.4, 0.85, pressure(0.5, fading));
        out.push_back(p);
    }
    { // Soft, powdery, fills the tooth with pressure.
        BrushPreset p = make("pastel", QT_TRANSLATE_NOOP("wp::Brush", "Pastel"),
            brushgroup::Pencil);
        p.tip.hardness = 0.55;
        p.size = 20;
        p.sizeDynamic = pressure(0.6);
        p.flow = 0.6;
        p.flowDynamic = pressure(0.2);
        p.tip.angleInput = PenInput::TiltDirection;
        p.tip.roundnessDynamic = dyn(PenInput::TiltAltitude, 0.4);
        p.spacing = 0.1;
        setTexture(p, paperGrain(256, 0.7, 61), 1.6, 0.8, pressure(0.4, fading));
        out.push_back(p);
    }
    { // Dry, speckled, fairly light.
        BrushPreset p = make("chalk", QT_TRANSLATE_NOOP("wp::Brush", "Chalk"), brushgroup::Pencil);
        setImageTip(p, dotsTip(128, 220, 71));
        p.size = 24;
        p.sizeDynamic = pressure(0.6);
        p.flow = 0.7;
        p.flowDynamic = pressure(0.3);
        p.tip.angleJitter = 180;
        p.spacing = 0.15;
        p.scatter = 0.05;
        setTexture(p, charcoalNoise(256, 0.7, 81), 1.0, 0.7);
        out.push_back(p);
    }

    // ---- Ink & Marker ------------------------------------------------------
    { // A marker: flat colour that does not darken where strokes overlap.
        BrushPreset p = make("marker", QT_TRANSLATE_NOOP("wp::Brush", "Marker"), brushgroup::Ink);
        p.tip.hardness = 0.85;
        p.size = 14;
        p.opacity = 0.8;
        p.spacing = 0.06;
        out.push_back(p);
    }
    { // Soft brush pen: wide pressure range, tapering strokes.
        BrushPreset p = make("brush-pen", QT_TRANSLATE_NOOP("wp::Brush", "Brush pen"),
            brushgroup::Ink);
        p.tip.hardness = 0.85;
        p.size = 16;
        p.sizeDynamic = pressure(0.05, ResponseCurve::power(0.8));
        p.spacing = 0.06;
        p.taperStart = 10;
        p.taperEnd = 30;
        p.stabilizerAmount = 0.35;
        out.push_back(p);
    }
    { // Ink brush with dry, bristly edges when pressed lightly or moving fast.
        BrushPreset p = make("sumi", QT_TRANSLATE_NOOP("wp::Brush", "Sumi ink brush"),
            brushgroup::Ink);
        setImageTip(p, bristleRoundTip(128, 60, 91));
        p.size = 28;
        p.sizeDynamic = pressure(0.05, ResponseCurve::power(0.75));
        p.flow = 0.9;
        p.flowDynamic = dyn(PenInput::Velocity, 0.5, fading);
        p.tip.angleInput = PenInput::StrokeDirection;
        p.spacing = 0.07;
        p.taperStart = 10;
        p.taperEnd = 40;
        p.stabilizerAmount = 0.4;
        out.push_back(p);
    }

    // ---- Paint -------------------------------------------------------------
    { // Oil: bristle tip following the stroke, picks up colour.
        BrushPreset p = make("oil", QT_TRANSLATE_NOOP("wp::Brush", "Oil"), brushgroup::Paint);
        setImageTip(p, bristleTip(128, 14, 101));
        p.size = 40;
        p.tip.angleInput = PenInput::StrokeDirection;
        p.tip.angle = 90;
        p.sizeDynamic = pressure(0.5);
        p.mixing = 0.25;
        p.spacing = 0.08;
        p.hueJitter = 0.005;
        p.valueJitter = 0.03;
        setTexture(p, canvasWeave(128, 4, 5), 1.0, 0.3, pressure(0.2, fading));
        out.push_back(p);
    }
    { // Gouache: flat opaque colour, soft canvas grain.
        BrushPreset p = make("gouache", QT_TRANSLATE_NOOP("wp::Brush", "Gouache"),
            brushgroup::Paint);
        p.tip.hardness = 0.9;
        p.size = 32;
        p.sizeDynamic = pressure(0.4);
        p.spacing = 0.07;
        p.mixing = 0.05;
        setTexture(p, paperGrain(256, 0.45, 111), 1.0, 0.25);
        out.push_back(p);
    }
    { // Thick paint that mixes with the colours underneath.
        BrushPreset p = make("thick-paint", QT_TRANSLATE_NOOP("wp::Brush", "Thick paint"),
            brushgroup::Paint);
        setImageTip(p, bristleTip(128, 9, 121));
        p.size = 44;
        p.tip.angleInput = PenInput::StrokeDirection;
        p.tip.angle = 90;
        p.sizeDynamic = pressure(0.5);
        p.mixing = 0.6;
        p.spacing = 0.07;
        p.hueJitter = 0.005;
        setTexture(p, canvasWeave(128, 6, 7), 1.0, 0.2);
        out.push_back(p);
    }

    // ---- Watercolor --------------------------------------------------------
    { // Round watercolour: soft edges that build up in layers.
        BrushPreset p = make("watercolor-round", QT_TRANSLATE_NOOP("wp::Brush", "Round watercolor"),
            brushgroup::Watercolor);
        p.tip.hardness = 0.5;
        p.size = 30;
        p.sizeDynamic = pressure(0.2, ResponseCurve::power(0.8));
        p.opacity = 0.6;
        p.flow = 0.5;
        p.flowDynamic = pressure(0.2);
        p.spacing = 0.06;
        p.hueJitter = 0.004;
        setTexture(p, wetMottle(256, 131), 1.0, 0.35);
        p.wetEdge = 0.8;
        p.wetEdgeWidth = 9;
        out.push_back(p);
    }
    { // Flat watercolour: a wide chisel tip.
        BrushPreset p = make("watercolor-flat", QT_TRANSLATE_NOOP("wp::Brush", "Flat watercolor"),
            brushgroup::Watercolor);
        p.tip.hardness = 0.7;
        p.tip.roundness = 0.3;
        p.tip.angle = 30;
        p.size = 44;
        p.sizeDynamic = pressure(0.4);
        p.opacity = 0.55;
        p.flow = 0.5;
        p.flowDynamic = pressure(0.2);
        p.spacing = 0.06;
        setTexture(p, wetMottle(256, 141), 1.0, 0.35);
        p.wetEdge = 0.8;
        p.wetEdgeWidth = 10;
        out.push_back(p);
    }
    { // Wet wash: large, very light, blends layers.
        BrushPreset p = make("wet-wash", QT_TRANSLATE_NOOP("wp::Brush", "Wet wash"),
            brushgroup::Watercolor);
        p.tip.hardness = 0.15;
        p.size = 90;
        p.opacity = 0.35;
        p.flow = 0.3;
        p.flowDynamic = pressure(0.1);
        p.spacing = 0.05;
        p.mixing = 0.2;
        p.stabilizerAmount = 0.4;
        setTexture(p, wetMottle(256, 151), 1.4, 0.25);
        out.push_back(p);
    }
    { // Dry brush: bristles leave gaps that grow with speed and light pressure.
        BrushPreset p = make("dry-brush", QT_TRANSLATE_NOOP("wp::Brush", "Dry brush"),
            brushgroup::Watercolor);
        setImageTip(p, bristleTip(128, 22, 161));
        p.size = 36;
        p.tip.angleInput = PenInput::StrokeDirection;
        p.tip.angle = 90;
        p.sizeDynamic = pressure(0.5);
        p.opacity = 0.85;
        p.flow = 0.8;
        p.flowDynamic = pressure(0.15, ResponseCurve::power(1.2));
        p.spacing = 0.06;
        setTexture(p, paperGrain(256, 0.6, 171), 1.0, 0.7, pressure(0.4, fading));
        out.push_back(p);
    }

    // ---- Airbrush ----------------------------------------------------------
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
        BrushPreset p = make("airbrush-hard", QT_TRANSLATE_NOOP("wp::Brush", "Hard airbrush"),
            brushgroup::Airbrush);
        p.tip.hardness = 0.6;
        p.size = 50;
        p.flow = 0.15;
        p.flowDynamic = pressure(0.0);
        p.spacing = 0.05;
        p.stabilizerMode = 0;
        out.push_back(p);
    }
    {
        BrushPreset p = make("spray", QT_TRANSLATE_NOOP("wp::Brush", "Spray"), brushgroup::Airbrush);
        setImageTip(p, dotsTip(128, 90, 5));
        p.tip.angleJitter = 180;
        p.size = 60;
        p.flowDynamic = pressure(0.2);
        p.spacing = 0.3;
        p.scatter = 0.2;
        p.stabilizerMode = 0;
        out.push_back(p);
    }
    { // Speckle of glints.
        BrushPreset p = make("sparkle-spray", QT_TRANSLATE_NOOP("wp::Brush", "Sparkle"),
            brushgroup::Airbrush);
        setImageTip(p, splatterTip(128, 181));
        p.tip.angleJitter = 180;
        p.size = 50;
        p.flowDynamic = pressure(0.2);
        p.spacing = 0.5;
        p.scatter = 0.35;
        p.valueJitter = 0.15;
        p.stabilizerMode = 0;
        out.push_back(p);
    }

    // ---- Blend -------------------------------------------------------------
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
    { // Small hard smudge for fingertip-style pushing.
        BrushPreset p = make("finger-tip", QT_TRANSLATE_NOOP("wp::Brush", "Finger tip"),
            brushgroup::Blend);
        p.tip.hardness = 0.6;
        p.size = 22;
        p.blend = BrushBlend::Smudge;
        p.mixing = 0.9;
        p.flowDynamic = pressure(0.3);
        p.spacing = 0.07;
        out.push_back(p);
    }
    { // Gentle smudge with a long smear.
        BrushPreset p = make("smudge", QT_TRANSLATE_NOOP("wp::Brush", "Smudge"), brushgroup::Blend);
        p.tip.hardness = 0.2;
        p.size = 34;
        p.blend = BrushBlend::Smudge;
        p.mixing = 0.35;
        p.flow = 0.8;
        p.flowDynamic = pressure(0.2);
        p.spacing = 0.06;
        out.push_back(p);
    }
    { // Smudge that leaves paper grain behind.
        BrushPreset p = make("textured-blender", QT_TRANSLATE_NOOP("wp::Brush", "Textured blender"),
            brushgroup::Blend);
        p.tip.hardness = 0.5;
        p.size = 36;
        p.blend = BrushBlend::Smudge;
        p.mixing = 0.6;
        p.flowDynamic = pressure(0.2);
        p.spacing = 0.07;
        setTexture(p, paperGrain(256, 0.55, 191), 1.0, 0.6);
        out.push_back(p);
    }

    // ---- Eraser ------------------------------------------------------------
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
    { // Lifts graphite slowly, like a kneaded eraser.
        BrushPreset p = make("eraser-kneaded", QT_TRANSLATE_NOOP("wp::Brush", "Kneaded eraser"),
            brushgroup::Eraser);
        p.tip.hardness = 0.3;
        p.size = 30;
        p.blend = BrushBlend::Erase;
        p.flow = 0.15;
        p.flowDynamic = pressure(0.05);
        p.spacing = 0.06;
        out.push_back(p);
    }
    { // Leaves paper grain behind.
        BrushPreset p = make("eraser-rough", QT_TRANSLATE_NOOP("wp::Brush", "Rough eraser"),
            brushgroup::Eraser);
        p.tip.hardness = 0.7;
        p.size = 28;
        p.blend = BrushBlend::Erase;
        p.flow = 0.8;
        p.flowDynamic = pressure(0.2);
        p.spacing = 0.08;
        setTexture(p, charcoalNoise(256, 0.6, 201), 1.0, 0.8);
        out.push_back(p);
    }

    // ---- Decoration --------------------------------------------------------
    { // Stars along the stroke, random turn and size.
        BrushPreset p = make("stars", QT_TRANSLATE_NOOP("wp::Brush", "Stars"),
            brushgroup::Decoration);
        setImageTip(p, starTip(96, 5, 0.45));
        p.tip.angleJitter = 30;
        p.size = 24;
        p.sizeDynamic = dyn(PenInput::Random, 0.4);
        p.spacing = 1.2;
        p.scatter = 0.4;
        p.hueJitter = 0.05;
        out.push_back(p);
    }
    {
        BrushPreset p = make("sparkles", QT_TRANSLATE_NOOP("wp::Brush", "Sparkles"),
            brushgroup::Decoration);
        setImageTip(p, sparkleTip(96));
        p.tip.angleJitter = 20;
        p.size = 28;
        p.sizeDynamic = dyn(PenInput::Random, 0.3);
        p.opacityDynamic = dyn(PenInput::Random, 0.5);
        p.spacing = 1.4;
        p.scatter = 0.6;
        out.push_back(p);
    }
    {
        BrushPreset p = make("snow", QT_TRANSLATE_NOOP("wp::Brush", "Snow"), brushgroup::Decoration);
        setImageTip(p, snowTip(96));
        p.tip.angleJitter = 180;
        p.size = 20;
        p.sizeDynamic = dyn(PenInput::Random, 0.3);
        p.spacing = 1.5;
        p.scatter = 1.0;
        out.push_back(p);
    }
    { // Leaves pointing along the stroke direction, with colour variation.
        BrushPreset p = make("leaves", QT_TRANSLATE_NOOP("wp::Brush", "Leaves"),
            brushgroup::Decoration);
        setImageTip(p, leafTip(96));
        p.tip.angleJitter = 70;
        p.size = 30;
        p.sizeDynamic = dyn(PenInput::Random, 0.5);
        p.spacing = 1.0;
        p.scatter = 0.5;
        p.hueJitter = 0.04;
        p.valueJitter = 0.15;
        out.push_back(p);
    }
    {
        BrushPreset p = make("grass", QT_TRANSLATE_NOOP("wp::Brush", "Grass"),
            brushgroup::Decoration);
        setImageTip(p, grassTip(96, 211));
        p.tip.angleJitter = 10;
        p.size = 40;
        p.sizeDynamic = dyn(PenInput::Random, 0.6);
        p.spacing = 0.5;
        p.scatter = 0.15;
        p.valueJitter = 0.1;
        out.push_back(p);
    }
    {
        BrushPreset p = make("dots", QT_TRANSLATE_NOOP("wp::Brush", "Dots"), brushgroup::Decoration);
        setImageTip(p, discTip(64, 0.9, 0.08));
        p.size = 16;
        p.sizeDynamic = dyn(PenInput::Random, 0.3);
        p.spacing = 1.6;
        p.scatter = 0.8;
        p.hueJitter = 0.08;
        out.push_back(p);
    }
    {
        BrushPreset p = make("chain", QT_TRANSLATE_NOOP("wp::Brush", "Chain"), brushgroup::Decoration);
        setImageTip(p, chainTip());
        p.tip.ribbon = true;
        p.size = 26;
        p.sizeDynamic = pressure(0.5);
        out.push_back(p);
    }
    {
        BrushPreset p = make("lace", QT_TRANSLATE_NOOP("wp::Brush", "Lace"), brushgroup::Decoration);
        setImageTip(p, laceTip());
        p.tip.ribbon = true;
        p.size = 40;
        p.sizeDynamic = pressure(0.5);
        out.push_back(p);
    }
    {
        BrushPreset p = make("rope", QT_TRANSLATE_NOOP("wp::Brush", "Rope"), brushgroup::Decoration);
        setImageTip(p, ropeTip());
        p.tip.ribbon = true;
        p.size = 22;
        p.sizeDynamic = pressure(0.5);
        out.push_back(p);
    }
    {
        BrushPreset p = make("stitches", QT_TRANSLATE_NOOP("wp::Brush", "Stitches"), brushgroup::Decoration);
        setImageTip(p, stitchTip());
        p.tip.ribbon = true;
        p.size = 9;
        p.sizeDynamic = pressure(0.5);
        out.push_back(p);
    }
    return out;
}

} // namespace wp
