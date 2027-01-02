#include "render/Generators.h"

#include "render/Nature.h"
#include "render/Space3D.h"

#include "render/fx/FxUtil.h"

#include <QLinearGradient>
#include <QPainterPath>
#include <QRadialGradient>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace wp {

namespace {

    using fx::rand01;

    constexpr double kTau = 2.0 * std::numbers::pi;

    // Everything below draws in camera-local coordinates: origin at the camera
    // centre, size W x H, +y down.
    struct Gen {
        QPainter &p;
        const GeneratorSettings &g;
        double W = 0, H = 0;
        double t = 0; // seconds
        int frame = 0;
        double baseOpacity = 1.0;

        double num(const char *key, double def) const
        {
            const QVariant v = g.params.value(QLatin1String(key));
            return v.isValid() ? v.toDouble() : def;
        }
        QColor col(const char *key, const QColor &def) const
        {
            const QVariant v = g.params.value(QLatin1String(key));
            return v.canConvert<QColor>() ? v.value<QColor>() : def;
        }
        uint32_t seed() const { return uint32_t(std::max(0.0, num("seed", 1))); }
    };

    double wrap(double v, double lo, double hi)
    {
        const double span = hi - lo;
        if (span <= 0)
            return lo;
        double r = std::fmod(v - lo, span);
        if (r < 0)
            r += span;
        return lo + r;
    }

    QColor withAlpha(QColor c, double a)
    {
        c.setAlphaF(std::clamp(a, 0.0, 1.0));
        return c;
    }

    // Soft round dot sprite in `c` (alpha fades to the edge).
    QImage dotSprite(const QColor &c)
    {
        QImage img(64, 64, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter sp(&img);
        QRadialGradient grad(QPointF(32, 32), 32);
        grad.setColorAt(0, c);
        grad.setColorAt(0.35, withAlpha(c, c.alphaF() * 0.55));
        grad.setColorAt(1, withAlpha(c, 0));
        sp.setPen(Qt::NoPen);
        sp.setBrush(grad);
        sp.drawEllipse(QRectF(0, 0, 64, 64));
        return img;
    }

    // Four-point star glint with a soft core.
    QImage glintSprite(const QColor &c)
    {
        QImage img(96, 96, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter sp(&img);
        sp.setRenderHint(QPainter::Antialiasing, true);
        sp.setPen(Qt::NoPen);
        QRadialGradient grad(QPointF(48, 48), 20);
        grad.setColorAt(0, c);
        grad.setColorAt(1, withAlpha(c, 0));
        sp.setBrush(grad);
        sp.drawEllipse(QRectF(28, 28, 40, 40));
        QColor core = c;
        core = QColor::fromRgbF(std::min(1.0, core.redF() * 0.4 + 0.6),
            std::min(1.0, core.greenF() * 0.4 + 0.6), std::min(1.0, core.blueF() * 0.4 + 0.6),
            c.alphaF());
        sp.setBrush(core);
        QPolygonF star;
        const double R = 46, r = 4.5;
        for (int i = 0; i < 8; ++i) {
            const double a = i * std::numbers::pi / 4.0 - std::numbers::pi / 2.0;
            const double rad = i % 2 == 0 ? R : r;
            star << QPointF(48 + std::cos(a) * rad, 48 + std::sin(a) * rad);
        }
        sp.drawPolygon(star);
        return img;
    }

    void drawSprite(Gen &s, const QImage &sprite, const QPointF &c, double size, double alpha)
    {
        if (alpha <= 0.003 || size <= 0.05)
            return;
        QPainter &p = s.p;
        p.setOpacity(s.baseOpacity * std::clamp(alpha, 0.0, 1.0));
        p.drawImage(QRectF(c.x() - size / 2, c.y() - size / 2, size, size), sprite);
    }

    // ---- Noise ------------------------------------------------------------------

    void noise(Gen &s)
    {
        const double scale = std::max(2.0, s.num("scale", 120));
        const double contrast = std::clamp(s.num("contrast", 0.5), 0.0, 1.0);
        const QColor c = s.col("color", QColor(255, 255, 255, 60));
        const double z = s.t * s.num("speed", 1.0) * 0.6;
        const uint32_t seed = s.seed();
        // The field is smooth, so it is computed at reduced resolution and scaled up.
        const double step = std::max(2.0, std::min(scale / 6.0, std::max(s.W, s.H) / 160.0 * 1.0));
        const int iw = std::clamp(int(std::ceil(s.W / step)), 2, 960);
        const int ih = std::clamp(int(std::ceil(s.H / step)), 2, 540);
        QImage img(iw, ih, QImage::Format_ARGB32_Premultiplied);
        const double sx = s.W / iw, sy = s.H / ih;
        const float k = float(1.0 + contrast * 5.0);
        for (int y = 0; y < ih; ++y) {
            auto *line = reinterpret_cast<uint32_t *>(img.scanLine(y));
            for (int x = 0; x < iw; ++x) {
                const float px = float((x + 0.5) * sx / scale), py = float((y + 0.5) * sy / scale);
                float v = 0.55f * fx::valueNoise3(px, py, float(z), seed)
                    + 0.3f * fx::valueNoise3(px * 2.1f, py * 2.1f, float(z) * 1.3f, seed + 1)
                    + 0.15f * fx::valueNoise3(px * 4.3f, py * 4.3f, float(z) * 1.7f, seed + 2);
                v = std::clamp((v - 0.5f) * k + 0.5f, 0.0f, 1.0f);
                const int a = int(v * c.alpha() + 0.5f);
                line[x] = qRgba(c.red() * a / 255, c.green() * a / 255, c.blue() * a / 255, a);
            }
        }
        s.p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        s.p.drawImage(QRectF(-s.W / 2, -s.H / 2, s.W, s.H), img);
    }

    // ---- Light leak ----------------------------------------------------------------

    void lightLeak(Gen &s)
    {
        const QColor c1 = s.col("color1", QColor(255, 120, 60));
        const QColor c2 = s.col("color2", QColor(255, 220, 120));
        const double intensity = std::clamp(s.num("intensity", 0.6), 0.0, 2.0);
        const double speed = s.num("speed", 1.0);
        const uint32_t seed = s.seed();
        const double big = std::max(s.W, s.H);
        const int blobs = 5;
        for (int i = 0; i < blobs; ++i) {
            const double ph1 = rand01(seed, uint32_t(i), 1) * kTau;
            const double ph2 = rand01(seed, uint32_t(i), 2) * kTau;
            const double f1 = 0.08 + rand01(seed, uint32_t(i), 3) * 0.18;
            const double f2 = 0.06 + rand01(seed, uint32_t(i), 4) * 0.16;
            // Blobs drift from the frame edges inwards and back.
            const double bx = std::sin(s.t * speed * f1 * kTau + ph1) * s.W * 0.6;
            const double by = std::sin(s.t * speed * f2 * kTau + ph2) * s.H * 0.6;
            const double radius = big * (0.3 + rand01(seed, uint32_t(i), 5) * 0.35);
            const double pulse = 0.65 + 0.35 * std::sin(s.t * speed * (0.5 + f1) * kTau + ph2);
            const double mix = rand01(seed, uint32_t(i), 6);
            const QColor c = QColor::fromRgbF(c1.redF() + (c2.redF() - c1.redF()) * mix,
                c1.greenF() + (c2.greenF() - c1.greenF()) * mix,
                c1.blueF() + (c2.blueF() - c1.blueF()) * mix);
            const double a = std::clamp(intensity * 0.55 * pulse, 0.0, 1.0);
            QRadialGradient g(QPointF(bx, by), radius);
            g.setColorAt(0, withAlpha(c, a));
            g.setColorAt(0.5, withAlpha(c, a * 0.35));
            g.setColorAt(1, withAlpha(c, 0));
            s.p.setBrush(g);
            s.p.drawEllipse(QPointF(bx, by), radius, radius);
        }
    }

    // ---- Particles -------------------------------------------------------------------

    void sparkles(Gen &s, int count, double size, double speed, double spread, const QColor &c)
    {
        const uint32_t seed = s.seed();
        const QImage sprite = glintSprite(c);
        for (int i = 0; i < count; ++i) {
            const double x = (rand01(seed, uint32_t(i), 1) - 0.5) * s.W * spread;
            const double y = (rand01(seed, uint32_t(i), 2) - 0.5) * s.H * spread;
            const double ph = rand01(seed, uint32_t(i), 3) * kTau;
            const double freq = 0.4 + rand01(seed, uint32_t(i), 4) * 1.4;
            double b = 0.5 + 0.5 * std::sin(s.t * speed * freq * kTau + ph);
            b = b * b * b;
            const double sz = size * (0.5 + rand01(seed, uint32_t(i), 5)) * (0.25 + 0.75 * b) * 4.0;
            drawSprite(s, sprite, QPointF(x, y), sz, b);
        }
    }

    void motes(Gen &s, int count, double size, double speed, double spread, double gravity,
        const QColor &c, bool snow)
    {
        const uint32_t seed = s.seed();
        const QImage sprite = dotSprite(c);
        const double mx = s.W * 0.5 * std::max(0.1, spread) + 20, my = s.H * 0.5 * std::max(0.1, spread) + 20;
        for (int i = 0; i < count; ++i) {
            const double x0 = (rand01(seed, uint32_t(i), 1) * 2 - 1) * mx;
            const double y0 = (rand01(seed, uint32_t(i), 2) * 2 - 1) * my;
            const double depth = 0.35 + rand01(seed, uint32_t(i), 3) * 0.65;
            const double ph = rand01(seed, uint32_t(i), 4) * kTau;
            double vy = snow ? (30 + 50 * depth) : (6 + 10 * depth) * (rand01(seed, uint32_t(i), 5) - 0.3);
            vy += gravity * 40.0;
            const double vx = snow ? 0.0 : (rand01(seed, uint32_t(i), 6) - 0.5) * 24.0;
            const double sway = (snow ? 24.0 : 14.0) * depth;
            const double x = wrap(x0 + vx * s.t * speed + std::sin(s.t * speed * 0.8 + ph) * sway, -mx, mx);
            const double y = wrap(y0 + vy * s.t * speed, -my, my);
            double a = depth * (snow ? 0.9 : 0.55);
            if (!snow)
                a *= 0.6 + 0.4 * std::sin(s.t * speed * 1.3 + ph);
            drawSprite(s, sprite, QPointF(x, y), size * depth * (snow ? 1.6 : 2.2), a);
        }
    }

    void rain(Gen &s, int count, double size, double speed, double spread, double gravity,
        const QColor &c)
    {
        const uint32_t seed = s.seed();
        const double mx = s.W * 0.5 * std::max(0.1, spread) + 60, my = s.H * 0.5 * std::max(0.1, spread) + 60;
        const double slant = 0.18;
        s.p.setRenderHint(QPainter::Antialiasing, true);
        for (int i = 0; i < count; ++i) {
            const double depth = 0.4 + rand01(seed, uint32_t(i), 3) * 0.6;
            const double vy = (1100 + gravity * 200) * depth * speed;
            const double x0 = (rand01(seed, uint32_t(i), 1) * 2 - 1) * mx;
            const double y0 = (rand01(seed, uint32_t(i), 2) * 2 - 1) * my;
            const double x = wrap(x0 - slant * vy * s.t, -mx, mx);
            const double y = wrap(y0 + vy * s.t, -my, my);
            const double len = size * 5.0 * depth + 6;
            QPen pen(withAlpha(c, c.alphaF() * (0.25 + 0.5 * depth)), std::max(0.6, size * 0.12 * depth),
                Qt::SolidLine, Qt::RoundCap);
            s.p.setPen(pen);
            s.p.drawLine(QPointF(x, y), QPointF(x + slant * len, y - len));
        }
        s.p.setPen(Qt::NoPen);
    }

    void petals(Gen &s, int count, double size, double speed, double spread, double gravity,
        const QColor &c)
    {
        const uint32_t seed = s.seed();
        const double mx = s.W * 0.5 * std::max(0.1, spread) + 40, my = s.H * 0.5 * std::max(0.1, spread) + 40;
        s.p.setRenderHint(QPainter::Antialiasing, true);
        for (int i = 0; i < count; ++i) {
            const double depth = 0.5 + rand01(seed, uint32_t(i), 3) * 0.5;
            const double ph = rand01(seed, uint32_t(i), 4) * kTau;
            const double vy = (35 + gravity * 40) * depth;
            const double x0 = (rand01(seed, uint32_t(i), 1) * 2 - 1) * mx;
            const double y0 = (rand01(seed, uint32_t(i), 2) * 2 - 1) * my;
            const double x = wrap(x0 + 25 * depth * s.t * speed + std::sin(s.t * speed * 0.9 + ph) * 45 * depth, -mx, mx);
            const double y = wrap(y0 + vy * s.t * speed, -my, my);
            const double rot = rand01(seed, uint32_t(i), 5) * 360.0
                + s.t * speed * (40 + 120 * rand01(seed, uint32_t(i), 6));
            const double flip = std::abs(std::cos(s.t * speed * 1.4 + ph * 2)) * 0.8 + 0.2;
            const double shade = 0.85 + 0.3 * rand01(seed, uint32_t(i), 7);
            QColor pc = QColor::fromRgbF(std::min(1.0, c.redF() * shade),
                std::min(1.0, c.greenF() * shade), std::min(1.0, c.blueF() * shade), c.alphaF() * 0.9);
            s.p.save();
            s.p.translate(x, y);
            s.p.rotate(rot);
            s.p.scale(1.0, flip);
            QPainterPath petal;
            const double w = size * 1.5 * depth, h = size * 0.85 * depth;
            petal.moveTo(-w, 0);
            petal.cubicTo(-w * 0.4, -h * 1.4, w * 0.7, -h * 1.1, w, 0);
            petal.cubicTo(w * 0.7, h * 1.1, -w * 0.4, h * 1.4, -w, 0);
            s.p.setBrush(pc);
            s.p.drawPath(petal);
            s.p.restore();
        }
    }

    void fireworks(Gen &s, int count, double size, double speed, double spread, double gravity,
        const QColor &base)
    {
        const uint32_t seed = s.seed();
        const int bursts = std::clamp(count / 60, 1, 8);
        const int per = std::clamp(count / bursts, 12, 90);
        s.p.setRenderHint(QPainter::Antialiasing, true);
        for (int b = 0; b < bursts; ++b) {
            const double period = (2.6 + rand01(seed, uint32_t(b), 1) * 1.4) / std::max(0.05, speed);
            const double off = rand01(seed, uint32_t(b), 2) * period;
            const double cycleF = (s.t + off) / period;
            const int cycle = int(std::floor(cycleF));
            const double u = cycleF - cycle;
            const uint32_t cs = fx::hash32(seed * 31u + uint32_t(b) * 977u + uint32_t(cycle) * 7919u);
            const double cx = (rand01(cs, 1) - 0.5) * s.W * 0.7 * std::max(0.2, spread);
            const double cy = -s.H * (0.05 + rand01(cs, 2) * 0.3);
            const double radius = (140 + rand01(cs, 3) * 120) * std::max(0.4, size / 6.0);
            double hue = base.hsvHueF();
            if (hue < 0)
                hue = 0.1;
            hue = std::fmod(hue + (rand01(cs, 4) - 0.5) * 0.8 + 1.0, 1.0);
            const QColor tint = QColor::fromHsvF(hue, std::max(0.25, double(base.hsvSaturationF())),
                std::max(0.8, double(base.valueF())), base.alphaF());
            const double launch = 0.2;
            if (u < launch) {
                const double k = u / launch;
                const double e = 1.0 - (1.0 - k) * (1.0 - k);
                const double y = s.H * 0.5 + (cy - s.H * 0.5) * e;
                const double y2 = s.H * 0.5 + (cy - s.H * 0.5) * std::max(0.0, e - 0.12);
                QPen pen(withAlpha(tint, 0.8), 2.0, Qt::SolidLine, Qt::RoundCap);
                s.p.setPen(pen);
                s.p.drawLine(QPointF(cx, y2), QPointF(cx, y));
                s.p.setPen(Qt::NoPen);
                continue;
            }
            const double tau = (u - launch) / (1.0 - launch);
            const double fade = std::pow(1.0 - tau, 1.4);
            if (tau < 0.12) {
                const double fr = radius * 0.6;
                QRadialGradient g(QPointF(cx, cy), fr);
                const double fa = (1.0 - tau / 0.12) * 0.8 * tint.alphaF();
                g.setColorAt(0, withAlpha(QColor(255, 255, 255), fa));
                g.setColorAt(0.3, withAlpha(tint, fa * 0.5));
                g.setColorAt(1, withAlpha(tint, 0));
                s.p.setBrush(g);
                s.p.drawEllipse(QPointF(cx, cy), fr, fr);
                s.p.setBrush(Qt::NoBrush);
            }
            for (int i = 0; i < per; ++i) {
                const double ang = (i + rand01(cs, uint32_t(i), 5) * 0.8) / per * kTau;
                const double sp = 0.65 + rand01(cs, uint32_t(i), 6) * 0.35;
                auto posAt = [&](double tk) {
                    const double e = 1.0 - (1.0 - tk) * (1.0 - tk);
                    return QPointF(cx + std::cos(ang) * radius * sp * e,
                        cy + std::sin(ang) * radius * sp * e + (gravity + 0.8) * radius * 0.45 * tk * tk);
                };
                const int trail = 4;
                QPointF prev = posAt(tau);
                for (int k = 1; k <= trail; ++k) {
                    const double tk = std::max(0.0, tau - k * 0.025);
                    const QPointF cur = posAt(tk);
                    const double a = fade * (1.0 - double(k) / (trail + 1)) * 0.85;
                    s.p.setPen(QPen(withAlpha(tint, a * tint.alphaF()), std::max(0.8, size * 0.28),
                        Qt::SolidLine, Qt::RoundCap));
                    s.p.drawLine(prev, cur);
                    prev = cur;
                }
                s.p.setPen(Qt::NoPen);
                const double twinkle = tau > 0.6 ? 0.6 + 0.4 * std::sin(tau * 90 + i) : 1.0;
                const QPointF head = posAt(tau);
                const double hr = std::max(1.0, size * 0.45);
                QRadialGradient g(head, hr * 2.4);
                g.setColorAt(0, withAlpha(QColor(255, 255, 255), fade * twinkle * tint.alphaF()));
                g.setColorAt(0.4, withAlpha(tint, fade * twinkle * 0.6 * tint.alphaF()));
                g.setColorAt(1, withAlpha(tint, 0));
                s.p.setBrush(g);
                s.p.drawEllipse(head, hr * 2.4, hr * 2.4);
            }
            s.p.setBrush(Qt::NoBrush);
        }
    }

    void particles(Gen &s)
    {
        const QString preset = s.g.params.value(QStringLiteral("preset"), QStringLiteral("sparkles")).toString();
        const int count = std::clamp(int(s.num("count", 120)), 1, 5000);
        const double size = std::max(0.5, s.num("size", 6.0));
        const double speed = s.num("speed", 1.0);
        const double spread = std::max(0.05, s.num("spread", 1.0));
        const double gravity = s.num("gravity", 0.0);
        const QColor c = s.col("color", QColor(255, 245, 200));
        if (preset == QLatin1String("dust"))
            motes(s, count, size, speed, spread, gravity, c, false);
        else if (preset == QLatin1String("snow"))
            motes(s, count, size, speed, spread, gravity, c, true);
        else if (preset == QLatin1String("rain"))
            rain(s, count, size, speed, spread, gravity, c);
        else if (preset == QLatin1String("fireworks"))
            fireworks(s, count, size, speed, spread, gravity, c);
        else if (preset == QLatin1String("petals"))
            petals(s, count, size, speed, spread, gravity, c);
        else
            sparkles(s, count, size, speed, spread, c);
    }

    // ---- Speed lines ----------------------------------------------------------------

    void speedLines(Gen &s)
    {
        const QString mode = s.g.params.value(QStringLiteral("mode"), QStringLiteral("radial")).toString();
        const int count = std::clamp(int(s.num("count", 80)), 1, 600);
        const QColor c = s.col("color", QColor(255, 255, 255, 200));
        const QPointF centre(s.num("centerX", 0), s.num("centerY", 0));
        const double inner = std::max(0.0, s.num("innerRadius", 300));
        const double thick = std::max(0.5, s.num("thickness", 4));
        // The jitter changes every frame, which gives the hand-drawn "boiling" look.
        const uint32_t seed = fx::hash32(s.seed() * 2654435761u + uint32_t(s.frame) * 40503u + 99u);
        s.p.setRenderHint(QPainter::Antialiasing, true);
        s.p.setBrush(c);
        if (mode == QLatin1String("parallel")) {
            for (int i = 0; i < count; ++i) {
                const double y = (rand01(seed, uint32_t(i), 1) - 0.5) * s.H * 1.1;
                const double len = s.W * (0.15 + rand01(seed, uint32_t(i), 2) * 0.55);
                const double x = (rand01(seed, uint32_t(i), 3) - 0.5) * s.W * 1.2 - len * 0.5;
                const double w = thick * (0.4 + rand01(seed, uint32_t(i), 4));
                QPolygonF poly;
                poly << QPointF(x, y) << QPointF(x + len, y - w * 0.5) << QPointF(x + len, y + w * 0.5);
                s.p.drawPolygon(poly);
            }
            return;
        }
        const double far = std::hypot(s.W, s.H) * 0.5 + std::hypot(centre.x(), centre.y()) + 50;
        for (int i = 0; i < count; ++i) {
            const double jitter = (rand01(seed, uint32_t(i), 1) - 0.5) * 0.9;
            const double ang = (i + jitter) / count * kTau;
            const double r0 = inner * (0.85 + rand01(seed, uint32_t(i), 2) * 0.5);
            const double r1 = far * (0.85 + rand01(seed, uint32_t(i), 3) * 0.3);
            const double w = thick * (0.4 + rand01(seed, uint32_t(i), 4) * 1.2);
            if (r1 <= r0)
                continue;
            const QPointF d(std::cos(ang), std::sin(ang));
            const QPointF n(-d.y(), d.x());
            QPolygonF poly;
            poly << centre + d * r0 << centre + d * r1 + n * (w * 0.5) << centre + d * r1 - n * (w * 0.5);
            s.p.drawPolygon(poly);
        }
    }

    // ---- Lens flare -----------------------------------------------------------------

    void lensFlare(Gen &s)
    {
        const QPointF L(s.num("x", -400), s.num("y", -250));
        const QColor c = s.col("color", QColor(255, 230, 190));
        const double k = std::clamp(s.num("intensity", 1.0), 0.0, 3.0);
        const int rays = std::clamp(int(s.num("rays", 8)), 0, 32);
        const double big = std::max(s.W, s.H);
        auto A = [&](double a) { return std::clamp(a * k * c.alphaF(), 0.0, 1.0); };
        s.p.setRenderHint(QPainter::Antialiasing, true);

        // Rays.
        for (int i = 0; i < rays; ++i) {
            const double ang = (i + 0.5 * (i % 2)) * std::numbers::pi / std::max(1, rays) * 2.0
                + 0.15 * std::sin(i * 2.3);
            const double len = big * (0.25 + 0.3 * std::abs(std::sin(i * 1.7 + 0.5)));
            const double w = big * 0.004 * (1 + (i % 3));
            const QPointF d(std::cos(ang), std::sin(ang)), n(-d.y(), d.x());
            QLinearGradient g(L, L + d * len);
            g.setColorAt(0, withAlpha(c, A(0.55)));
            g.setColorAt(1, withAlpha(c, 0));
            s.p.setBrush(g);
            QPolygonF poly;
            poly << L + n * w << L + d * len << L - n * w;
            s.p.drawPolygon(poly);
        }
        // Glow and core.
        const double gr = big * 0.28;
        QRadialGradient glow(L, gr);
        glow.setColorAt(0, withAlpha(QColor(255, 255, 255), A(0.95)));
        glow.setColorAt(0.12, withAlpha(c, A(0.7)));
        glow.setColorAt(0.45, withAlpha(c, A(0.2)));
        glow.setColorAt(1, withAlpha(c, 0));
        s.p.setBrush(glow);
        s.p.drawEllipse(L, gr, gr);
        // Ghosts along the line through the frame centre.
        struct Ghost {
            double pos, radius, alpha;
            int hue;
        };
        const Ghost ghosts[] = { { 0.35, 0.035, 0.35, 20 }, { 0.7, 0.07, 0.22, -30 },
            { 1.15, 0.04, 0.4, 40 }, { 1.6, 0.11, 0.18, 0 }, { 2.1, 0.06, 0.3, -50 } };
        for (const Ghost &gh : ghosts) {
            const QPointF pos = L * (1.0 - gh.pos);
            const double r = big * gh.radius;
            QColor gc = c.toHsv();
            gc.setHsv((gc.hue() + gh.hue + 360) % 360, std::min(255, gc.saturation() + 40), gc.value());
            QRadialGradient ring(pos, r);
            ring.setColorAt(0, withAlpha(gc, A(gh.alpha * 0.25)));
            ring.setColorAt(0.7, withAlpha(gc, A(gh.alpha * 0.45)));
            ring.setColorAt(0.9, withAlpha(gc, A(gh.alpha)));
            ring.setColorAt(1, withAlpha(gc, 0));
            s.p.setBrush(ring);
            s.p.drawEllipse(pos, r, r);
        }
    }

} // namespace

void renderGenerator(
    QPainter &p, const Scene &scene, const Layer &layer, int frame, const QPolygonF &area)
{
    const GeneratorSettings &g = layer.generator;
    const auto col = [&](const char *key, const QColor &def) {
        const QVariant v = g.params.value(QLatin1String(key));
        return v.canConvert<QColor>() ? v.value<QColor>() : def;
    };
    const auto num = [&](const char *key, double def) {
        return g.params.value(QLatin1String(key), def).toDouble();
    };
    QPainterPath clip;
    clip.addPolygon(area);
    clip.closeSubpath();
    const QPointF centre = area.boundingRect().center();

    p.save();
    p.setPen(Qt::NoPen);
    switch (g.type) {
    case GeneratorSettings::Type::Solid:
        p.fillPath(clip, col("color", Qt::black));
        break;
    case GeneratorSettings::Type::Space3D:
        // In camera coordinates, then moved and sized as the layer says.
        p.setTransform(scene.cameraMatrixAt(frame), true);
        p.setTransform(layer.worldTransform(frame), true);
        drawSpace3D(p, g, frame, QSize(scene.width, scene.height));
        break;
    case GeneratorSettings::Type::Nature:
        // Camera coordinates with the layer's place, like the 3D scene.
        p.setTransform(scene.cameraMatrixAt(frame), true);
        p.setTransform(layer.worldTransform(frame), true);
        drawNature(p, g, frame, scene.fps, QSize(scene.width, scene.height));
        break;
    case GeneratorSettings::Type::Gradient: {
        const QColor c1 = col("color1", QColor(255, 214, 160, 150));
        const QColor c2 = col("color2", QColor(255, 255, 255, 0));
        if (g.params.value("radial").toBool()) {
            QRadialGradient grad(centre + QPointF(num("centerX", 0), num("centerY", 0)),
                std::max(1.0, num("radius", 900)));
            grad.setColorAt(0, c1);
            grad.setColorAt(1, c2);
            p.fillPath(clip, grad);
        } else {
            const double a = qDegreesToRadians(num("angle", 90));
            const double half = 0.5 * std::max(scene.width, scene.height);
            const QPointF d(std::cos(a) * half, std::sin(a) * half);
            QLinearGradient grad(centre - d, centre + d);
            grad.setColorAt(0, c1);
            grad.setColorAt(1, c2);
            p.fillPath(clip, grad);
        }
        break;
    }
    default: {
        // Procedural generators work in camera-local coordinates (origin = camera centre).
        p.setTransform(scene.cameraMatrixAt(frame), true);
        p.setClipRect(scene.cameraRect(), Qt::IntersectClip);
        Gen s { p, g, double(scene.width), double(scene.height),
            scene.fps > 0 ? frame / scene.fps : double(frame) / 24.0, frame, p.opacity() };
        switch (g.type) {
        case GeneratorSettings::Type::Noise:
            noise(s);
            break;
        case GeneratorSettings::Type::LightLeak:
            lightLeak(s);
            break;
        case GeneratorSettings::Type::Particles:
            particles(s);
            break;
        case GeneratorSettings::Type::SpeedLines:
            speedLines(s);
            break;
        case GeneratorSettings::Type::LensFlare:
            lensFlare(s);
            break;
        default:
            break;
        }
        break;
    }
    }
    p.restore();
}

} // namespace wp
