#pragma once

// Calculates a scene's node graph (docs/NODES.md).

#include "render/Renderer.h"

#include <QHash>
#include <QImage>
#include <QMutex>

#include <optional>

namespace wp::nodes {

// Pictures of nodes and layers, by everything they are made of: what changed
// has another key, so nothing here is ever out of date. The least recently
// used leave first when the budget is full.
class Cache {
public:
    struct Entry {
        QImage image;
        QRect painted; // Device pixels holding anything
    };

    explicit Cache(qsizetype budget = 0) : m_budget(budget) { }
    void setBudget(qsizetype bytes);
    qsizetype bytes() const;
    void clear();
    bool find(quint64 key, Entry &out);
    void put(quint64 key, const Entry &entry);

    // How often a picture was found, and had to be made.
    qint64 hits() const { return m_hits; }
    qint64 misses() const { return m_misses; }
    void resetCounts() { m_hits = m_misses = 0; }

private:
    void trim();

    struct Held {
        Entry entry;
        quint64 used = 0;
    };
    mutable QMutex m_mutex;
    QHash<quint64, Held> m_held;
    qsizetype m_budget = 0;
    qsizetype m_bytes = 0;
    quint64 m_clock = 0;
    qint64 m_hits = 0;
    qint64 m_misses = 0;
};

// True when the graph is what these options show: there is one, and no view
// that picks layers is on.
bool drawsThrough(const Scene &scene, const Renderer::Options &options);

// The main picture, laid onto what the painter holds; the painter's transform
// maps the stage to the device. With options.viewNode that node's picture.
void render(QPainter &p, const Scene &scene, int frame, const Renderer::Options &options);

// The picture of one node (or output) alone, on a transparent image.
QImage picture(const Scene &scene, int node, int frame, const QSize &size,
    const QTransform &stageToDevice, const Renderer::Options &options = {});
// The same seen through the camera, `scale` times the size of the frame.
QImage framePicture(const Scene &scene, int node, int frame, double scale,
    const Renderer::Options &options = {});

// How far (pixels) a changed part can show beyond itself; none: no part can be
// redrawn alone.
std::optional<double> spill(const Scene &scene, int frame, double stagePixels);

} // namespace wp::nodes
