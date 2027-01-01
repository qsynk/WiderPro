#pragma once

// A deterministic project as large as a long hand-drawn cut, made from
// scratch, for measuring how saving and opening behave.

#include "core/Scene.h"

#include <QFile>
#include <QRandomGenerator>

#include <cmath>
#include <memory>

namespace wptest {

struct LargeSpec {
    int layers = 10;
    int drawingsPerLayer = 300;
    int paths = 214000; // Strokes and fills together
    int points = 24; // Per stroke
    int frames = 4800;
    int width = 800;
    int height = 3200;
};

inline std::unique_ptr<wp::Scene> largeProject(const LargeSpec &spec = {})
{
    using namespace wp;
    auto scene = Scene::createDefault();
    delete scene->root->takeChild(0).release();
    scene->width = spec.width;
    scene->height = spec.height;
    scene->frameCount = spec.frames;
    QRandomGenerator random(20270101);
    const ColorId ink = scene->palettes.palettes.first().swatches.first().id;
    const int total = spec.layers * spec.drawingsPerLayer;
    int made = 0, drawingIndex = 0;
    for (int n = 0; n < spec.layers; ++n) {
        auto layer = std::make_unique<Layer>(
            LayerType::Drawing, QStringLiteral("Layer %1").arg(n + 1));
        layer->artMode = { ArtMode::Vector, ArtMode::Vector, ArtMode::Vector, ArtMode::Vector };
        layer->exposure.resize(spec.frames);
        for (int c = 0; c < spec.drawingsPerLayer; ++c, ++drawingIndex) {
            Drawing d;
            d.name = QString::number(c + 1);
            const int share = int(qint64(spec.paths) * (drawingIndex + 1) / total) - made;
            made += share;
            for (int s = 0; s < share; ++s) {
                double x = random.bounded(spec.width) - spec.width / 2.0;
                double y = random.bounded(spec.height) - spec.height / 2.0;
                if (s % 12 == 11) {
                    FillRegion fill;
                    fill.uid = newUid();
                    fill.color = ink;
                    fill.path.moveTo(x, y);
                    for (int i = 0; i < 6; ++i)
                        fill.path.cubicTo(x + random.bounded(40.0), y + random.bounded(40.0),
                            x + random.bounded(40.0), y + random.bounded(40.0),
                            x + random.bounded(40.0), y + random.bounded(40.0));
                    d.layer(ArtLayer::Colour).fills.append(fill);
                    continue;
                }
                VectorStroke stroke;
                stroke.uid = newUid();
                stroke.color = ink;
                stroke.width = 3;
                double angle = random.bounded(6.28);
                for (int i = 0; i < spec.points; ++i) {
                    angle += random.bounded(0.6) - 0.3;
                    x += 5 * std::cos(angle);
                    y += 5 * std::sin(angle);
                    stroke.points.append(
                        { QPointF(x, y), float(0.3 + random.bounded(0.7)), 0.f, 0.f });
                }
                d.layer(ArtLayer::Line).strokes.append(stroke);
            }
            const int from = int(qint64(c) * spec.frames / spec.drawingsPerLayer);
            const int to = int(qint64(c + 1) * spec.frames / spec.drawingsPerLayer);
            for (int f = from; f < to; ++f)
                layer->exposure[f] = d.name;
            layer->drawings.emplace(d.name, std::move(d));
        }
        scene->root->addChild(std::move(layer));
    }
    return scene;
}

// A value of /proc/self/status in MB (Linux), or 0.
inline double procMb(const char *key)
{
    QFile f(QStringLiteral("/proc/self/status"));
    if (!f.open(QIODevice::ReadOnly))
        return 0;
    for (const QByteArray &line : f.readAll().split('\n'))
        if (line.startsWith(key))
            return line.mid(int(qstrlen(key)) + 1).trimmed().split(' ').first().toDouble() / 1024;
    return 0;
}

inline void resetPeakMemory()
{
    QFile f(QStringLiteral("/proc/self/clear_refs"));
    if (f.open(QIODevice::WriteOnly))
        f.write("5");
}

} // namespace wptest
