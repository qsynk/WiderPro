#include "core/BrushShapes.h"

#include <QCoreApplication>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace wp {

namespace {

    constexpr double kTwoPi = 6.283185307179586;
    constexpr int kSide = 192;

    // A repeatable number 0..1 for a place.
    double chance(int a, int b, int seed)
    {
        uint32_t h = uint32_t(a) * 374761393u + uint32_t(b) * 668265263u + uint32_t(seed) * 2246822519u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return double((h ^ (h >> 16)) & 0xffff) / 65535.0;
    }

    // Smooth noise that repeats every `period`.
    double noise(double x, double y, int period, int seed)
    {
        const int x0 = int(std::floor(x)), y0 = int(std::floor(y));
        const double fx = x - x0, fy = y - y0;
        auto at = [&](int ix, int iy) {
            return chance(((ix % period) + period) % period, ((iy % period) + period) % period, seed);
        };
        const double sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
        const double a = at(x0, y0) + (at(x0 + 1, y0) - at(x0, y0)) * sx;
        const double b = at(x0, y0 + 1) + (at(x0 + 1, y0 + 1) - at(x0, y0 + 1)) * sx;
        return a + (b - a) * sy;
    }

    // Draws on a black square with coordinates -1..1.
    template <class F> QImage drawn(F &&draw)
    {
        QImage img(kSide, kSide, QImage::Format_Grayscale8);
        img.fill(0);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.translate(kSide / 2.0, kSide / 2.0);
        p.scale(kSide / 2.0, kSide / 2.0);
        p.setPen(Qt::NoPen);
        p.setBrush(Qt::white);
        draw(p);
        return img;
    }

    QPen stroke(double width, int grey = 255)
    {
        return QPen(QColor(grey, grey, grey), width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    }

    // Each pixel worked out for itself; x and y are -1..1.
    template <class F> QImage computed(int side, F &&value)
    {
        QImage img(side, side, QImage::Format_Grayscale8);
        for (int y = 0; y < side; ++y) {
            uchar *row = img.scanLine(y);
            for (int x = 0; x < side; ++x)
                row[x] = uchar(std::clamp(value(x, y), 0.0, 1.0) * 255.0 + 0.5);
        }
        return img;
    }

    QImage softRound(double hardness)
    {
        return computed(kSide, [hardness](int x, int y) {
            const double dx = (x + 0.5) / kSide * 2 - 1, dy = (y + 0.5) / kSide * 2 - 1;
            const double t = std::clamp((0.98 - std::hypot(dx, dy)) / std::max(0.02, 0.98 * (1 - hardness)), 0.0, 1.0);
            return t * t * (3 - 2 * t);
        });
    }

    QImage chalk()
    {
        return computed(kSide, [](int x, int y) {
            const double dx = (x + 0.5) / kSide * 2 - 1, dy = (y + 0.5) / kSide * 2 - 1;
            const double rim = 0.95 - 0.25 * noise(x / 14.0, y / 14.0, 64, 3);
            if (std::hypot(dx, dy) > rim)
                return 0.0;
            const double n = noise(x / 3.0, y / 3.0, 64, 5) * 0.7 + chance(x, y, 7) * 0.3;
            return (n - 0.42) * 4.0;
        });
    }

    QImage bristles()
    {
        return drawn([](QPainter &p) {
            for (int i = 0; i < 70; ++i) {
                const double a = chance(i, 1, 11) * kTwoPi, r = std::sqrt(chance(i, 2, 11)) * 0.86;
                const double d = 0.035 + 0.07 * chance(i, 3, 11);
                const int v = 130 + int(chance(i, 4, 11) * 125);
                p.setBrush(QColor(v, v, v));
                p.drawEllipse(QPointF(std::cos(a) * r, std::sin(a) * r), d, d);
            }
        });
    }

    QImage leaf()
    {
        return drawn([](QPainter &p) {
            QPainterPath path(QPointF(0, -0.94));
            path.cubicTo(0.7, -0.45, 0.62, 0.35, 0, 0.72);
            path.cubicTo(-0.62, 0.35, -0.7, -0.45, 0, -0.94);
            p.drawPath(path);
            p.setBrush(Qt::NoBrush);
            p.setPen(stroke(0.07));
            p.drawLine(QPointF(0, 0.65), QPointF(0.03, 0.96));
            p.setPen(stroke(0.035, 110));
            p.drawLine(QPointF(0, -0.72), QPointF(0, 0.66));
            for (int i = 0; i < 4; ++i) {
                const double y = -0.42 + i * 0.27;
                p.drawLine(QPointF(0, y), QPointF(0.3 - i * 0.02, y - 0.2));
                p.drawLine(QPointF(0, y), QPointF(-0.3 + i * 0.02, y - 0.2));
            }
        });
    }

    QImage mapleLeaf()
    {
        return drawn([](QPainter &p) {
            // Half of the outline; the other half mirrors it.
            const double half[][2] = { { 0, -0.96 }, { 0.12, -0.66 }, { 0.3, -0.75 }, { 0.24, -0.33 },
                { 0.55, -0.55 }, { 0.62, -0.38 }, { 0.93, -0.42 }, { 0.72, -0.1 }, { 0.86, 0.02 },
                { 0.4, 0.33 }, { 0.48, 0.52 }, { 0.04, 0.46 } };
            QPolygonF outline;
            for (const auto &pt : half)
                outline << QPointF(pt[0], pt[1]);
            for (int i = int(std::size(half)) - 1; i > 0; --i)
                outline << QPointF(-half[i][0], half[i][1]);
            p.drawPolygon(outline);
            p.setBrush(Qt::NoBrush);
            p.setPen(stroke(0.06));
            p.drawLine(QPointF(0, 0.4), QPointF(0.02, 0.96));
            p.setPen(stroke(0.03, 120));
            for (const QPointF &tip : { QPointF(0, -0.7), QPointF(0.65, -0.35), QPointF(-0.65, -0.35),
                     QPointF(0.35, 0.28), QPointF(-0.35, 0.28) })
                p.drawLine(QPointF(0, 0.38), tip);
        });
    }

    QImage needleTwig()
    {
        return drawn([](QPainter &p) {
            p.setBrush(Qt::NoBrush);
            p.setPen(stroke(0.075));
            p.drawLine(QPointF(0, 0.95), QPointF(0, -0.9));
            for (int i = 0; i < 13; ++i) {
                const double y = 0.82 - i * 0.13;
                const double reach = 0.72 - i * 0.035;
                p.setPen(stroke(0.045, 255 - int(chance(i, 1, 13) * 60)));
                for (int side : { -1, 1 })
                    p.drawLine(QPointF(0, y), QPointF(side * reach * (0.75 + 0.35 * chance(i, side + 3, 13)),
                                                  y - 0.28 - 0.12 * chance(i, side + 5, 13)));
            }
        });
    }

    QImage grassBlade()
    {
        return drawn([](QPainter &p) {
            const double lean[] = { -0.42, 0.06, 0.5 }, tall[] = { 1.4, 1.92, 1.25 },
                         from[] = { -0.14, 0.0, 0.16 };
            for (int i = 0; i < 3; ++i) {
                const QPointF base(from[i], 0.96), top(from[i] + lean[i], 0.96 - tall[i]);
                QPainterPath path(base - QPointF(0.085, 0));
                path.quadTo(QPointF(from[i] - 0.06, 0.96 - tall[i] * 0.6), top);
                path.quadTo(QPointF(from[i] + 0.1, 0.96 - tall[i] * 0.55), base + QPointF(0.085, 0));
                p.drawPath(path);
            }
        });
    }

    QImage petal()
    {
        return drawn([](QPainter &p) {
            QPainterPath path(QPointF(0, 0.92));
            path.cubicTo(-0.75, 0.25, -0.72, -0.85, -0.14, -0.86);
            path.quadTo(-0.04, -0.86, 0, -0.7);
            path.quadTo(0.04, -0.86, 0.14, -0.86);
            path.cubicTo(0.72, -0.85, 0.75, 0.25, 0, 0.92);
            QLinearGradient shade(0, 0.9, 0, -0.9);
            shade.setColorAt(0, QColor(150, 150, 150));
            shade.setColorAt(1, Qt::white);
            p.setBrush(shade);
            p.drawPath(path);
        });
    }

    QImage flower()
    {
        return drawn([](QPainter &p) {
            for (int i = 0; i < 5; ++i) {
                p.save();
                p.rotate(i * 72);
                p.drawEllipse(QPointF(0, -0.53), 0.31, 0.42);
                p.restore();
            }
            p.setBrush(Qt::black);
            p.drawEllipse(QPointF(0, 0), 0.2, 0.2);
            p.setBrush(QColor(190, 190, 190));
            p.drawEllipse(QPointF(0, 0), 0.13, 0.13);
        });
    }

    QImage star()
    {
        return drawn([](QPainter &p) {
            QPolygonF s;
            for (int i = 0; i < 10; ++i) {
                const double r = i & 1 ? 0.42 : 0.94, a = -kTwoPi / 4 + i * kTwoPi / 10;
                s << QPointF(std::cos(a) * r, std::sin(a) * r);
            }
            p.drawPolygon(s);
        });
    }

    QImage sparkle()
    {
        return drawn([](QPainter &p) {
            QPainterPath path(QPointF(0, -0.96));
            path.quadTo(0.07, -0.07, 0.96, 0);
            path.quadTo(0.07, 0.07, 0, 0.96);
            path.quadTo(-0.07, 0.07, -0.96, 0);
            path.quadTo(-0.07, -0.07, 0, -0.96);
            p.drawPath(path);
            QRadialGradient glow(0, 0, 0.45);
            glow.setColorAt(0, QColor(255, 255, 255, 255));
            glow.setColorAt(1, QColor(255, 255, 255, 0));
            p.setBrush(glow);
            p.drawEllipse(QPointF(0, 0), 0.45, 0.45);
        });
    }

    QImage drop()
    {
        return drawn([](QPainter &p) {
            QPainterPath path(QPointF(0, -0.96));
            path.cubicTo(0.06, -0.5, 0.3, 0.2, 0.3, 0.6);
            path.cubicTo(0.3, 1.02, -0.3, 1.02, -0.3, 0.6);
            path.cubicTo(-0.3, 0.2, -0.06, -0.5, 0, -0.96);
            QLinearGradient fade(0, -0.96, 0, 0.6);
            fade.setColorAt(0, QColor(40, 40, 40));
            fade.setColorAt(1, Qt::white);
            p.setBrush(fade);
            p.drawPath(path);
        });
    }

    // Many soft round puffs in one: a piece of cloud or smoke.
    QImage puff(int seed, double softness, double grain)
    {
        struct Ball {
            double x, y, r;
        };
        QVector<Ball> balls { { 0, 0.08, 0.5 } };
        for (int i = 0; i < 11; ++i) {
            const double a = chance(i, 1, seed) * kTwoPi, d = 0.22 + 0.32 * chance(i, 2, seed);
            balls.push_back({ std::cos(a) * d, std::sin(a) * d * 0.75, 0.22 + 0.16 * chance(i, 3, seed) });
        }
        return computed(kSide, [&](int x, int y) {
            const double dx = (x + 0.5) / kSide * 2 - 1, dy = (y + 0.5) / kSide * 2 - 1;
            double v = 0;
            for (const Ball &b : balls)
                v = std::max(v, std::clamp((b.r - std::hypot(dx - b.x, dy - b.y)) / (b.r * softness), 0.0, 1.0));
            if (grain > 0)
                v *= 1.0 - grain * noise(x / 18.0, y / 18.0, 64, seed + 5)
                    - grain * 0.5 * noise(x / 7.0, y / 7.0, 64, seed + 6);
            return v;
        });
    }

    QImage rock()
    {
        return drawn([](QPainter &p) {
            const double outline[][2] = { { -0.9, 0.35 }, { -0.62, -0.3 }, { -0.15, -0.72 },
                { 0.42, -0.55 }, { 0.88, -0.02 }, { 0.72, 0.5 }, { 0.05, 0.66 }, { -0.55, 0.62 } };
            QPolygonF all;
            for (const auto &pt : outline)
                all << QPointF(pt[0], pt[1]);
            p.setBrush(QColor(150, 150, 150));
            p.drawPolygon(all);
            p.setBrush(QColor(95, 95, 95)); // The shaded side
            p.drawPolygon(QPolygonF { { -0.15, -0.05 }, { 0.42, -0.55 }, { 0.88, -0.02 }, { 0.72, 0.5 },
                { 0.05, 0.66 } });
            p.setBrush(Qt::NoBrush);
            p.setPen(stroke(0.07));
            p.drawPolygon(all);
            p.setPen(stroke(0.045));
            p.drawPolyline(QPolygonF { { -0.15, -0.72 }, { -0.15, -0.05 }, { 0.05, 0.66 } });
            p.drawPolyline(QPolygonF { { -0.15, -0.05 }, { -0.62, -0.3 } });
        });
    }

    // A few long thin hairs side by side.
    QImage strands()
    {
        return drawn([](QPainter &p) {
            for (int i = 0; i < 13; ++i) {
                const double x = -0.85 + i * 0.14 + 0.07 * chance(i, 1, 17);
                p.setBrush(QColor::fromHsv(0, 0, 120 + int(chance(i, 2, 17) * 135)));
                p.drawEllipse(QPointF(x, 0.25 * (chance(i, 3, 17) - 0.5)),
                    0.02 + 0.025 * chance(i, 4, 17), 0.5 + 0.35 * chance(i, 5, 17));
            }
        });
    }

    QImage hatch()
    {
        return drawn([](QPainter &p) {
            p.setBrush(Qt::NoBrush);
            for (int i = 0; i < 5; ++i) {
                p.setPen(stroke(0.07, 255 - int(chance(i, 1, 19) * 70)));
                const double x = -0.6 + i * 0.3;
                p.drawLine(QPointF(x + 0.28, -0.62 - 0.2 * chance(i, 2, 19)),
                    QPointF(x - 0.28, 0.62 + 0.2 * chance(i, 3, 19)));
            }
        });
    }

    // A long thin line, thin at both ends: speed lines and rain.
    QImage streak()
    {
        return drawn([](QPainter &p) {
            QPainterPath path(QPointF(-0.98, 0));
            path.quadTo(0.25, -0.07, 0.98, 0);
            path.quadTo(0.25, 0.07, -0.98, 0);
            p.drawPath(path);
        });
    }

    QImage splash()
    {
        return drawn([](QPainter &p) {
            QPolygonF blot;
            for (int i = 0; i < 40; ++i) {
                const double a = i * kTwoPi / 40;
                const double r = 0.28 + 0.2 * std::pow(chance(i, 1, 23), 2.0) + (i % 5 == 0 ? 0.1 : 0.0);
                blot << QPointF(std::cos(a) * r, std::sin(a) * r);
            }
            p.drawPolygon(blot);
            for (int i = 0; i < 34; ++i) {
                const double a = chance(i, 2, 23) * kTwoPi, r = 0.52 + 0.4 * chance(i, 3, 23);
                const double d = 0.015 + 0.07 * (1.0 - r) * (0.4 + chance(i, 4, 23)) + 0.01;
                p.drawEllipse(QPointF(std::cos(a) * r, std::sin(a) * r), d, d);
            }
        });
    }

    QImage leafCluster()
    {
        const QImage one = leaf();
        return drawn([&one](QPainter &p) {
            for (int i = 0; i < 9; ++i) {
                p.save();
                const double a = chance(i, 1, 29) * kTwoPi, d = 0.55 * std::sqrt(chance(i, 2, 29));
                p.translate(std::cos(a) * d, std::sin(a) * d);
                p.rotate(chance(i, 3, 29) * 360);
                const double s = 0.26 + 0.16 * chance(i, 4, 29);
                // Lighten: overlapping leaves keep their outline.
                p.setCompositionMode(QPainter::CompositionMode_Lighten);
                p.drawImage(QRectF(-s, -s, 2 * s, 2 * s), one);
                p.restore();
            }
        });
    }

    QImage disc()
    {
        return drawn([](QPainter &p) { p.drawEllipse(QPointF(0, 0), 0.94, 0.94); });
    }

    // ---- grains ------------------------------------------------------------

    constexpr int kGrain = 256;

    QImage paper()
    {
        return computed(kGrain, [](int x, int y) {
            double v = 0, amp = 1, total = 0;
            for (int o = 0; o < 4; ++o) {
                const int period = 32 << o;
                const double f = double(period) / kGrain;
                v += amp * noise(x * f, y * f, period, 40 + o);
                total += amp;
                amp *= 0.55;
            }
            return (v / total - 0.25) / 0.5;
        });
    }

    QImage weave()
    {
        return computed(kGrain, [](int x, int y) {
            const int thread = 8;
            const double u = std::sin(x * kTwoPi / thread) * 0.5 + 0.5;
            const double v = std::sin(y * kTwoPi / thread) * 0.5 + 0.5;
            const bool over = ((x / thread + y / thread) & 1) != 0;
            double h = over ? 0.5 + 0.5 * u * (0.6 + 0.4 * v) : 0.5 + 0.5 * v * (0.6 + 0.4 * u);
            h = h * 0.8 + chance(x, y, 43) * 0.2;
            return (h - 0.3) / 0.6;
        });
    }

    QImage speckle()
    {
        return computed(kGrain, [](int x, int y) {
            const double v = chance(x, y, 47) * 0.6 + noise(x / 4.0, y / 4.0, 64, 49) * 0.4;
            return (v - 0.3) / 0.4;
        });
    }

    QImage wood()
    {
        return computed(kGrain, [](int x, int y) {
            const double bend = noise(x / 64.0, y / 32.0, 4, 53) * 3.0 + noise(x / 16.0, y / 16.0, 16, 55) * 0.5;
            const double ring = std::sin((y / double(kGrain) * 14 + bend) * kTwoPi);
            return 0.62 + 0.38 * ring - 0.25 * noise(x / 2.0, y / 8.0, 128, 57) + 0.12;
        });
    }

    // Round dots in a 45 degree grid: screen tone.
    QImage toneDots()
    {
        return computed(kGrain, [](int x, int y) {
            constexpr double cell = 16.0;
            auto distance = [&](double ox, double oy) {
                const double dx = std::fmod(x + 0.5 + ox, cell) - cell / 2;
                const double dy = std::fmod(y + 0.5 + oy, cell) - cell / 2;
                return std::hypot(dx, dy);
            };
            return 4.4 - std::min(distance(0, 0), distance(cell / 2, cell / 2)) + 0.5;
        });
    }

    QImage fabric()
    {
        return computed(kGrain, [](int x, int y) {
            const double warp = noise(x / 2.0, y / 32.0, 128, 59), weft = noise(x / 32.0, y / 2.0, 128, 61);
            const bool up = ((x / 4 + y / 4) & 1) != 0;
            return ((up ? warp : weft) - 0.2) / 0.6 * 0.8 + 0.2;
        });
    }

    QString tr(const char *text) { return QCoreApplication::translate("wp::Brush", text); }

    QImage find(const QVector<BrushPicture> &all, const QString &id)
    {
        for (const BrushPicture &p : all)
            if (p.id == id)
                return p.image;
        return {};
    }

} // namespace

const QVector<BrushPicture> &brushShapes()
{
    static const QVector<BrushPicture> shapes = [] {
        auto add = [](QVector<BrushPicture> &to, const char *id, const char *name, const QImage &img) {
            to.push_back({ QString::fromLatin1(id), tr(name), img });
        };
        QVector<BrushPicture> s;
        add(s, "soft", QT_TRANSLATE_NOOP("wp::Brush", "Soft round"), softRound(0.0));
        add(s, "hard", QT_TRANSLATE_NOOP("wp::Brush", "Hard round"), disc());
        add(s, "chalk", QT_TRANSLATE_NOOP("wp::Brush", "Chalk"), chalk());
        add(s, "bristle", QT_TRANSLATE_NOOP("wp::Brush", "Bristles"), bristles());
        add(s, "leaf", QT_TRANSLATE_NOOP("wp::Brush", "Leaf"), leaf());
        add(s, "maple", QT_TRANSLATE_NOOP("wp::Brush", "Maple leaf"), mapleLeaf());
        add(s, "leaves", QT_TRANSLATE_NOOP("wp::Brush", "Leaf cluster"), leafCluster());
        add(s, "needles", QT_TRANSLATE_NOOP("wp::Brush", "Needle twig"), needleTwig());
        add(s, "grass", QT_TRANSLATE_NOOP("wp::Brush", "Grass blades"), grassBlade());
        add(s, "petal", QT_TRANSLATE_NOOP("wp::Brush", "Petal"), petal());
        add(s, "flower", QT_TRANSLATE_NOOP("wp::Brush", "Blossom"), flower());
        add(s, "star", QT_TRANSLATE_NOOP("wp::Brush", "Star"), star());
        add(s, "sparkle", QT_TRANSLATE_NOOP("wp::Brush", "Sparkle"), sparkle());
        add(s, "drop", QT_TRANSLATE_NOOP("wp::Brush", "Drop"), drop());
        add(s, "cloud", QT_TRANSLATE_NOOP("wp::Brush", "Cloud puff"), puff(31, 0.4, 0.15));
        add(s, "smoke", QT_TRANSLATE_NOOP("wp::Brush", "Smoke"), puff(37, 0.9, 0.55));
        add(s, "rock", QT_TRANSLATE_NOOP("wp::Brush", "Rock"), rock());
        add(s, "strands", QT_TRANSLATE_NOOP("wp::Brush", "Strands"), strands());
        add(s, "hatch", QT_TRANSLATE_NOOP("wp::Brush", "Hatching"), hatch());
        add(s, "streak", QT_TRANSLATE_NOOP("wp::Brush", "Streak"), streak());
        add(s, "splash", QT_TRANSLATE_NOOP("wp::Brush", "Splash"), splash());
        return s;
    }();
    return shapes;
}

const QVector<BrushPicture> &brushGrains()
{
    static const QVector<BrushPicture> grains = [] {
        auto add = [](QVector<BrushPicture> &to, const char *id, const char *name, const QImage &img) {
            to.push_back({ QString::fromLatin1(id), tr(name), img });
        };
        QVector<BrushPicture> g;
        add(g, "paper", QT_TRANSLATE_NOOP("wp::Brush", "Paper"), paper());
        add(g, "canvas", QT_TRANSLATE_NOOP("wp::Brush", "Canvas"), weave());
        add(g, "noise", QT_TRANSLATE_NOOP("wp::Brush", "Noise"), speckle());
        add(g, "wood", QT_TRANSLATE_NOOP("wp::Brush", "Wood"), wood());
        add(g, "dots", QT_TRANSLATE_NOOP("wp::Brush", "Tone dots"), toneDots());
        add(g, "fabric", QT_TRANSLATE_NOOP("wp::Brush", "Fabric"), fabric());
        return g;
    }();
    return grains;
}

QImage brushShape(const QString &id) { return find(brushShapes(), id); }
QImage brushGrain(const QString &id) { return find(brushGrains(), id); }

QImage shapeFromImage(const QImage &picture)
{
    if (picture.isNull())
        return {};
    QImage img = picture;
    if (img.width() > 1024 || img.height() > 1024)
        img = img.scaled(1024, 1024, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    const QImage argb = img.convertToFormat(QImage::Format_ARGB32);
    // The alpha channel is the shape only when some pixel is not opaque.
    bool alpha = false;
    if (img.hasAlphaChannel())
        for (int y = 0; y < argb.height() && !alpha; ++y) {
            const auto *in = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
            for (int x = 0; x < argb.width() && !alpha; ++x)
                alpha = qAlpha(in[x]) < 255;
        }
    QImage out(argb.size(), QImage::Format_Grayscale8);
    for (int y = 0; y < argb.height(); ++y) {
        const auto *in = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        uchar *to = out.scanLine(y);
        for (int x = 0; x < argb.width(); ++x)
            to[x] = uchar(alpha ? qAlpha(in[x]) : 255 - qGray(in[x]));
    }
    return out;
}

QImage seamlessGrain(const QImage &grain)
{
    if (grain.isNull() || grain.width() < 2 || grain.height() < 2)
        return grain;
    const QImage src = grain.convertToFormat(QImage::Format_Grayscale8);
    const int w = src.width(), h = src.height();
    QImage out(w, h, QImage::Format_Grayscale8);
    for (int y = 0; y < h; ++y) {
        const uchar *line = src.constScanLine(y);
        const uchar *moved = src.constScanLine((y + h / 2) % h);
        uchar *to = out.scanLine(y);
        for (int x = 0; x < w; ++x) {
            // 1 in the middle, 0 at the edges, where the moved copy (which has
            // no seam there) takes over.
            const double keep = std::min(1.0, 2.0 * std::min({ x + 0.5, w - x - 0.5 }) / (w * 0.5))
                * std::min(1.0, 2.0 * std::min({ y + 0.5, h - y - 0.5 }) / (h * 0.5));
            to[x] = uchar(line[x] * keep + moved[(x + w / 2) % w] * (1.0 - keep) + 0.5);
        }
    }
    return out;
}

} // namespace wp
