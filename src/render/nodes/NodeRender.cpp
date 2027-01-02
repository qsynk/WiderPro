#include "render/nodes/NodeRender.h"

#include "core/EffectParams.h"
#include "core/Symbols.h"
#include "render/EffectSpill.h"
#include "render/Effects.h"
#include "render/LayerBlend.h"
#include "render/Space3D.h"
#include "render/SymbolPictures.h"
#include "render/fx/FxUtil.h"

#include "core/Scene3D.h"

#include <QDataStream>
#include <QJsonArray>
#include <QJsonObject>
#include <QIODevice>
#include <QPainter>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace wp::nodes {

// ---------------------------------------------------------------------------
// Cache

void Cache::setBudget(qsizetype bytes)
{
    const QMutexLocker lock(&m_mutex);
    m_budget = bytes;
    trim();
}

qsizetype Cache::bytes() const
{
    const QMutexLocker lock(&m_mutex);
    return m_bytes;
}

void Cache::clear()
{
    const QMutexLocker lock(&m_mutex);
    m_held.clear();
    m_bytes = 0;
}

bool Cache::find(quint64 key, Entry &out)
{
    const QMutexLocker lock(&m_mutex);
    const auto it = m_held.find(key);
    if (it == m_held.end()) {
        ++m_misses;
        return false;
    }
    ++m_hits;
    it->used = ++m_clock;
    out = it->entry;
    return true;
}

void Cache::put(quint64 key, const Entry &entry)
{
    const QMutexLocker lock(&m_mutex);
    if (entry.image.sizeInBytes() > m_budget || m_held.contains(key))
        return;
    m_bytes += entry.image.sizeInBytes();
    m_held.insert(key, { entry, ++m_clock });
    trim();
}

void Cache::trim()
{
    while (m_bytes > m_budget && !m_held.isEmpty()) {
        auto oldest = m_held.begin();
        for (auto it = m_held.begin(); it != m_held.end(); ++it)
            if (it->used < oldest->used)
                oldest = it;
        m_bytes -= oldest->entry.image.sizeInBytes();
        m_held.erase(oldest);
    }
}

// ---------------------------------------------------------------------------

namespace {

    // Where and when a part of the graph is calculated.
    struct View {
        QTransform xf; // Stage to device (logical pixels)
        int frame = 0;
    };

    // One turn of drawing a picture: a layer drawn onto it, an image laid over
    // it, or a Blend node that mixes something into it.
    struct Step {
        enum class Kind { Layer, Image, Blend } kind = Kind::Layer;
        const wp::Layer *layer = nullptr;
        double factor = 1.0;
        bool restOnly = false; // Without the layers the graph shows itself
        const Node *node = nullptr;
        View view;
    };

    bool adjusts(const wp::Layer &l, const Renderer::Options &o)
    {
        return l.type == LayerType::Adjustment && o.applyEffects && (l.visible || o.ignoreVisibility)
            && (l.tint.isValid()
                || std::any_of(l.effects.begin(), l.effects.end(),
                    [](const LayerEffect &e) { return e.enabled; }));
    }

    // True when the layer stack draws this layer on a sheet of its own and then
    // lays that on the picture. Only such a sheet may be kept: laying it down
    // again with the same call gives the same pixels. A layer drawn straight on
    // would differ by rounding when it came from a kept image.
    bool onOwnSheet(const wp::Layer &l, const Renderer::Options &o)
    {
        if (l.clipToBelow || l.isClipBase() || l.type == LayerType::Adjustment)
            return false;
        const bool effects = o.applyEffects
            && (l.tint.isValid()
                || std::any_of(l.effects.begin(), l.effects.end(), [&l](const LayerEffect &e) {
                       return e.enabled
                           && (e.type != LayerEffect::Type::ColourOverride || l.type != LayerType::Drawing
                               || e.hasActiveMask());
                   }));
        if (l.isContainer())
            return l.blend != BlendMode::PassThrough
                && (l.hasActiveMask() || isolatesChildBlends(l)
                    || (o.applyEffects && (effects || !directGroupBlend(l))));
        return l.monochrome || effects || l.blend != BlendMode::Normal || l.hasActiveMask();
    }

    bool shown(const wp::Layer &l)
    {
        for (const wp::Layer *p = l.parent; p; p = p->parent)
            if (!p->visible)
                return false;
        return true;
    }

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

    // before + (after - before) * mask * strength, on premultiplied pixels.
    // Without a mask image `strength` alone counts. The result is in `after`.
    void mix(QImage &after, const QImage &before, const QImage *mask, double strength)
    {
        if (after.size() != before.size()
            || after.format() != QImage::Format_ARGB32_Premultiplied
            || before.format() != QImage::Format_ARGB32_Premultiplied
            || (mask && mask->size() != after.size()))
            return;
        uchar *const rows = after.bits();
        const qsizetype stride = after.bytesPerLine();
        const int width = after.width();
        fx::parallelRows(after.height(), [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                QRgb *a = reinterpret_cast<QRgb *>(rows + y * stride);
                const QRgb *b = reinterpret_cast<const QRgb *>(before.constScanLine(y));
                const QRgb *m
                    = mask ? reinterpret_cast<const QRgb *>(mask->constScanLine(y)) : nullptr;
                for (int x = 0; x < width; ++x) {
                    const double t = strength * (m ? qAlpha(m[x]) / 255.0 : 1.0);
                    if (t >= 1.0)
                        continue;
                    if (t <= 0.0) {
                        a[x] = b[x];
                        continue;
                    }
                    const auto lerp = [t](int from, int to) {
                        return std::clamp(int(std::lround(from + (to - from) * t)), 0, 255);
                    };
                    const int al = lerp(qAlpha(b[x]), qAlpha(a[x]));
                    a[x] = qRgba(std::min(lerp(qRed(b[x]), qRed(a[x])), al),
                        std::min(lerp(qGreen(b[x]), qGreen(a[x])), al),
                        std::min(lerp(qBlue(b[x]), qBlue(a[x])), al), al);
                }
            }
        });
    }

    // The largest (grow) or smallest (shrink) alpha within `r` pixels, first
    // along the rows, then down the columns.
    void growMatte(QImage &image, int r, bool shrink)
    {
        const int w = image.width(), h = image.height();
        std::vector<uchar> a(size_t(w) * h), b(size_t(w) * h);
        for (int y = 0; y < h; ++y) {
            const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            for (int x = 0; x < w; ++x)
                a[size_t(y) * w + x] = uchar(shrink ? 255 - qAlpha(row[x]) : qAlpha(row[x]));
        }
        const auto pass = [r](const std::vector<uchar> &from, std::vector<uchar> &to, int count,
                              int length, qsizetype line, qsizetype step) {
            fx::parallelRows(count, [&](int y0, int y1) {
                std::vector<int> queue(size_t(length) + 1); // Places with falling values
                for (int y = y0; y < y1; ++y) {
                    const uchar *src = from.data() + y * line;
                    uchar *dst = to.data() + y * line;
                    int head = 0, tail = 0, next = 0;
                    for (int x = 0; x < length; ++x) {
                        for (; next < length && next <= x + r; ++next) {
                            while (tail > head && src[queue[size_t(tail - 1)] * step] <= src[next * step])
                                --tail;
                            queue[size_t(tail++)] = next;
                        }
                        while (queue[size_t(head)] < x - r)
                            ++head;
                        dst[x * step] = src[queue[size_t(head)] * step];
                    }
                }
            });
        };
        pass(a, b, h, w, w, 1);
        pass(b, a, w, h, 1, w);
        for (int y = 0; y < h; ++y) {
            auto *row = reinterpret_cast<QRgb *>(image.scanLine(y));
            for (int x = 0; x < w; ++x) {
                const int v = shrink ? 255 - a[size_t(y) * w + x] : a[size_t(y) * w + x];
                row[x] = qRgba(v, v, v, v);
            }
        }
    }

    class Eval {
    public:
        Eval(const Scene &scene, const Renderer::Options &options, const QSize &size, qreal dpr,
            QPainter::RenderHints hints)
            : m_scene(scene)
            , m_graph(scene.nodes)
            , m_options(options)
            , m_size(size)
            , m_dpr(dpr)
            , m_hints(hints)
        {
            m_cache = options.layerStamp && !options.lit && !options.frameOverrideLayer
                ? options.nodeCache
                : nullptr;
            m_options.nodes = false;
            m_options.nodeCache = nullptr;
            if (!m_options.pictures && SymbolPictures::worthIt(*scene.root))
                m_options.pictures = &m_pictures;
            for (const Node &n : m_graph.nodes)
                if (n.kind == NodeKind::Layer && n.layer)
                    m_used.insert(n.layer);
        }

        // The steps that put together the picture node `id` gives.
        void trunk(int id, View view, QVector<Step> &steps, int depth = 0)
        {
            const Node *n = m_graph.node(id);
            if (!n || depth > 2000)
                return;
            if (n->off) {
                if (NodeGraph::inputCount(n->kind))
                    trunk(m_graph.source(id, 0), view, steps, depth + 1);
                return;
            }
            switch (n->kind) {
            case NodeKind::Layer:
                if (const wp::Layer *l = m_scene.findLayer(n->layer); l && shown(*l))
                    steps.push_back({ Step::Kind::Layer, l, 1.0, false, n, view });
                return;
            case NodeKind::Rest:
                rest(view, steps, false);
                return;
            case NodeKind::Output:
                trunk(m_graph.source(id, 0), view, steps, depth + 1);
                return;
            case NodeKind::Time:
                trunk(m_graph.source(id, 0), timed(*n, view), steps, depth + 1);
                return;
            case NodeKind::Switch:
                trunk(m_graph.source(id, chosen(*n, view.frame)), view, steps, depth + 1);
                return;
            case NodeKind::Blend: {
                trunk(m_graph.source(id, 0), view, steps, depth + 1);
                const int top = m_graph.source(id, 1);
                if (!top)
                    return;
                const QVariantMap p = n->fx.paramsAt(view.frame);
                const Node *a = m_graph.node(top);
                if (a && a->kind == NodeKind::Layer && !a->off && !m_graph.source(id, 2)
                    && p.value(QStringLiteral("mode")).toInt() < 0) {
                    // As the layer stack does it.
                    if (const wp::Layer *l = m_scene.findLayer(a->layer); l && shown(*l))
                        steps.push_back({ Step::Kind::Layer, l,
                            std::clamp(p.value(QStringLiteral("strength")).toDouble() / 100, 0.0, 1.0),
                            false, a, view });
                    return;
                }
                steps.push_back({ Step::Kind::Blend, nullptr, 1.0, false, n, view });
                return;
            }
            default:
                steps.push_back({ Step::Kind::Image, nullptr, 1.0, false, n, view });
            }
        }

        // The top-level layers no node shows, back to front. With `newOnly`
        // just those the graph has never heard of.
        void rest(const View &view, QVector<Step> &steps, bool newOnly) const
        {
            const auto &layers = m_scene.root->children;
            for (size_t i = layers.size(); i-- > 0;) {
                const wp::Layer &l = *layers[i];
                if (newOnly ? m_graph.known.contains(l.uid) : m_used.contains(l.uid))
                    continue;
                steps.push_back({ Step::Kind::Layer, &l, 1.0, true, nullptr, view });
            }
        }

        bool adjusting(const QVector<Step> &steps) const
        {
            return std::any_of(steps.begin(), steps.end(), [this](const Step &s) {
                if (s.kind == Step::Kind::Layer)
                    return adjusts(*s.layer, m_options);
                if (s.kind != Step::Kind::Blend)
                    return false;
                const Node *top = m_graph.node(m_graph.source(s.node->id, 1));
                const wp::Layer *l = top && top->kind == NodeKind::Layer ? m_scene.findLayer(top->layer) : nullptr;
                return l && adjusts(*l, m_options);
            });
        }

        // Draws the steps with `p`. `dest` is the image it paints on, or null.
        void run(QPainter &p, const QVector<Step> &steps, QImage *dest)
        {
            // No save(): an adjustment layer ends and begins the painter.
            const QTransform entry = p.transform();
            for (qsizetype i = 0; i < steps.size();) {
                if (const qsizetype n = banded(p, steps, i, dest); n > 0) {
                    i += n;
                    continue;
                }
                const Step &s = steps[i++];
                p.setTransform(s.view.xf);
                switch (s.kind) {
                case Step::Kind::Layer:
                    drawStep(p, s, dest);
                    break;
                case Step::Kind::Image:
                    lay(p, image(s.node->id, s.view), BlendMode::Normal);
                    break;
                case Step::Kind::Blend:
                    blend(p, s, dest);
                    break;
                }
            }
            p.setTransform(entry);
        }

        QImage blank() const
        {
            QImage img(m_size, QImage::Format_ARGB32_Premultiplied);
            img.setDevicePixelRatio(m_dpr);
            img.fill(Qt::transparent);
            return img;
        }

        Cache::Entry image(int id, const View &view, int depth = 0)
        {
            const Node *n = m_graph.node(id);
            if (!n || depth > 2000)
                return {};
            if (n->off)
                return NodeGraph::inputCount(n->kind) ? image(m_graph.source(id, 0), view, depth + 1)
                                                      : Cache::Entry {};
            switch (n->kind) {
            case NodeKind::Time:
                return image(m_graph.source(id, 0), timed(*n, view), depth + 1);
            case NodeKind::Switch:
                return image(m_graph.source(id, chosen(*n, view.frame)), view, depth + 1);
            case NodeKind::Output:
                return image(m_graph.source(id, 0), view, depth + 1);
            case NodeKind::Move: {
                View moved = view;
                moved.xf = movement(*n, view.frame) * view.xf;
                return image(m_graph.source(id, 0), moved, depth + 1);
            }
            case NodeKind::Group:
                return {};
            default:
                break;
            }
            const quint64 key = signature(id, view);
            Cache::Entry out;
            if (const auto it = m_memo.constFind(key); it != m_memo.cend())
                return *it;
            if (!m_cache || !m_cache->find(key, out)) {
                out.image = make(*n, view, depth);
                if (!out.image.isNull()) {
                    out.painted = paintedRect(out.image);
                    if (m_cache)
                        m_cache->put(key, out);
                }
            }
            m_memo.insert(key, out);
            return out;
        }

        void lay(QPainter &p, const Cache::Entry &e, BlendMode mode) const
        {
            if (e.image.isNull() || e.painted.isEmpty())
                return;
            p.save();
            p.resetTransform();
            if (mode == BlendMode::Normal || mode == BlendMode::PassThrough) {
                const QRectF r = e.painted;
                p.drawImage(QRectF(r.topLeft() / m_dpr, r.size() / m_dpr), e.image, r);
            } else {
                compositeLayer(p, e.image, mode);
            }
            p.restore();
        }

    private:
        static View timed(const Node &n, View view)
        {
            const QVariantMap p = n.fx.paramsAt(view.frame);
            view.frame = p.value(QStringLiteral("mode")).toInt() == 1
                ? p.value(QStringLiteral("hold")).toInt() - 1
                : view.frame + p.value(QStringLiteral("shift")).toInt();
            view.frame = std::max(0, view.frame);
            return view;
        }

        static int chosen(const Node &n, int frame)
        {
            return std::clamp(
                       int(std::lround(n.fx.paramsAt(frame).value(QStringLiteral("which")).toDouble())),
                       1, 4)
                - 1;
        }

        static QTransform movement(const Node &n, int frame)
        {
            const QVariantMap p = n.fx.paramsAt(frame);
            QTransform t;
            t.translate(p.value(QStringLiteral("x")).toDouble(), p.value(QStringLiteral("y")).toDouble());
            t.rotate(p.value(QStringLiteral("turn")).toDouble());
            const double s = std::max(0.001, p.value(QStringLiteral("size")).toDouble() / 100);
            t.scale(s, s);
            return t;
        }

        Renderer::Options restOptions() const
        {
            Renderer::Options o = m_options;
            QSet<Uid> away = m_used;
            away.unite(m_graph.known);
            const auto inner = o.filter;
            o.filter = [away, inner](const wp::Layer &l) {
                for (const wp::Layer *p = &l; p; p = p->parent)
                    if (away.contains(p->uid))
                        return false;
                return !inner || inner(l);
            };
            return o;
        }

        // Consecutive plain layers are rasterised on all threads, as the layer
        // stack does it. Returns how many steps that took care of.
        qsizetype banded(QPainter &p, const QVector<Step> &steps, qsizetype from, QImage *dest)
        {
            if (!dest || p.hasClipping() || p.opacity() < 1.0)
                return 0;
            qsizetype to = from;
            while (to < steps.size()) {
                const Step &s = steps[to];
                if (s.kind != Step::Kind::Layer || s.factor < 1.0 || s.restOnly
                    || s.view.frame != steps[from].view.frame || s.view.xf != steps[from].view.xf
                    || s.layer->clipToBelow || s.layer->isClipBase()
                    || adjusts(*s.layer, m_options) || !Renderer::canRenderInBands(*s.layer, m_options))
                    break;
                ++to;
            }
            // A few layers: not worth sending out.
            if (to - from < 8)
                return 0;
            const View view = steps[from].view;
            QSet<const wp::Layer *> drawn;
            for (qsizetype i = from; i < to; ++i)
                drawn.insert(steps[i].layer);
            const QPainter::RenderHints hints = p.renderHints();
            const QTransform entry = p.transform();
            p.end();
            const bool done = Renderer::renderInBands(*dest, m_scene, view.frame,
                [&](QPainter &band) {
                    band.setRenderHints(m_hints);
                    band.setTransform(view.xf);
                    for (qsizetype i = from; i < to; ++i)
                        Renderer::drawLayer(band, m_scene, *steps[i].layer, view.frame, m_options);
                },
                [&drawn](const wp::Layer &l) {
                    for (const wp::Layer *a = &l; a; a = a->parent)
                        if (drawn.contains(a))
                            return true;
                    return false;
                });
            p.begin(dest);
            p.setRenderHints(hints);
            p.setTransform(entry);
            return done ? to - from : 0;
        }

        void drawStep(QPainter &p, const Step &s, QImage *dest)
        {
            const wp::Layer &l = *s.layer;
            const wp::Layer &parent = *l.parent;
            const auto index = size_t(l.indexInParent());
            if (m_cache && !s.restOnly && onOwnSheet(l, m_options) && shownByStack(l)) {
                // Kept by the layer, so another layer's change leaves it alone.
                laySheet(p, l, s.view, s.factor);
                return;
            }
            const Renderer::Options o = s.restOnly ? restOptions() : m_options;
            // A layer chosen by itself that is clipped is drawn alone.
            if (!s.restOnly && l.clipToBelow && l.clipBase())
                Renderer::drawLayer(p, m_scene, l, s.view.frame, o, s.factor);
            else
                Renderer::drawChild(p, m_scene, parent, index, s.view.frame, o, s.factor, dest);
        }

        bool shownByStack(const wp::Layer &l) const
        {
            return (l.visible || m_options.ignoreVisibility) && !l.selectionStore
                && !(m_options.output && (l.draft || (l.correction && !m_options.includeCorrections)));
        }

        // As Renderer::drawLayer does it for a layer with a sheet of its own.
        void laySheet(QPainter &p, const wp::Layer &l, const View &view, double factor)
        {
            double opacity = l.worldOpacity(view.frame) * factor;
            if (!l.isContainer()) {
                if (m_options.focusLayer && l.uid != m_options.focusLayer)
                    opacity *= m_options.otherLayersOpacity;
                if (opacity <= 0.001)
                    return;
            }
            QByteArray bytes;
            QDataStream d(&bytes, QIODevice::WriteOnly);
            d << quint8(200);
            common(d, view);
            layerState(d, l, view.frame);
            const quint64 key = qHash(bytes, 0x9e3779b9);
            Cache::Entry e;
            if (!m_cache->find(key, e)) {
                e.image = Renderer::renderIsolated(p, m_scene, l, view.frame, m_options);
                if (!e.image.isNull()) {
                    e.painted = paintedRect(e.image);
                    m_cache->put(key, e);
                }
            }
            if (e.image.isNull() || e.painted.isEmpty())
                return;
            p.save();
            p.resetTransform();
            p.setOpacity(p.opacity() * opacity);
            compositeLayer(p, e.image, l.blend);
            p.restore();
        }

        QImage drawAlone(const wp::Layer &l, const View &view, double factor)
        {
            QImage img = blank();
            if (l.type == LayerType::Adjustment || !l.parent)
                return img;
            const auto paint = [&](QPainter &p, SymbolPictures *pictures) {
                p.setRenderHints(m_hints);
                p.setTransform(view.xf);
                Renderer::Options o = m_options;
                o.pictures = pictures;
                if (l.clipToBelow && l.clipBase())
                    Renderer::drawLayer(p, m_scene, l, view.frame, o, factor);
                else
                    Renderer::drawChild(
                        p, m_scene, *l.parent, size_t(l.indexInParent()), view.frame, o, factor, &img);
            };
            if (l.isContainer() && !l.isClipBase() && Renderer::canRenderInBands(l, m_options)
                && Renderer::renderInBands(
                    img, m_scene, view.frame, [&](QPainter &p) { paint(p, nullptr); },
                    [&l](const wp::Layer &x) { return l.isAncestorOf(&x); }))
                return img;
            QPainter p(&img);
            paint(p, m_options.pictures);
            return img;
        }

        void blend(QPainter &p, const Step &s, QImage *dest)
        {
            const Node &n = *s.node;
            const QVariantMap params = n.fx.paramsAt(s.view.frame);
            const double strength = std::clamp(params.value(QStringLiteral("strength")).toDouble() / 100, 0.0, 1.0);
            const int mode = params.value(QStringLiteral("mode")).toInt();
            const int top = m_graph.source(n.id, 1);
            const int maskNode = m_graph.source(n.id, 2);
            QImage mask;
            if (maskNode) {
                mask = image(maskNode, s.view).image;
                if (mask.isNull())
                    return; // Nothing lets it through
            }
            const Node *a = m_graph.node(top);
            const wp::Layer *l = a && a->kind == NodeKind::Layer && !a->off
                ? m_scene.findLayer(a->layer)
                : nullptr;
            if (l && l->type == LayerType::Adjustment) {
                // The layer's effects change what is below, where the mask is.
                if (!adjusts(*l, m_options) || !shown(*l))
                    return;
                QImage below = dest ? *dest : blank();
                QImage after = below.copy();
                Renderer::applyEffectsOf(after, *l, m_scene, s.view.frame, m_options, s.view.xf, m_hints,
                    ppu(s.view));
                mix(after, below, maskNode ? &mask : nullptr, strength * l->worldOpacity(s.view.frame));
                replace(p, after);
                return;
            }
            Cache::Entry e = image(top, s.view);
            if (e.image.isNull())
                return;
            if (maskNode) {
                QImage cut = e.image.copy();
                QPainter c(&cut);
                c.setCompositionMode(QPainter::CompositionMode_DestinationIn);
                c.drawImage(QPointF(), mask);
                c.end();
                e.image = cut;
            }
            p.save();
            p.setOpacity(p.opacity() * strength);
            lay(p, e, mode >= 0 && mode < int(BlendMode::PassThrough) ? BlendMode(mode)
                                                                      : (l ? l->blend : BlendMode::Normal));
            p.restore();
        }

        static void replace(QPainter &p, const QImage &img)
        {
            p.save();
            p.resetTransform();
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.drawImage(QPointF(), img);
            p.restore();
        }

        double ppu(const View &view) const
        {
            return std::sqrt(std::abs(view.xf.determinant())) * m_dpr;
        }

        QImage make(const Node &n, const View &view, int depth)
        {
            switch (n.kind) {
            case NodeKind::Layer: {
                const wp::Layer *l = m_scene.findLayer(n.layer);
                return l && shown(*l) ? drawAlone(*l, view, 1.0) : QImage();
            }
            case NodeKind::Rest:
            case NodeKind::Blend: {
                QVector<Step> steps;
                trunk(n.id, view, steps);
                QImage img = blank();
                QPainter p(&img);
                p.setRenderHints(m_hints);
                run(p, steps, &img);
                return img;
            }
            case NodeKind::Effect: {
                const QImage in = image(m_graph.source(n.id, 0), view, depth + 1).image;
                QImage img = in.isNull() ? blank() : in.copy();
                if (!m_options.applyEffects)
                    return img;
                const QImage before = img;
                wp::Layer owner(LayerType::Adjustment);
                owner.effects = { n.fx };
                owner.effects[0].enabled = true;
                applyOnFrame(img, owner, view);
                if (const int m = m_graph.source(n.id, 1)) {
                    const QImage mask = image(m, view, depth + 1).image;
                    mix(img, before, mask.isNull() ? nullptr : &mask, mask.isNull() ? 0.0 : 1.0);
                }
                return img;
            }
            case NodeKind::Matte:
                return matte(n, view, image(m_graph.source(n.id, 0), view, depth + 1).image);
            case NodeKind::Colour:
                return colour(n, view);
            case NodeKind::Pass:
                return pass(n, view);
            case NodeKind::Tones:
                return tones(n, view, image(m_graph.source(n.id, 0), view, depth + 1).image,
                    image(m_graph.source(n.id, 1), view, depth + 1).image);
            case NodeKind::InFront:
                return inFront(n, view, image(m_graph.source(n.id, 0), view, depth + 1).image);
            default:
                return {};
            }
        }

        // The passes of the node's 3D layer as large as they are shown, and
        // where they go.
        std::shared_ptr<const Space3DPasses> passesOf(const Node &n, const View &view, QTransform &place, QRectF &box) const
        {
            const wp::Layer *l = m_scene.findLayer(n.layer);
            if (!l || l->type != LayerType::Generator || l->generator.type != GeneratorSettings::Type::Space3D)
                return {};
            place = l->worldTransform(view.frame) * m_scene.cameraMatrixAt(view.frame) * view.xf;
            const QSize camera(m_scene.width, m_scene.height);
            box = QRectF(-camera.width() / 2.0, -camera.height() / 2.0, camera.width(), camera.height());
            const double shown = std::sqrt(std::abs(place.determinant())) * m_dpr;
            const double scale = std::clamp(std::isfinite(shown) ? shown : 1.0, 1.0 / 64,
                4096.0 / std::max(camera.width(), camera.height()));
            const QSize size(std::max(1, qRound(camera.width() * scale)), std::max(1, qRound(camera.height() * scale)));
            return space3dPasses(l->generator, view.frame, size, scale);
        }

        QImage placed(const QImage &part, const QTransform &place, const QRectF &box) const
        {
            QImage img = blank();
            QPainter p(&img);
            p.setRenderHints(m_hints | QPainter::SmoothPixmapTransform);
            p.setTransform(place);
            p.drawImage(box, part);
            return img;
        }

        // The numbers of the named objects and of what hangs on them.
        static QSet<uint32_t> objectIds(const GeneratorSettings &g, const QString &names)
        {
            QSet<uint32_t> out;
            if (!g.space || names.isEmpty())
                return out;
            const QStringList wanted = names.split(QLatin1Char(','), Qt::SkipEmptyParts);
            const QJsonArray objects = g.space->query(QStringLiteral("outline")).value(QLatin1String("objects")).toArray();
            for (bool more = true; more;) {
                more = false;
                for (const QJsonValue &v : objects) {
                    const QJsonObject o = v.toObject();
                    const uint32_t id = uint32_t(o.value(QLatin1String("id")).toInt());
                    const QString name = o.value(QLatin1String("name")).toString();
                    const bool asked = wanted.contains(name, Qt::CaseInsensitive) || wanted.contains(QString::number(id))
                        || out.contains(uint32_t(o.value(QLatin1String("parent")).toInt()));
                    if (asked && !out.contains(id)) {
                        out.insert(id);
                        more = true;
                    }
                }
            }
            return out;
        }

        QImage pass(const Node &n, const View &view)
        {
            QTransform place;
            QRectF box;
            const auto passes = passesOf(n, view, place, box);
            if (!passes)
                return {};
            const QVariantMap p = n.fx.paramsAt(view.frame);
            QImage part;
            switch (p.value(QStringLiteral("pass")).toInt()) {
            case 1: part = passes->flat; break;
            case 2: part = passes->shade; break;
            case 3: part = passes->lines; break;
            case 4: { // How far off: white at `far` and beyond, nothing in the sky
                const double from = p.value(QStringLiteral("near")).toDouble();
                const double span = std::max(0.1, p.value(QStringLiteral("far")).toDouble() - from);
                part = QImage(passes->colour.size(), QImage::Format_ARGB32_Premultiplied);
                for (int y = 0; y < part.height(); ++y) {
                    auto *row = reinterpret_cast<QRgb *>(part.scanLine(y));
                    const float *d = passes->depth.constData() + qsizetype(y) * part.width();
                    for (int x = 0; x < part.width(); ++x) {
                        const int v = std::isfinite(d[x]) ? int(std::clamp((d[x] - from) / span, 0.0, 1.0) * 255) : 0;
                        row[x] = qRgba(v, v, v, v);
                    }
                }
                break;
            }
            case 5: {
                const QSet<uint32_t> ids = objectIds(m_scene.findLayer(n.layer)->generator,
                    p.value(QStringLiteral("objects")).toString());
                part = passes->colour.copy();
                for (int y = 0; y < part.height(); ++y) {
                    auto *row = reinterpret_cast<QRgb *>(part.scanLine(y));
                    const uint32_t *id = passes->ids.constData() + qsizetype(y) * part.width();
                    for (int x = 0; x < part.width(); ++x)
                        if (!ids.contains(id[x]))
                            row[x] = 0;
                }
                break;
            }
            default: part = passes->colour; break;
            }
            return placed(part, place, box);
        }

        // A grey shade picture in two to four steps with a colour each, over
        // the colours; the darker steps in dots or hatching if wished.
        QImage tones(const Node &n, const View &view, const QImage &shade, const QImage &colour)
        {
            const QVariantMap p = n.fx.paramsAt(view.frame);
            const int steps = std::clamp(p.value(QStringLiteral("steps")).toInt(), 2, 4);
            const double soft = std::clamp(p.value(QStringLiteral("soft")).toDouble() / 100, 0.0, 1.0);
            const int pattern = p.value(QStringLiteral("pattern")).toInt();
            const double dot = std::max(3.0, p.value(QStringLiteral("dot")).toDouble()) * std::max(0.1, ppu(view));
            const QColor dark = p.value(QStringLiteral("dark")).value<QColor>(),
                         mid = p.value(QStringLiteral("mid")).value<QColor>(),
                         light = p.value(QStringLiteral("light")).value<QColor>();
            const auto between = [](const QColor &a, const QColor &b, double t) {
                return QColor(qRound(a.red() + (b.red() - a.red()) * t), qRound(a.green() + (b.green() - a.green()) * t),
                    qRound(a.blue() + (b.blue() - a.blue()) * t));
            };
            QRgb step[4];
            for (int i = 0; i < steps; ++i) {
                const double at = steps > 1 ? double(i) / (steps - 1) : 1;
                step[i] = (at < 0.5 ? between(dark, mid, at * 2) : between(mid, light, at * 2 - 1)).rgb();
            }
            if (shade.isNull())
                return colour;
            QImage img = blank();
            const bool over = !colour.isNull();
            fx::parallelRows(img.height(), [&](int y0, int y1) {
                for (int y = y0; y < y1; ++y) {
                    const auto *s = reinterpret_cast<const QRgb *>(shade.constScanLine(y));
                    const auto *c = over ? reinterpret_cast<const QRgb *>(colour.constScanLine(y)) : nullptr;
                    auto *out = reinterpret_cast<QRgb *>(img.scanLine(y));
                    for (int x = 0; x < img.width(); ++x) {
                        const int a = qAlpha(over ? c[x] : s[x]);
                        if (!a)
                            continue;
                        const int sa = qAlpha(s[x]);
                        const double grey = sa ? double(qGray(s[x])) / sa : 1.0;
                        // From the usual shade (0.7) to full light.
                        const double at = std::clamp((grey - 0.68) / 0.3, 0.0, 1.0) * (steps - 1);
                        const int low = std::min(int(at), steps - 2);
                        double t = at - low;
                        t = soft > 0 ? std::clamp((t - 0.5) / soft + 0.5, 0.0, 1.0) : t < 0.5 ? 0.0 : 1.0;
                        int r = qRound(qRed(step[low]) + (qRed(step[low + 1]) - qRed(step[low])) * t);
                        int g = qRound(qGreen(step[low]) + (qGreen(step[low + 1]) - qGreen(step[low])) * t);
                        int b = qRound(qBlue(step[low]) + (qBlue(step[low + 1]) - qBlue(step[low])) * t);
                        if (pattern && at < steps - 1.5) {
                            bool mark = false;
                            if (pattern == 1) {
                                const double u = std::fmod((x + y) * 0.7071 / dot, 1.0) - 0.5;
                                const double v = std::fmod((x - y + 65536) * 0.7071 / dot, 1.0) - 0.5;
                                mark = u * u + v * v < 0.1;
                            } else {
                                mark = std::fmod((x + y) / dot, 1.0) < 0.28;
                            }
                            if (mark) {
                                r = r * 3 / 5;
                                g = g * 3 / 5;
                                b = b * 3 / 5;
                            }
                        }
                        const QRgb base = over ? c[x] : qRgba(a, a, a, a);
                        out[x] = qRgba(qRed(base) * r / 255, qGreen(base) * g / 255, qBlue(base) * b / 255, a);
                    }
                }
            });
            return img;
        }

        // What of the set lies nearer than the distance, or is the object named:
        // cut out of the picture, or alone as a matte when there is none.
        QImage inFront(const Node &n, const View &view, const QImage &in)
        {
            QTransform place;
            QRectF box;
            const auto passes = passesOf(n, view, place, box);
            if (!passes)
                return in;
            const QVariantMap p = n.fx.paramsAt(view.frame);
            const double distance = p.value(QStringLiteral("distance")).toDouble();
            const QString object = p.value(QStringLiteral("object")).toString();
            const QSet<uint32_t> ids = objectIds(m_scene.findLayer(n.layer)->generator, object);
            QImage part(passes->colour.size(), QImage::Format_ARGB32_Premultiplied);
            for (int y = 0; y < part.height(); ++y) {
                auto *row = reinterpret_cast<QRgb *>(part.scanLine(y));
                const qsizetype at = qsizetype(y) * part.width();
                for (int x = 0; x < part.width(); ++x) {
                    const bool nearer = object.isEmpty() ? passes->depth[at + x] < distance : ids.contains(passes->ids[at + x]);
                    // The edge of the matte follows the smooth edge of the picture.
                    const int v = nearer ? qAlpha(passes->colour.pixel(x, y)) : 0;
                    row[x] = qRgba(v, v, v, v);
                }
            }
            const QImage matte = placed(part, place, box);
            if (!m_graph.source(n.id, 0))
                return matte;
            QImage out = in.isNull() ? blank() : in.copy();
            QPainter c(&out);
            c.setCompositionMode(QPainter::CompositionMode_DestinationOut);
            c.drawImage(QPointF(), matte);
            c.end();
            return out;
        }

        // An effect that looks at all of the picture (vignette, grain) works on
        // the camera's frame, so the canvas shows what an export shows.
        void applyOnFrame(QImage &img, const wp::Layer &owner, const View &view) const
        {
            QRect frame = img.rect();
            if (!effectSpill(owner.effects.first().at(view.frame), ppu(view))) {
                const QTransform camera = m_scene.cameraMatrixAt(view.frame) * view.xf
                    * QTransform::fromScale(m_dpr, m_dpr);
                const QRectF r = camera.mapRect(m_scene.cameraRect());
                frame &= QRect(QPoint(int(std::lround(r.left())), int(std::lround(r.top()))),
                    QPoint(int(std::lround(r.right())) - 1, int(std::lround(r.bottom())) - 1));
            }
            if (frame == img.rect()) {
                Renderer::applyEffectsOf(img, owner, m_scene, view.frame, m_options, view.xf, m_hints, ppu(view));
                return;
            }
            if (frame.isEmpty())
                return;
            QImage part = img.copy(frame);
            part.setDevicePixelRatio(m_dpr);
            const QTransform xf = view.xf * QTransform::fromTranslate(-frame.x() / m_dpr, -frame.y() / m_dpr);
            Renderer::applyEffectsOf(part, owner, m_scene, view.frame, m_options, xf, m_hints, ppu(view));
            QPainter p(&img);
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.drawImage(QPointF(frame.topLeft()) / m_dpr, part);
        }

        QImage matte(const Node &n, const View &view, const QImage &in) const
        {
            const QVariantMap p = n.fx.paramsAt(view.frame);
            const int from = p.value(QStringLiteral("from")).toInt();
            const QColor key = p.value(QStringLiteral("colour")).value<QColor>();
            const double tolerance = std::max(0.0, p.value(QStringLiteral("tolerance")).toDouble()) / 100;
            const bool invert = p.value(QStringLiteral("invert")).toBool();
            QImage img = in.isNull() ? blank() : in.copy();
            uchar *const rows = img.bits();
            const qsizetype stride = img.bytesPerLine();
            fx::parallelRows(img.height(), [&](int y0, int y1) {
                for (int y = y0; y < y1; ++y) {
                    auto *row = reinterpret_cast<QRgb *>(rows + y * stride);
                    for (int x = 0; x < img.width(); ++x) {
                        const int a = qAlpha(row[x]);
                        int v = a;
                        if (a && from == 1) {
                            v = qGray(row[x]); // Premultiplied: already times alpha
                        } else if (a && from == 2) {
                            const QRgb u = qUnpremultiply(row[x]);
                            const double dist = std::max({ std::abs(qRed(u) - key.red()),
                                                    std::abs(qGreen(u) - key.green()),
                                                    std::abs(qBlue(u) - key.blue()) })
                                / 255.0;
                            // Full within the tolerance, fading over half as much again.
                            const double soft = tolerance / 2 + 1.0 / 255;
                            v = int(std::lround(a * std::clamp((tolerance + soft - dist) / soft, 0.0, 1.0)));
                        }
                        if (invert)
                            v = 255 - v;
                        row[x] = qRgba(v, v, v, v);
                    }
                }
            });
            const double scale = ppu(view);
            const double grow = p.value(QStringLiteral("grow")).toDouble() * scale;
            if (std::abs(grow) >= 0.5)
                growMatte(img, std::min(200, int(std::lround(std::abs(grow)))), grow < 0);
            const double soften = p.value(QStringLiteral("soften")).toDouble() * scale;
            if (soften >= 0.5) {
                const int r = std::min(200, std::max(1, int(std::lround(soften / 2))));
                Renderer::boxBlur(img, r);
                Renderer::boxBlur(img, r);
            }
            return img;
        }

        QImage colour(const Node &n, const View &view) const
        {
            const QVariantMap p = n.fx.paramsAt(view.frame);
            const int fill = p.value(QStringLiteral("fill")).toInt();
            const QColor a = p.value(QStringLiteral("colour")).value<QColor>();
            const QColor b = p.value(QStringLiteral("colour2")).value<QColor>();
            const QRectF r = m_scene.cameraRect();
            QImage img = blank();
            QPainter painter(&img);
            painter.setRenderHints(m_hints);
            painter.setTransform(m_scene.cameraMatrixAt(view.frame) * view.xf);
            painter.setOpacity(std::clamp(p.value(QStringLiteral("strength")).toDouble() / 100, 0.0, 1.0));
            QBrush brush(a);
            if (fill == 1) {
                const double angle = p.value(QStringLiteral("angle")).toDouble() * std::numbers::pi / 180;
                const QPointF d(std::cos(angle), std::sin(angle));
                const double reach = (std::abs(d.x()) * r.width() + std::abs(d.y()) * r.height()) / 2;
                QLinearGradient g(-d * reach, d * reach);
                g.setColorAt(0, a);
                g.setColorAt(1, b);
                brush = g;
            } else if (fill == 2) {
                QRadialGradient g(QPointF(), std::hypot(r.width(), r.height()) / 2);
                g.setColorAt(0, a);
                g.setColorAt(1, b);
                brush = g;
            }
            painter.fillRect(r, brush);
            return img;
        }

        // --- Keys ------------------------------------------------------------

        void common(QDataStream &d, const View &view) const
        {
            d << view.xf << m_size << m_dpr << int(m_hints) << m_options.output
              << m_options.includeRoughs << m_options.includeCorrections << m_options.applyEffects
              << m_options.showInvisible << quint64(m_options.focusLayer)
              << m_options.otherLayersOpacity
              << (m_options.focusArtLayer ? int(*m_options.focusArtLayer) : -1);
        }

        // Everything that shows of a layer at `frame`.
        void layerState(QDataStream &d, const wp::Layer &l, int frame, int depth = 0) const
        {
            if (!m_cache)
                return;
            d << quint64(l.uid) << l.worldTransform(frame) << l.worldOpacity(frame);
            for (const wp::Layer *p = &l; p; p = p->parent)
                d << m_options.layerStamp(p->uid) << p->visible;
            content(d, l, frame, depth);
            if (l.isClipBase() && l.parent)
                for (int j = l.indexInParent(); j-- > 0;) {
                    const wp::Layer &c = *l.parent->children[size_t(j)];
                    if (!c.clipToBelow)
                        break;
                    content(d, c, frame, depth);
                }
        }

        void content(QDataStream &d, const wp::Layer &l, int frame, int depth) const
        {
            d << quint64(l.uid) << m_options.layerStamp(l.uid) << l.visible
              << l.transform.matrixAt(frame) << l.transform.opacityAt(frame)
              << l.transform.channel(Channel::PosZ).valueAt(frame);
            // Bones move a drawing that stays the same.
            bool moves = l.type == LayerType::Generator || l.rig || (l.parent && l.parent->rig);
            for (const LayerEffect &e : l.shownEffects()) {
                if (!e.enabled)
                    continue;
                if (e.isAnimated())
                    d << e.paramsAt(frame);
                moves = moves || effectChangesOverTime(e);
                if (const Uid matte = matteLayerOf(e); matte && depth < 4)
                    if (const wp::Layer *m = m_scene.findLayer(matte); m && m != &l)
                        layerState(d, *m, frame, depth + 1);
            }
            if (l.isDrawingLayer()) {
                const int source = l.sourceFrame(frame);
                d << l.drawingNameAt(source);
                if (const Drawing *drawing = l.drawingAt(source)) {
                    const auto animated = [](const ArtContent &art) {
                        return std::any_of(art.strokes.cbegin(), art.strokes.cend(),
                            [](const VectorStroke &s) { return s.modifiers.animated(); });
                    };
                    for (const ArtContent &art : drawing->art)
                        moves = moves || animated(art);
                    for (const auto &[uid, art] : drawing->subArt)
                        moves = moves || animated(art);
                }
            } else if (l.type == LayerType::Instance && !symbols::isStill(m_scene, l.instance)) {
                moves = true;
            }
            if (moves)
                d << frame << m_scene.cameraMatrixAt(frame);
            for (const auto &c : l.children)
                content(d, *c, frame, depth);
        }

        quint64 signature(int id, const View &view, int depth = 0)
        {
            const Node *n = m_graph.node(id);
            if (!n || depth > 2000)
                return 0;
            QByteArray memoKey;
            QDataStream mk(&memoKey, QIODevice::WriteOnly);
            mk << id << view.frame << view.xf;
            const quint64 at = qHash(memoKey, 1);
            if (const auto it = m_signatures.constFind(at); it != m_signatures.cend())
                return *it;
            QByteArray bytes;
            QDataStream d(&bytes, QIODevice::WriteOnly);
            d << int(n->kind) << n->off;
            View in = view;
            if (!n->off) {
                const QVariantMap params = n->fx.paramsAt(view.frame);
                d << params;
                switch (n->kind) {
                case NodeKind::Time:
                    in = timed(*n, view);
                    break;
                case NodeKind::Move:
                    in.xf = movement(*n, view.frame) * view.xf;
                    break;
                case NodeKind::Effect:
                    d << int(n->fx.type);
                    if (effectChangesOverTime(n->fx))
                        d << view.frame;
                    // A matte named in its settings is a layer it reads.
                    if (const Uid matte = matteLayerOf(n->fx))
                        if (const wp::Layer *l = m_scene.findLayer(matte))
                            layerState(d, *l, view.frame);
                    d << m_scene.cameraMatrixAt(view.frame);
                    break;
                case NodeKind::Layer:
                    if (const wp::Layer *l = m_scene.findLayer(n->layer))
                        layerState(d, *l, view.frame);
                    break;
                case NodeKind::Rest:
                    if (m_cache)
                        for (const auto &l : m_scene.root->children)
                            if (!m_used.contains(l->uid))
                                layerState(d, *l, view.frame);
                    break;
                case NodeKind::Colour:
                    d << m_scene.cameraMatrixAt(view.frame) << m_scene.cameraRect();
                    break;
                case NodeKind::Pass:
                case NodeKind::InFront:
                    d << view.frame << m_scene.cameraMatrixAt(view.frame);
                    if (const wp::Layer *l = m_scene.findLayer(n->layer)) {
                        layerState(d, *l, view.frame);
                        if (l->generator.space)
                            d << quint64(l->generator.space->revision());
                        d << l->worldTransform(view.frame);
                    }
                    break;
                default:
                    break;
                }
            }
            // A Blend reads a layer directly above it; the layer's own blend
            // mode is covered by its stamp.
            for (int i = 0; i < NodeGraph::inputCount(n->kind); ++i)
                d << signature(m_graph.source(id, i), in, depth + 1);
            common(d, view);
            const quint64 out = qHash(bytes, 0x517cc1b7);
            m_signatures.insert(at, out);
            return out;
        }

        const Scene &m_scene;
        const NodeGraph &m_graph;
        Renderer::Options m_options; // For everything inside the graph
        const QSize m_size;
        const qreal m_dpr;
        const QPainter::RenderHints m_hints;
        Cache *m_cache = nullptr;
        SymbolPictures m_pictures;
        QSet<Uid> m_used; // Layers with a node
        QHash<quint64, Cache::Entry> m_memo; // For this one pass
        QHash<quint64, quint64> m_signatures;
    };

    bool hasRestNode(const NodeGraph &g)
    {
        return std::any_of(g.nodes.begin(), g.nodes.end(),
            [](const Node &n) { return n.kind == NodeKind::Rest; });
    }

} // namespace

bool drawsThrough(const Scene &scene, const Renderer::Options &options)
{
    return !scene.nodes.isEmpty() && !options.filter && options.checkView == CheckView::None;
}

void render(QPainter &p, const Scene &scene, int frame, const Renderer::Options &options)
{
    QPaintDevice *device = p.device();
    if (!device || device->width() <= 0)
        return;
    const bool onImage = device->devType() == QInternal::Image;
    const qreal dpr = device->devicePixelRatioF();
    const QSize size = onImage ? static_cast<QImage *>(device)->size()
                               : QSize(int(device->width() * dpr), int(device->height() * dpr));
    const NodeGraph &graph = scene.nodes;
    const View view { p.transform(), frame };
    Eval eval(scene, options, size, dpr, p.renderHints());

    const Node *looked = options.viewNode ? graph.node(options.viewNode) : nullptr;
    const Node *out = looked ? looked : graph.mainOutput();
    QVector<Step> steps;
    if (out && (!looked || looked->kind == NodeKind::Output))
        eval.trunk(out->id, view, steps);
    else if (looked) {
        eval.lay(p, eval.image(looked->id, view), BlendMode::Normal);
        return;
    }
    // Layers made since the graph was: on top.
    if (!looked && !hasRestNode(graph))
        eval.rest(view, steps, true);

    if (!eval.adjusting(steps)) {
        eval.run(p, steps, onImage ? static_cast<QImage *>(device) : nullptr);
        return;
    }
    // What is adjusted is put together on a sheet of its own.
    QImage sheet = eval.blank();
    {
        QPainter s(&sheet);
        s.setRenderHints(p.renderHints());
        s.setTransform(view.xf);
        eval.run(s, steps, &sheet);
    }
    p.save();
    p.resetTransform();
    p.drawImage(QPointF(), sheet);
    p.restore();
}

QImage picture(const Scene &scene, int node, int frame, const QSize &size,
    const QTransform &stageToDevice, const Renderer::Options &options)
{
    if (size.isEmpty())
        return {};
    const QPainter::RenderHints hints = QPainter::Antialiasing | QPainter::SmoothPixmapTransform;
    Eval eval(scene, options, size, 1.0, hints);
    QImage img = eval.image(node, { stageToDevice, frame }).image;
    return img.isNull() ? eval.blank() : img;
}

QImage framePicture(
    const Scene &scene, int node, int frame, double scale, const Renderer::Options &options)
{
    const QSize size(std::max(1, int(std::lround(scene.width * scale))),
        std::max(1, int(std::lround(scene.height * scale))));
    return picture(scene, node, frame, size, scene.cameraToOutput(frame, scale), options);
}

std::optional<double> spill(const Scene &scene, int frame, double stagePixels)
{
    double sum = 0;
    for (const Node &n : scene.nodes.nodes) {
        if (n.off)
            continue;
        if (n.kind == NodeKind::Move)
            return std::nullopt; // A change shows somewhere else
        if (n.kind == NodeKind::Effect) {
            const auto one = effectSpill(n.fx.isAnimated() ? n.fx.at(frame) : n.fx, stagePixels);
            if (!one)
                return std::nullopt;
            sum += *one;
        } else if (n.kind == NodeKind::Matte) {
            const QVariantMap p = n.fx.paramsAt(frame);
            if (p.value(QStringLiteral("invert")).toBool())
                continue;
            sum += (std::abs(p.value(QStringLiteral("grow")).toDouble())
                       + std::abs(p.value(QStringLiteral("soften")).toDouble()))
                * stagePixels + 2;
        }
    }
    return sum;
}

} // namespace wp::nodes
