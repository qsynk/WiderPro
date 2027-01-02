#include "panels/library/BuiltinSymbols.h"

#include "core/Palette.h"

#include <QCoreApplication>
#include <QPainterPath>
#include <QRandomGenerator>

#include <cmath>
#include <functional>

namespace wp::builtinsymbols {

namespace {

    constexpr Uid kFirstId = 0x57504C4942000001ULL; // The same in every project

    const std::pair<const char *, const char *> kSymbols[] = { { "blink", QT_TRANSLATE_NOOP("wp::Library", "Blink") },
        { "mouths", QT_TRANSLATE_NOOP("wp::Library", "Mouth shapes") },
        { "dust", QT_TRANSLATE_NOOP("wp::Library", "Walk-in dust") },
        { "speed", QT_TRANSLATE_NOOP("wp::Library", "Speed lines") },
        { "rain", QT_TRANSLATE_NOOP("wp::Library", "Rain") },
        { "sparkle", QT_TRANSLATE_NOOP("wp::Library", "Sparkle") },
        { "leaves", QT_TRANSLATE_NOOP("wp::Library", "Leaf fall") } };

    void fill(Drawing &d, const QPainterPath &path, const QColor &colour)
    {
        FillRegion f;
        f.uid = newUid();
        f.path = path;
        f.color = freeColor(colour);
        d.layer(ArtLayer::Colour).fills << f;
    }

    void line(Drawing &d, const QVector<QPointF> &points, double width, const QColor &colour,
        bool closed = false, float opacity = 1.0f)
    {
        VectorStroke s;
        s.uid = newUid();
        s.color = freeColor(colour);
        s.width = float(width);
        s.minWidth = float(width * 0.2);
        s.closed = closed;
        s.opacity = opacity;
        for (int i = 0; i < points.size(); ++i) {
            StrokePoint p;
            p.pos = points[i];
            // Open lines thin out towards their ends.
            const double t = points.size() < 3 ? 1.0 : double(i) / (points.size() - 1);
            p.pressure = closed || points.size() < 3 ? 1.0f : float(0.25 + 0.75 * std::sin(t * 3.14159265));
            s.points << p;
        }
        d.layer(ArtLayer::Line).strokes << s;
    }

    QPainterPath ellipse(double x, double y, double rx, double ry)
    {
        QPainterPath path;
        path.addEllipse(QPointF(x, y), rx, ry);
        return path;
    }

    // One layer whose drawing `i` is made by `draw` and held for `holds[i]` frames.
    std::unique_ptr<Layer> cels(const QString &name, const QVector<int> &holds,
        const std::function<void(Drawing &, int)> &draw)
    {
        auto l = std::make_unique<Layer>(LayerType::Drawing, name);
        l->uid = newUid();
        l->artMode.fill(ArtMode::Vector);
        for (int i = 0; i < holds.size(); ++i) {
            Drawing d;
            d.name = QString::number(i + 1);
            draw(d, i);
            l->drawings[d.name] = d;
            for (int f = 0; f < holds[i]; ++f)
                l->exposure << d.name;
        }
        return l;
    }

    const QColor kInk(30, 28, 32);

} // namespace

QStringList ids()
{
    QStringList out;
    for (const auto &[id, name] : kSymbols)
        out << QLatin1String(id);
    return out;
}

QString title(const QString &id)
{
    for (const auto &[key, name] : kSymbols)
        if (id == QLatin1String(key))
            return QCoreApplication::translate("wp::Library", name);
    return {};
}

std::unique_ptr<Scene> make(const QString &id)
{
    const int which = int(ids().indexOf(id));
    if (which < 0)
        return nullptr;
    auto scene = std::make_unique<Scene>();
    scene->symbol = true;
    scene->symbolId = kFirstId + Uid(which);
    scene->timelineName = title(id);
    scene->width = 960;
    scene->height = 540;
    QRandomGenerator random(quint32(20 + which)); // The same drawing every time
    const auto between = [&random](double a, double b) { return a + random.generateDouble() * (b - a); };
    std::unique_ptr<Layer> layer;

    if (id == QLatin1String("blink")) {
        // Open for a long while, then shut and open again.
        const double open[] = { 1.0, 0.45, 0.05, 0.55 };
        layer = cels(scene->timelineName, { 40, 2, 3, 2 }, [&](Drawing &d, int i) {
            for (const double x : { -60.0, 60.0 }) {
                const double h = 30 * open[i];
                if (h > 3) {
                    fill(d, ellipse(x, 0, 34, h), Qt::white);
                    fill(d, ellipse(x, 2 * open[i], 13, std::min(h * 0.8, 17.0)), kInk);
                }
                line(d, { { x - 38, 0 }, { x - 20, -h }, { x, -h - 4 }, { x + 20, -h }, { x + 38, 0 } }, 7, kInk);
                if (h > 3)
                    line(d, { { x - 26, h }, { x, h + 3 }, { x + 26, h } }, 3, kInk);
            }
        });
    } else if (id == QLatin1String("mouths")) {
        struct Mouth {
            const char *name;
            double w, top, bottom;
            bool teeth, tongue;
        };
        const Mouth mouths[] = { { "closed", 46, 0, 1, false, false }, { "small", 24, -8, 12, false, false },
            { "open", 40, -14, 30, false, true }, { "wide", 58, -6, 22, false, true },
            { "round", 20, -24, 26, false, false }, { "teeth", 50, -14, 16, true, false } };
        layer = cels(scene->timelineName, { 1, 1, 1, 1, 1, 1 }, [&](Drawing &d, int i) {
            const Mouth &m = mouths[i];
            if (m.bottom - m.top < 4) {
                line(d, { { -m.w, -2 }, { -m.w / 2, 3 }, { 0, 4 }, { m.w / 2, 3 }, { m.w, -2 } }, 6, kInk);
                return;
            }
            QPainterPath shape;
            shape.moveTo(-m.w, 0);
            shape.cubicTo(-m.w * 0.6, m.top * 1.3, m.w * 0.6, m.top * 1.3, m.w, 0);
            shape.cubicTo(m.w * 0.6, m.bottom * 1.3, -m.w * 0.6, m.bottom * 1.3, -m.w, 0);
            fill(d, shape, QColor(104, 38, 44));
            if (m.tongue)
                fill(d, shape.intersected(ellipse(0, m.bottom, m.w * 0.55, m.bottom * 0.5)), QColor(224, 110, 112));
            if (m.teeth) {
                QPainterPath row;
                row.addRect(-m.w, m.top, 2 * m.w, -m.top + 2);
                fill(d, shape.intersected(row), Qt::white);
                line(d, { { -m.w + 8, 2 }, { m.w - 8, 2 } }, 3, kInk);
            }
            QVector<QPointF> rim;
            for (int k = 0; k < 40; ++k)
                rim << shape.pointAtPercent(k / 40.0);
            line(d, rim, 5, kInk, true);
        });
        for (int i = 0; i < 6; ++i)
            layer->cellNotes[i] = QLatin1String(mouths[i].name);
    } else if (id == QLatin1String("dust")) {
        // Puffs that roll out from the feet, grow and thin out.
        layer = cels(scene->timelineName, { 2, 2, 2, 2, 2, 2 }, [&](Drawing &d, int i) {
            const double t = (i + 1) / 6.0;
            for (int side : { -1, 1 })
                for (int k = 0; k < 3; ++k) {
                    const double x = side * (30 + k * 34) * (0.4 + t), y = -14 - k * 9 * t - 20 * t * t;
                    const double r = (30 - k * 6) * (0.5 + t) * (1.0 - std::max(0.0, t - 0.6));
                    fill(d, ellipse(x, y, r, r * 0.8), QColor(205, 190, 165, int(230 * (1.05 - t))));
                }
        });
    } else if (id == QLatin1String("speed")) {
        layer = cels(scene->timelineName, { 2, 2, 2 }, [&](Drawing &d, int) {
            for (int k = 0; k < 26; ++k) {
                const double y = between(-200, 200), x = between(-420, 120), length = between(140, 380);
                line(d, { { x, y }, { x + length / 2, y }, { x + length, y } }, between(2, 7), kInk);
            }
        });
    } else if (id == QLatin1String("rain")) {
        // Drops that travel one spacing per loop, so that it goes round.
        QVector<QPointF> drops;
        for (int k = 0; k < 70; ++k)
            drops << QPointF(between(-440, 440), between(0, 180));
        layer = cels(scene->timelineName, { 2, 2, 2, 2 }, [&](Drawing &d, int i) {
            for (const QPointF &drop : std::as_const(drops))
                for (int row = -2; row < 2; ++row) {
                    const double y = drop.y() + row * 180 + i * 45;
                    if (y < -270 || y > 230)
                        continue;
                    const double x = drop.x() - y * 0.18;
                    line(d, { { x, y }, { x - 7, y + 38 } }, 3, QColor(120, 150, 200));
                }
        });
    } else if (id == QLatin1String("sparkle")) {
        layer = cels(scene->timelineName, { 3, 3, 3, 3, 3, 3 }, [&](Drawing &d, int i) {
            const QPointF at[] = { { 0, 0 }, { 70, -50 }, { -64, 44 } };
            for (int k = 0; k < 3; ++k) {
                const double t = std::fmod(i / 6.0 + k / 3.0, 1.0);
                const double r = (k ? 30 : 52) * std::sin(t * 3.14159265);
                if (r < 2)
                    continue;
                const QPointF c = at[k];
                QPainterPath star;
                star.moveTo(c + QPointF(0, -r));
                for (const QPointF &tip : { QPointF(r, 0), QPointF(0, r), QPointF(-r, 0), QPointF(0, -r) })
                    star.quadTo(c, c + tip);
                fill(d, star, QColor(255, 214, 64));
            }
        });
    } else { // Leaf fall: five leaves that swing down; one loop is one fall
        QVector<QPointF> starts;
        for (int k = 0; k < 7; ++k)
            starts << QPointF(between(-300, 300), k / 7.0);
        layer = cels(scene->timelineName, QVector<int>(24, 2), [&](Drawing &d, int i) {
            for (int k = 0; k < starts.size(); ++k) {
                const double t = std::fmod(starts[k].y() + i / 24.0, 1.0);
                const double swing = std::sin((t * 3 + k) * 6.2831853);
                const double x = starts[k].x() + swing * 45, y = -250 + t * 500;
                QTransform turn;
                turn.translate(x, y);
                turn.rotate(swing * 50 + k * 23);
                QPainterPath leaf;
                leaf.moveTo(-18, 0);
                leaf.quadTo(0, -14, 18, 0);
                leaf.quadTo(0, 14, -18, 0);
                fill(d, turn.map(leaf), k % 2 ? QColor(214, 122, 40) : QColor(178, 84, 36));
                line(d, { turn.map(QPointF(-22, 0)), turn.map(QPointF(12, 0)) }, 2, QColor(110, 60, 30));
            }
        });
    }
    scene->frameCount = int(layer->exposure.size());
    scene->root->addChild(std::move(layer));
    scene->root->stage = scene.get();
    return scene;
}

} // namespace wp::builtinsymbols
