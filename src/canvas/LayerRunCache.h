#pragma once

#include "core/Types.h"

#include <QHash>
#include <QImage>
#include <QVector>

#include <functional>

namespace wp {

class Document;
class Layer;

// Caches renders of runs of layers that look the same on every frame of the
// scene (held cels, backgrounds, book layers), so that changing frames,
// scrubbing and playback only rasterise the layers that change.
//
// A layer is cacheable when it changes cels at most kMaxCelChanges times
// in the cut, holding each for at least kMinHold frames (held backgrounds,
// book layers, a pose held for a long time),
// has no transform animation, Normal blend and no effect that changes over
// time. A run is a stretch of consecutive layers (back to front) that are all
// cacheable; the cels they show at the current frame are part of its key, so
// each stretch of frames over which none of them changes gets its own image. It is rendered once onto a transparent image and composited
// with "source over", which gives the same picture as drawing its layers
// one by one (up to rounding of 8-bit channels).
//
// Validity: a cached run is keyed by its layers, their change generations
// (and their parents'; see Document::layerGeneration) and the view, so a
// stale image can never be used.
class LayerRunCache {
public:
    struct Leaf {
        const Layer *layer = nullptr;
        bool cacheable = false;
        bool holdable = false; // Stable within one cel, even for short holds
        quint64 generation = 0; // Newest change of the layer or a parent
        size_t cel = 0; // Which cel the layer shows at the current frame
    };

    // The leaf layers of the scene, back to front, classified.
    QVector<Leaf> leaves(const Document &doc);

    // Call once per canvas render, before compose(): runs unused for a while
    // (old generations, other current layers) are dropped.
    void beginPass();

    // Renders [from, to) of `leaves` with `render`, which draws those leaves
    // over its image. Paints `target` (already holding what lies below) by
    // compositing cached runs and drawing the other leaves directly.
    // `viewKey` identifies everything else the rendering depends on (view
    // transform, size, light table...); a new key drops the cache.
    using RenderRange = std::function<void(QImage &image, int from, int to)>;
    void compose(QImage &target, const QVector<Leaf> &leaves, int from, int to,
        quint64 viewKey, const RenderRange &render);

    void clear();
    // Off: compose() draws everything directly (testing, debugging; also
    // WIDERPRO_NO_RUN_CACHE=1).
    static void setEnabled(bool enabled);
    static bool isEnabled();
    qsizetype cachedRuns() const { return m_runs.size(); }
    qsizetype cachedBytes() const;

    // Runs shorter than this are drawn directly: a blit costs about as much
    // as rasterising a few layers.
    static constexpr int kMinRun = 4;
    // Layers that change cels more often than this, or hold a cel for fewer
    // frames than kMinHold, are drawn every frame.
    static constexpr int kMaxCelChanges = 2;
    static constexpr int kMinHold = 12;
    // Memory for cached runs (all views of one canvas): a thirtieth of the
    // computer's, at most 512 MB.
    static qsizetype budgetBytes();

private:
    struct Classified {
        quint64 generation = 0;
        int frameCount = 0;
        bool cacheable = false;
        bool holdable = false; // Stable within one cel, even for short holds
    };
    struct Run {
        QImage image;
        QRect painted; // Device pixels holding anything; only these are blitted
        quint64 lastUse = 0;
    };

    const Run *run(const QVector<Leaf> &leaves, int from, int to, const QImage &target,
        const RenderRange &render);

    QHash<Uid, Classified> m_classes;
    QHash<quint64, Run> m_runs;
    quint64 m_viewKey = 0;
    quint64 m_useCounter = 0;
};

} // namespace wp
