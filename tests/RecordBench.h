// A synthetic recording of the size artists really make, for measurements:
// 800 x 3200, 4800 frames, 10 layers, 300 drawings with 213,000 paths, and a
// journal of many steps of which every twentieth draws a stroke. Deterministic,
// nothing in it is anyone's artwork.
#pragma once

#include "agent/Ids.h"
#include "agent/Store.h"
#include "agent/Wpl.h"
#include "core/Document.h"
#include "core/Scene.h"

#include <cmath>
#include <vector>

namespace wptest {

inline std::unique_ptr<wp::Scene> benchScene(int drawingsPerLayer = 30, int paths = 710)
{
    using namespace wp;
    auto scene = Scene::createDefault();
    scene->width = 800;
    scene->height = 3200;
    while (!scene->root->children.empty())
        scene->root->takeChild(0);
    scene->setFrameCount(4800);
    const ColorId ink = scene->palettes.palettes.first().swatches.first().id;
    for (int n = 0; n < 10; ++n) {
        auto layer = std::make_unique<Layer>(LayerType::Drawing, QStringLiteral("L%1").arg(n));
        layer->uid = newUid();
        layer->artMode.fill(ArtMode::Vector);
        layer->exposure.resize(4800);
        for (int d = 0; d < drawingsPerLayer; ++d) {
            Drawing drawing;
            drawing.name = QString::number(d + 1);
            for (int s = 0; s < paths; ++s) {
                VectorStroke v;
                v.uid = newUid();
                v.color = ink;
                v.width = 3;
                const int x = (s * 37 + d * 11 + n * 53) % 700 - 350;
                const int y = (s * 101 + d * 7) % 3000 - 1500;
                for (int i = 0; i < 8; ++i)
                    v.points.append({ QPointF(x + i * 6, y + (i * i * 3 + s) % 29), 0.7f });
                drawing.layer(ArtLayer::Line).strokes.append(v);
            }
            layer->drawings[drawing.name] = drawing;
        }
        for (int f = 0; f < 4800; ++f)
            layer->exposure[f] = QString::number(f / (4800 / drawingsPerLayer) + 1);
        scene->root->addChild(std::move(layer));
    }
    return scene;
}

// Records `steps` steps into `path`. Returns the number of steps stored.
inline int recordBench(const QString &path, wp::Document &doc, int steps, int every = 20)
{
    using namespace wp;
    using namespace wp::agent;
    Store store(path, true);
    std::vector<std::function<void()>> jobs;
    const auto drain = [&jobs] {
        for (auto &job : jobs)
            job();
        jobs.clear();
    };
    Journal journal(
        { &doc }, [&](const Step &s) { return store.append(s, s.picture.get(), "line"); },
        [&](std::function<void()> job) {
            jobs.push_back(std::move(job));
            if (jobs.size() >= 400)
                drain();
        });
    QVector<Uid> layers;
    for (const auto &l : doc.scene().root->children)
        layers << l->uid;
    for (int n = 0; journal.good() && store.count() + int(jobs.size()) < steps - 1; ++n) {
        if (n % every == every - 1) {
            const int k = n / every;
            const auto reply = draw(doc,
                QStringLiteral("ly %1\nfr %2\nheld\nP %3 %4 %5 %6")
                    .arg(ids::layer(doc, layers[k / 40 % layers.size()]).mid(1))
                    .arg(k / 400 % 30 * 160 + 1)
                    .arg(k % 900)
                    .arg(k * 7 % 900)
                    .arg(k % 900 + 60)
                    .arg(k * 7 % 900 + 40));
            if (reply.error) {
                qWarning("bench: %s", qPrintable(reply.text));
                return -1;
            }
        } else {
            journal.note(QStringLiteral("view %1 %2 1 0 0").arg(n % 500).arg(n % 300));
        }
    }
    journal.checkpoint(QStringLiteral("end"));
    drain();
    store.flush();
    return journal.good() ? store.count() : -1;
}

} // namespace wptest
