#include "render/LayerBlend.h"
#include "canvas/LayerRunCache.h"
#include "core/Symbols.h"

#include "render/MachineMemory.h"
#include "core/Document.h"
#include "core/EffectParams.h"
#include "render/Effects.h"

#include <QPainter>

#include <algorithm>
#include <atomic>

namespace wp {

namespace {

    std::atomic<bool> &enabledFlag()
    {
        static std::atomic<bool> flag { qEnvironmentVariableIntValue("WIDERPRO_NO_RUN_CACHE")
            == 0 };
        return flag;
    }

    bool hasEnabledEffects(const Layer &l)
    {
        return l.tint.isValid()
            || std::any_of(l.effects.begin(), l.effects.end(),
                [](const LayerEffect &e) { return e.enabled; });
    }

    // Draws straight into its parent with "source over" and looks the same on
    // every frame (as far as the layer and its parents are concerned).
    bool plainAndStill(const Layer &l)
    {
        return !l.rig && directGroupBlend(l) && !hasEnabledEffects(l) && !l.transform.isAnimated()
            && !l.hasActiveMask() && l.transform.channel(Channel::PosZ).baseValue() == 0;
    }

    bool isCacheable(const Layer &leaf, int frameCount, bool &holdable)
    {
        // Parents first, even for hidden layers: the children of a group
        // that composites on its own (blend mode, effects) must all be drawn
        // in one go, so none of them may start or end a cached run.
        for (const Layer *p = leaf.parent; p; p = p->parent)
            if (!plainAndStill(*p))
                return false;
        if (!leaf.visible)
            return true; // Draws nothing
        // A matte effect makes the look depend on another layer, whose
        // changes do not touch this layer's generation: always drawn live.
        if (layerReadsOtherLayers(leaf))
            return false;
        // The layer's own effects apply to its own pixels before it is
        // composited, so a run holding it still equals drawing it directly,
        // as long as no effect changes with the frame.
        if ((leaf.type != LayerType::Drawing && leaf.type != LayerType::Instance) || leaf.blend != BlendMode::Normal
            || leaf.rig || leaf.transform.isAnimated()
            || leaf.transform.channel(Channel::PosZ).baseValue() != 0) // Moves with the camera
            return false;
        for (const LayerEffect &e : leaf.effects)
            if (e.enabled && effectChangesOverTime(e))
                return false;
        if (leaf.type == LayerType::Instance) {
            const Layer *root = &leaf;
            while (root->parent)
                root = root->parent;
            holdable = root->stage && symbols::isStill(*root->stage, leaf.instance);
            return holdable;
        }
        // A held cel can animate internally without changing its exposure.
        auto animated = [](const ArtContent &art) {
            return std::any_of(art.strokes.cbegin(), art.strokes.cend(),
                [](const VectorStroke &s) { return s.modifiers.animated(); });
        };
        for (const auto &[name, d] : leaf.drawings) {
            if (std::any_of(d.art.begin(), d.art.end(), animated))
                return false;
            for (const auto &[uid, art] : d.subArt)
                if (animated(art))
                    return false;
        }
        holdable = true;
        // Few cel changes over the cut, each cel held long enough that its
        // cached run is reused (each stretch gets its own cached image; a
        // one-frame blink would cost a whole run re-render twice).
        int changes = 0;
        int held = 1; // Length of the current stretch
        int shortest = frameCount;
        QString previous = leaf.drawingNameAt(leaf.sourceFrame(0));
        for (int f = 1; f < frameCount; ++f) {
            QString name = leaf.drawingNameAt(leaf.sourceFrame(f));
            if (name == previous) {
                ++held;
                continue;
            }
            if (++changes > LayerRunCache::kMaxCelChanges)
                return false;
            shortest = std::min(shortest, held);
            held = 1;
            previous = std::move(name);
        }
        shortest = std::min(shortest, held);
        return changes == 0 || shortest >= LayerRunCache::kMinHold;
    }

    // Unused runs are dropped after this many render passes.
    constexpr quint64 kMaxIdlePasses = 16;

    // Bounding box of the pixels with any alpha (premultiplied ARGB32).
    QRect paintedRect(const QImage &img)
    {
        int top = -1, bottom = -1, left = img.width(), right = -1;
        for (int y = 0; y < img.height(); ++y) {
            const auto *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
            int x0 = 0;
            while (x0 < img.width() && qAlpha(row[x0]) == 0)
                ++x0;
            if (x0 == img.width())
                continue;
            int x1 = img.width() - 1;
            while (qAlpha(row[x1]) == 0)
                --x1;
            if (top < 0)
                top = y;
            bottom = y;
            left = std::min(left, x0);
            right = std::max(right, x1);
        }
        return top < 0 ? QRect() : QRect(QPoint(left, top), QPoint(right, bottom));
    }

} // namespace

void LayerRunCache::setEnabled(bool enabled)
{
    enabledFlag() = enabled;
}

bool LayerRunCache::isEnabled()
{
    return enabledFlag();
}

QVector<LayerRunCache::Leaf> LayerRunCache::leaves(const Document &doc)
{
    const Scene &scene = doc.scene();
    QVector<Leaf> out;
    QHash<Uid, Classified> seen;
    seen.reserve(m_classes.size());
    // An adjustment layer applies to everything drawn before it in its parent
    // (and their descendants), so those layers must be drawn in one pass
    // with it: never cached. Worked out on every walk, not cached: showing
    // an adjustment layer does not change its siblings' generations.
    auto hasActiveAdjustment = [](const Layer &container) {
        for (const auto &c : container.children)
            if (c->visible && c->type == LayerType::Adjustment
                && std::any_of(c->effects.begin(), c->effects.end(),
                    [](const LayerEffect &e) { return e.enabled; }))
                return true;
        return false;
    };
    // Back to front: children are stored front to back.
    std::function<void(const Layer &, quint64, bool)> walk
        = [&](const Layer &parent, quint64 parentGen, bool underAdjustment) {
        for (auto it = parent.children.rbegin(); it != parent.children.rend(); ++it) {
            const Layer &l = **it;
            const quint64 gen = std::max(parentGen, doc.layerGeneration(l.uid));
            // A clip group (base and clipped layers) is drawn in one go, so
            // none of its layers, nor anything inside them, may be cached.
            // Like adjustments, worked out on every walk: clipping a layer
            // does not change its base's generation.
            const bool clipMember = l.clipToBelow || l.isClipBase();
            if (l.isContainer()) {
                walk(l, gen, underAdjustment || clipMember || hasActiveAdjustment(l) || isolatesChildBlends(l));
                continue;
            }
            Leaf leaf;
            leaf.layer = &l;
            leaf.generation = gen;
            leaf.cel = qHash(l.drawingNameAt(l.sourceFrame(doc.currentFrame())));
            const auto known = m_classes.constFind(l.uid);
            if (known != m_classes.cend() && known->generation == gen
                && known->frameCount == scene.frameCount) {
                leaf.cacheable = known->cacheable;
                leaf.holdable = known->holdable;
                seen.insert(l.uid, *known);
            } else {
                leaf.cacheable = isCacheable(l, scene.frameCount, leaf.holdable);
                seen.insert(l.uid, { gen, scene.frameCount, leaf.cacheable, leaf.holdable });
            }
            if (underAdjustment || clipMember)
                leaf.cacheable = leaf.holdable = false;
            out.push_back(leaf);
        }
    };
    if (scene.root)
        walk(*scene.root, doc.layerGeneration(scene.root->uid), hasActiveAdjustment(*scene.root));
    m_classes = std::move(seen); // Forget deleted layers
    return out;
}

void LayerRunCache::beginPass()
{
    ++m_useCounter;
    for (auto it = m_runs.begin(); it != m_runs.end();) {
        if (it->lastUse + kMaxIdlePasses < m_useCounter)
            it = m_runs.erase(it);
        else
            ++it;
    }
}

void LayerRunCache::compose(QImage &target, const QVector<Leaf> &leaves, int from, int to,
    quint64 viewKey, const RenderRange &render)
{
    from = std::max(from, 0);
    to = std::min(to, int(leaves.size()));
    if (from >= to)
        return;
    // Short of memory, what is held goes and nothing new is kept.
    const bool low = machine::isLow();
    if (low)
        m_runs.clear();
    if (!isEnabled() || low) {
        render(target, from, to);
        return;
    }
    if (viewKey != m_viewKey) {
        m_runs.clear();
        m_viewKey = viewKey;
    }

    // Length of the cacheable stretch starting at i.
    auto stretch = [&](int i) {
        int j = i;
        while (j < to && leaves[j].cacheable)
            ++j;
        return j - i;
    };

    int i = from;
    while (i < to) {
        const int n = stretch(i);
        if (n >= kMinRun) {
            if (const Run *r = run(leaves, i, i + n, target, render)) {
                if (!r->painted.isEmpty()) {
                    // Device pixels to device pixels, only where the run has any.
                    QPainter p(&target);
                    const qreal dpr = target.devicePixelRatio();
                    p.drawImage(QRectF(QPointF(r->painted.topLeft()) / dpr,
                                    QSizeF(r->painted.size()) / dpr),
                        r->image, QRectF(r->painted));
                }
                i += n;
                continue;
            }
            render(target, i, i + n); // Over budget
            i += n;
            continue;
        }
        // Draw directly up to the next stretch long enough to cache.
        int k = i + n;
        while (k < to) {
            if (!leaves[k].cacheable) {
                ++k;
                continue;
            }
            const int m = stretch(k);
            if (m >= kMinRun)
                break;
            k += m;
        }
        render(target, i, k);
        i = k;
    }
}

const LayerRunCache::Run *LayerRunCache::run(const QVector<Leaf> &leaves, int from, int to,
    const QImage &target, const RenderRange &render)
{
    size_t h = qHashMulti(size_t(m_viewKey), from, to);
    for (int i = from; i < to; ++i)
        h = qHashMulti(h, leaves[i].layer->uid, leaves[i].generation, leaves[i].cel);
    const quint64 key = quint64(h);

    const auto found = m_runs.find(key);
    if (found != m_runs.end()) {
        found->lastUse = m_useCounter;
        return &*found;
    }

    const qsizetype need = target.sizeInBytes();
    qsizetype total = cachedBytes();
    while (total + need > budgetBytes()) {
        // Drop the least recently used run that this pass has not used.
        auto victim = m_runs.end();
        for (auto it = m_runs.begin(); it != m_runs.end(); ++it)
            if (it->lastUse < m_useCounter && (victim == m_runs.end() || it->lastUse < victim->lastUse))
                victim = it;
        if (victim == m_runs.end())
            return nullptr;
        total -= victim->image.sizeInBytes();
        m_runs.erase(victim);
    }

    Run r;
    r.image = QImage(target.size(), target.format());
    r.image.setDevicePixelRatio(target.devicePixelRatio());
    r.image.fill(Qt::transparent);
    render(r.image, from, to);
    r.painted = paintedRect(r.image);
    r.lastUse = m_useCounter;
    return &*m_runs.insert(key, std::move(r));
}

qsizetype LayerRunCache::budgetBytes()
{
    static const auto bytes
        = qsizetype(std::clamp<qint64>(machine::memoryBytes() / 32, qint64(64) << 20, qint64(512) << 20));
    return bytes;
}

void LayerRunCache::clear()
{
    m_runs.clear();
    m_classes.clear();
}

qsizetype LayerRunCache::cachedBytes() const
{
    qsizetype total = 0;
    for (const Run &r : m_runs)
        total += r.image.sizeInBytes();
    return total;
}

} // namespace wp
