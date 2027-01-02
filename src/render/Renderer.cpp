#include "core/rig/Bend.h"
#include "core/rig/Rig.h"
#include "render/LayerBlend.h"
#include "render/Renderer.h"

#include "comic/Tone.h"

#include "core/OnionSkins.h"
#include "core/WrapTile.h"

#include "render/AlphaLock.h"
#include "render/ColorOverride.h"
#include "core/EffectParams.h"

#include "geom/StrokeGeometry.h"
#include "geom/VectorLines.h"
#include "render/Effects.h"
#include "render/fx/FxUtil.h"
#include "render/Generators.h"
#include "render/SymbolPictures.h"
#include "render/nodes/NodeRender.h"
#include "core/Symbols.h"
#include "render/Slate.h"

#include <QCache>
#include <QPaintDevice>
#include <QMutex>
#include <QThread>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentMap>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <vector>

namespace wp {

namespace {

    // Width, in picture pixels, of the edge that covers seams between fills.
    constexpr double kSeam = 0.7;

    // Whether another fill reaches up to this one.
    bool hasNeighbour(const QVector<FillRegion> &fills, qsizetype i)
    {
        // Looking through very many would cost more than the edges do.
        if (fills.size() > 64)
            return true;
        const QRectF box = fills[i].path.controlPointRect().adjusted(-.5, -.5, .5, .5);
        for (qsizetype j = 0; j < fills.size(); ++j)
            if (j != i && box.intersects(fills[j].path.controlPointRect()))
                return true;
        return false;
    }

    // Rounds a (possibly NaN / huge, from untrusted JSON) double into [lo, hi] without UB.
    inline int safeRound(double v, int lo, int hi)
    {
        if (!(v == v))
            return lo;
        return int(std::lround(std::clamp(v, double(lo), double(hi))));
    }

    // Stroke outlines are expensive to build; cache them by stroke content.
    quint64 strokeKey(const VectorStroke &s)
    {
        // Hash the fields, not the bytes: StrokePoint has padding.
        size_t h = 0;
        for (const StrokePoint &pt : s.points)
            h = qHashMulti(h, pt.pos.x(), pt.pos.y(), pt.pressure, pt.tiltX, pt.tiltY);
        h = qHashMulti(
            h, s.width, s.minWidth, int(s.type), s.closed, s.smooth, int(s.cap), int(s.join));
        return quint64(h) ^ (quint64(s.points.size()) << 48);
    }

    // Parallel rendering state. Each band task owns a slot with its own
    // caches: QPainterPath caches data lazily inside its shared part (bounds,
    // the vector-path converter), so a path read by several threads at once
    // is a data race. A task always takes the same bands, so its caches hold
    // the paths of its own part of the image.
    struct BandSlot {
        QCache<quint64, QPainterPath> outlines { 20000 };
        QCache<quint64, QPainterPath> fills { 10000 };
    };

    // Conservative local bounds of the parts of one ArtContent, computed on
    // the calling thread before the bands start so that bands can skip what
    // they do not cover without hashing or building outlines.
    struct ArtBounds {
        QRectF all;
        QVector<QRectF> strokes;
        QVector<QRectF> fills;
    };
    using BoundsTable = QHash<const ArtContent *, ArtBounds>;

    thread_local BandSlot *t_slot = nullptr; // Set while a band task paints
    thread_local const BoundsTable *t_bounds = nullptr;

    // Everything modifiedOutline() reads. Age only counts while it moves the
    // outline, so still dashed or thickened lines hit the cache on every frame.
    quint64 modifiedKey(const VectorStroke &s, int age)
    {
        const auto &m = s.modifiers;
        const int boilPhase = m.boil > 0 && age >= std::max(1, m.boilStep)
            ? age / std::max(1, m.boilStep)
            : 0;
        const int buildAge = age >= 0 && m.buildFrames > 1 && age + 1 < m.buildFrames ? age : -1;
        const size_t h = qHashMulti(size_t(strokeKey(s)), m.thickness, m.dash, m.gap, m.boil,
            boilPhase, boilPhase ? quint64(s.uid) : quint64(0), m.buildFrames, buildAge);
        return quint64(h);
    }

    const QPainterPath &cachedOutline(const VectorStroke &s, int age)
    {
        thread_local QCache<quint64, QPainterPath> serialCache(40000);
        QCache<quint64, QPainterPath> &cache = t_slot ? t_slot->outlines : serialCache;
        const bool modified = s.modifiers.changesOutline();
        const quint64 key = modified ? modifiedKey(s, age) : strokeKey(s);
        if (QPainterPath *p = cache.object(key))
            return *p;
        auto *path = new QPainterPath(
            modified ? geom::modifiedOutline(s, age) : geom::strokeOutline(s));
        cache.insert(key, path, 1);
        return *cache.object(key);
    }

    // The fill path to draw: the shared one on the serial path, a deep copy
    // owned by the band task otherwise.
    const QPainterPath &bandSafePath(const QPainterPath &shared)
    {
        if (!t_slot)
            return shared;
        const int n = shared.elementCount();
        size_t h = qHash(int(shared.fillRule()));
        for (int i = 0; i < n; ++i) {
            const QPainterPath::Element e = shared.elementAt(i);
            h = qHashMulti(h, e.x, e.y, int(e.type));
        }
        const quint64 key = quint64(h) ^ (quint64(n) << 40);
        if (QPainterPath *p = t_slot->fills.object(key))
            return *p;
        auto *copy = new QPainterPath;
        copy->setFillRule(shared.fillRule());
        copy->addPath(shared);
        t_slot->fills.insert(key, copy, 1);
        return *t_slot->fills.object(key);
    }

    // Bounds of a stroke's outline from its points, without building it:
    // half the width, plus room for joins/caps and for smoothing, whose
    // curve can leave the points' box by part of a segment.
    QRectF strokeBounds(const VectorStroke &s)
    {
        if (s.points.isEmpty())
            return {};
        double minX = s.points[0].pos.x(), maxX = minX;
        double minY = s.points[0].pos.y(), maxY = minY;
        double longest = 0;
        for (int i = 0; i < s.points.size(); ++i) {
            const QPointF p = s.points[i].pos;
            minX = std::min(minX, p.x());
            maxX = std::max(maxX, p.x());
            minY = std::min(minY, p.y());
            maxY = std::max(maxY, p.y());
            if (i > 0) {
                const QPointF d = p - s.points[i - 1].pos;
                longest = std::max(longest, d.x() * d.x() + d.y() * d.y());
            }
        }
        // Half the width plus as much again for miter joins; smoothing stays
        // within a third of a segment of the points (Catmull-Rom handles).
        const double pad
            = s.modifiers.thickness * std::max<double>(s.width, s.minWidth)
            + std::sqrt(longest) * 0.5 + 1.0 + 3 * s.modifiers.boil;
        return QRectF(QPointF(minX - pad, minY - pad), QPointF(maxX + pad, maxY + pad));
    }

    // Control-point box of a path: contains the path, and reading elements
    // does not touch the path's lazily filled caches.
    QRectF controlBounds(const QPainterPath &path)
    {
        const int n = path.elementCount();
        if (n == 0)
            return {};
        QPainterPath::Element e = path.elementAt(0);
        double minX = e.x, maxX = e.x, minY = e.y, maxY = e.y;
        for (int i = 1; i < n; ++i) {
            e = path.elementAt(i);
            minX = std::min(minX, e.x);
            maxX = std::max(maxX, e.x);
            minY = std::min(minY, e.y);
            maxY = std::max(maxY, e.y);
        }
        return QRectF(QPointF(minX, minY), QPointF(maxX, maxY));
    }

    void addArtBounds(BoundsTable &table, const ArtContent &art)
    {
        if (art.isEmpty() || table.contains(&art))
            return;
        ArtBounds b;
        b.strokes.reserve(art.strokes.size());
        for (const VectorStroke &s : art.strokes) {
            b.strokes.push_back(strokeBounds(s));
            b.all |= b.strokes.back();
        }
        b.fills.reserve(art.fills.size());
        for (const FillRegion &f : art.fills) {
            b.fills.push_back(controlBounds(f.path));
            b.all |= b.fills.back();
        }
        if (!art.bitmap.isNull())
            b.all |= art.bitmap.bounds();
        table.insert(&art, std::move(b));
    }

    // Share the coloured tooth between strokes, then phase it in drawing space.
    // Rendering out of order (scrubbing, parallel exports) needs no playback state.
    QBrush pencilGrain(const VectorStroke &s, QColor colour, int age)
    {
        const auto &m = s.modifiers;
        constexpr int size = 64;
        const int strength = qRound(m.grain * 255);
        const quint64 key = (quint64(colour.rgba()) << 8) | strength;
        static thread_local QCache<quint64, QImage> tiles(32);
        auto *tile = tiles.object(key);
        if (!tile) {
            tile = new QImage(size, size, QImage::Format_ARGB32_Premultiplied);
            if (tile->isNull()) {
                delete tile;
                return QBrush(colour);
            }
            for (int y = 0; y < size; ++y) {
                auto *line = reinterpret_cast<QRgb *>(tile->scanLine(y));
                for (int x = 0; x < size; ++x) {
                    const double tooth = fx::unit(fx::hash2(x, y));
                    const double streak = fx::unit(fx::hash2((x + y) % size, y / 4, 1));
                    const double loss = (.75 * tooth + .25 * streak) * strength / 255.;
                    const int alpha = qRound(colour.alpha() * (1 - loss));
                    line[x] = qPremultiply(qRgba(colour.red(), colour.green(), colour.blue(), alpha));
                }
            }
            tiles.insert(key, tile);
        }
        const auto seed = fx::hash32(uint32_t(s.uid) ^ uint32_t(s.uid >> 32));
        const auto phase = uint32_t(std::max(0, age) / std::max(1, m.grainStep));
        const auto offset = fx::hash32(seed + phase);
        QBrush brush(*tile);
        QTransform transform;
        transform.scale(m.grainScale, m.grainScale);
        transform.translate(offset % size, ((offset >> 8) % (size / 2)) * 2 + phase % 2);
        brush.setTransform(transform);
        return brush;
    }

    QColor withAlpha(QColor c, double opacity)
    {
        c.setAlphaF(float(std::clamp(c.alphaF() * opacity, 0.0, 1.0)));
        return c;
    }

    double transformScale(const QTransform &t)
    {
        return std::sqrt(std::abs(t.determinant()));
    }

    // Bitmap with the colour override applied, remembered per thread: the
    // source image and the map decide the key.
    std::atomic<unsigned> g_threadCacheGeneration { 0 };

    const QImage &overriddenBitmap(const QImage &src, const ColorOverrideMap &map)
    {
        thread_local QCache<quint64, QImage> cache(96 * 1024 * 1024);
        thread_local unsigned cacheGeneration = 0;
        const unsigned gen = g_threadCacheGeneration.load(std::memory_order_relaxed);
        if (cacheGeneration != gen) {
            cache.clear();
            cacheGeneration = gen;
        }
        size_t h = qHashMulti(size_t(src.cacheKey()), map.tolerance);
        for (const ColorOverrideMap::BitmapPair &bp : map.bitmap)
            h = qHashMulti(h, bp.from, bp.to.rgba());
        const quint64 key = quint64(h);
        if (QImage *hit = cache.object(key))
            return *hit;
        auto *img = new QImage(map.remapBitmap(src));
        const int cost = int(std::min<qsizetype>(img->sizeInBytes(), 90 * 1024 * 1024));
        cache.insert(key, img, cost);
        if (QImage *stored = cache.object(key))
            return *stored;
        thread_local QImage fallback;
        fallback = map.remapBitmap(src);
        return fallback;
    }

    // Onion skins draw the same bitmaps in the same colour on every repaint.
    QImage tintedBitmap(const QImage &src, const QColor &tint)
    {
        thread_local QCache<quint64, QImage> cache(96 * 1024 * 1024);
        thread_local unsigned cacheGeneration = 0;
        const unsigned gen = g_threadCacheGeneration.load(std::memory_order_relaxed);
        if (cacheGeneration != gen) {
            cache.clear();
            cacheGeneration = gen;
        }
        const quint64 key = quint64(qHashMulti(size_t(src.cacheKey()), quint64(tint.rgba64())));
        if (const QImage *hit = cache.object(key))
            return *hit;
        QImage tinted = src;
        QPainter p(&tinted);
        p.setCompositionMode(QPainter::CompositionMode_SourceIn);
        p.fillRect(tinted.rect(), tint);
        p.end();
        cache.insert(key, new QImage(tinted),
            int(std::min<qsizetype>(tinted.sizeInBytes(), 90 * 1024 * 1024)));
        return tinted;
    }

} // namespace

QColor Renderer::checkFillColour(int index, int salt)
{
    const double golden = 0.6180339887498949;
    double hue = std::fmod(double(index) * golden + double(salt) * 0.37, 1.0);
    if (hue < 0)
        hue += 1.0;
    static const double values[3] = { 0.95, 0.72, 0.85 };
    return QColor::fromHsvF(hue, 0.8, values[((index % 3) + 3) % 3]);
}

namespace {

// Every distinct colour of an image in its own flat colour (alpha kept).
QImage flatColoured(const QImage &src, int salt)
{
    QImage img = src.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < img.height(); ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            const int a = qAlpha(row[x]);
            if (!a)
                continue;
            const QRgb u = qUnpremultiply(row[x]);
            const quint32 h = (quint32(qRed(u)) * 73856093u) ^ (quint32(qGreen(u)) * 19349663u)
                ^ (quint32(qBlue(u)) * 83492791u);
            const QColor c = Renderer::checkFillColour(int(h % 4096u), salt);
            row[x] = qPremultiply(qRgba(c.red(), c.green(), c.blue(), a));
        }
    }
    return img;
}

bool isCheckDrawingMode(CheckView v)
{
    return v == CheckView::Gap || v == CheckView::Fill || v == CheckView::Ink
        || v == CheckView::Paint;
}

// Ink art layers hold lines (Line, Overlay); the others hold paint.
bool isInkArtLayer(int i)
{
    return ArtLayer(i) == ArtLayer::Line || ArtLayer(i) == ArtLayer::Overlay;
}

// Draws a cel for a check view: Ink (strokes and line bitmaps in one colour),
// Paint (fills and paint bitmaps), Fill (each fill flat, distinct), Gap (normal
// picture; the gaps are marked afterwards).
void drawCheckCel(QPainter &p, const Layer &layer, const Drawing &drawing,
    const PaletteList &palettes, CheckView view)
{
    for (int i = 0; i < kArtLayerCount; ++i) {
        DrawingStyle s;
        const bool ink = isInkArtLayer(i);
        switch (view) {
        case CheckView::Ink:
            s.tint = Renderer::checkInkColour();
            s.skipFills = true;
            s.skipStrokes = !ink;
            s.skipBitmap = !ink;
            break;
        case CheckView::Paint:
            s.skipStrokes = true;
            s.skipBitmap = ink;
            break;
        case CheckView::Fill:
            s.skipStrokes = true;
            s.skipBitmap = ink;
            s.flatFills = true;
            s.flatSalt = i;
            break;
        default:
            break;
        }
        Renderer::drawArt(p, drawing.art[size_t(i)], palettes, s);
        for (const SubLayerDef &def : layer.subLayers) {
            if (int(def.anchor) != i || !def.visible || def.role == SubLayerDef::Role::Notes
                || def.role == SubLayerDef::Role::ColorizeMask)
                continue;
            auto it = drawing.subArt.find(def.uid);
            if (it == drawing.subArt.end() || it->second.isEmpty())
                continue;
            DrawingStyle ss = s;
            ss.opacity *= std::clamp(def.opacity, 0.0, 1.0);
            ss.flatSalt = s.flatSalt + 8 + int(def.uid % 64);
            Renderer::drawArt(p, it->second, palettes, ss);
        }
    }
}

} // namespace

int Renderer::markEnclosedGaps(QImage &image, bool highlight)
{
    if (image.isNull())
        return 0;
    if (image.format() != QImage::Format_ARGB32_Premultiplied)
        image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const qint64 w = image.width();
    const qint64 h = image.height();
    constexpr int kOpaque = 8;
    std::vector<uint8_t> outside(size_t(w * h), 0);
    auto clear = [&](qint64 x, qint64 y) {
        return qAlpha(reinterpret_cast<const QRgb *>(image.constScanLine(int(y)))[x]) < kOpaque;
    };
    std::vector<int64_t> stack;
    auto seed = [&](qint64 x, qint64 y) {
        const size_t i = size_t(y * w + x);
        if (!outside[i] && clear(x, y)) {
            outside[i] = 1;
            stack.push_back(int64_t(i));
        }
    };
    for (qint64 x = 0; x < w; ++x) {
        seed(x, 0);
        seed(x, h - 1);
    }
    for (qint64 y = 0; y < h; ++y) {
        seed(0, y);
        seed(w - 1, y);
    }
    while (!stack.empty()) {
        const int64_t i = stack.back();
        stack.pop_back();
        const qint64 x = i % w;
        const qint64 y = i / w;
        if (x > 0)
            seed(x - 1, y);
        if (x + 1 < w)
            seed(x + 1, y);
        if (y > 0)
            seed(x, y - 1);
        if (y + 1 < h)
            seed(x, y + 1);
    }
    int count = 0;
    const QRgb mark = qPremultiply(checkGapColour().rgba());
    for (qint64 y = 0; y < h; ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(image.scanLine(int(y)));
        for (qint64 x = 0; x < w; ++x) {
            if (outside[size_t(y * w + x)] || qAlpha(row[x]) >= kOpaque)
                continue;
            ++count;
            if (highlight)
                row[x] = mark;
        }
    }
    return count;
}

void Renderer::paintCheckBackground(
    QPainter &p, const QPolygonF &area, CheckView view, const QColor &sceneBackground)
{
    p.save();
    p.setPen(Qt::NoPen);
    if (view == CheckView::BlackBackground) {
        p.setBrush(Qt::black);
    } else if (view == CheckView::Transparency) {
        QImage tile(16, 16, QImage::Format_RGB32);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x)
                tile.setPixel(x, y, ((x / 8 + y / 8) % 2) ? qRgb(150, 150, 150) : qRgb(215, 215, 215));
        QBrush b(tile);
        bool ok = false;
        const QTransform inv = p.transform().inverted(&ok);
        if (ok)
            b.setTransform(inv);
        p.setBrush(b);
    } else {
        p.setBrush(sceneBackground);
    }
    p.drawPolygon(area);
    p.restore();
}

void Renderer::clearThreadCaches()
{
    g_threadCacheGeneration.fetch_add(1, std::memory_order_relaxed);
}

void Renderer::drawArt(
    QPainter &p, const ArtContent &art, const PaletteList &palettes, const DrawingStyle &style)
{
    if (style.opacity <= 0.001 || art.isEmpty())
        return;
    // With a clip (parallel bands set one), skip what lies outside it: Qt
    // only rejects paths outside the whole device, so every band would
    // otherwise rasterise every path. The margin absorbs rounding.
    QRectF visible;
    if (p.hasClipping()) {
        const QTransform &xf = p.combinedTransform();
        const double unitsPerPixel = 1.0 / std::max(1e-9, std::sqrt(std::abs(xf.determinant())));
        const double m = 2.0 * unitsPerPixel;
        visible = p.clipBoundingRect().adjusted(-m, -m, m, m);
    }
    auto outside = [&visible](const QRectF &r) {
        return !visible.isNull() && !visible.intersects(r);
    };
    // Precomputed bounds (parallel bands) let us skip parts before hashing
    // or building them.
    const ArtBounds *bounds = nullptr;
    if (!visible.isNull() && t_bounds) {
        const auto it = t_bounds->constFind(&art);
        if (it != t_bounds->cend()) {
            bounds = &*it;
            if (outside(bounds->all))
                return;
        }
    }

    // The colour (or swatch) an art colour id is drawn with.
    struct Resolved {
        ColorId id;
        std::optional<QColor> fixed;
    };
    auto resolveColor = [&style](ColorId id) {
        Resolved r { id, std::nullopt };
        if (style.colorOverride) {
            const auto it = style.colorOverride->byId.constFind(id);
            if (it != style.colorOverride->byId.cend()) {
                if (it->toId)
                    r.id = it->toId;
                else
                    r.fixed = it->color;
            }
        }
        return r;
    };

    p.save();
    p.setPen(Qt::NoPen);

    if (!style.outlineOnly && !style.skipBitmap && !art.bitmap.isNull()
        && !outside(art.bitmap.bounds())) {
        const qreal bitmapSavedOpacity = p.opacity();
        p.setOpacity(bitmapSavedOpacity * style.opacity);
        QImage flatImage;
        if (style.flatFills)
            flatImage = flatColoured(art.bitmap.image(), style.flatSalt);
        const QImage &bitmapImage = style.flatFills ? flatImage
            : style.colorOverride && style.colorOverride->remapsBitmaps()
            ? overriddenBitmap(art.bitmap.image(), *style.colorOverride)
            : art.bitmap.image();
        if (style.tint) {
            p.drawImage(art.bitmap.bounds(), tintedBitmap(bitmapImage, *style.tint));
        } else {
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            p.drawImage(art.bitmap.bounds(), bitmapImage);
        }
        p.setOpacity(bitmapSavedOpacity);
    }

    if (!style.outlineOnly && !style.skipFills) {
        for (qsizetype i = 0; i < art.fills.size(); ++i) {
            const FillRegion &fill = art.fills[i];
            if (bounds && outside(bounds->fills[i]))
                continue;
            const QPainterPath &path = bandSafePath(fill.path);
            if (outside(path.controlPointRect())) // Exact box, cached per copy
                continue;
            if (style.flatFills)
                p.setBrush(withAlpha(checkFillColour(int(i), style.flatSalt), style.opacity));
            else if (style.tint)
                p.setBrush(withAlpha(*style.tint, style.opacity));
            else {
                const Resolved rc = resolveColor(fill.color);
                QBrush b = !fill.gradient.isNull() ? fill.gradient.brush(path.boundingRect())
                    : rc.fixed                     ? QBrush(*rc.fixed)
                                                   : palettes.brushOf(rc.id, path.boundingRect());
                if (style.opacity < 1.0) {
                    if (b.style() == Qt::SolidPattern)
                        b.setColor(withAlpha(b.color(), style.opacity));
                }
                p.setBrush(b);
            }
            // Where two smooth edges meet, both cover their pixels only in part
            // and the ground shows through as a hair line. Opaque neighbours
            // therefore reach a little further than their outline.
            const bool meet = style.opacity >= 1.0 && p.opacity() >= 1.0 && p.brush().isOpaque()
                && hasNeighbour(art.fills, i);
            if (meet) {
                QPen edge(p.brush(), kSeam);
                edge.setCosmetic(true);
                p.setPen(edge);
            }
            if (style.opacity < 1.0 && !style.tint && p.brush().style() != Qt::SolidPattern) {
                const qreal savedOpacity = p.opacity();
                p.setOpacity(savedOpacity * style.opacity);
                p.drawPath(path);
                p.setOpacity(savedOpacity);
            } else {
                p.drawPath(path);
            }
            if (meet)
                p.setPen(Qt::NoPen);
        }
    }

    int age = -1;
    for (qsizetype i = 0; i < art.strokes.size() && !style.skipStrokes; ++i) {
        const VectorStroke &s = art.strokes[i];
        if (bounds && outside(bounds->strokes[i]))
            continue;
        if (s.type == StrokeType::Invisible) {
            if (style.showInvisible) {
                QPen pen(QColor(0, 160, 255), 0, Qt::DashLine);
                pen.setCosmetic(true);
                p.setPen(pen);
                p.setBrush(Qt::NoBrush);
                p.drawPath(geom::centerlinePath(s.points, s.closed, s.smooth));
                p.setPen(Qt::NoPen);
            }
            continue;
        }
        if (s.modifiers.animated() && age < 0 && style.timingLayer && style.frame >= 0)
            age = style.frame - style.timingLayer->exposureStart(style.frame);
        const QPainterPath &outline = cachedOutline(s, age);
        if (outside(outline.controlPointRect())) // Exact box, cached per outline
            continue;
        const Resolved rc = resolveColor(s.color);
        QColor c = style.tint ? *style.tint : (rc.fixed ? *rc.fixed : palettes.colorOf(rc.id));
        if (!style.tint && !rc.fixed) {
            if (const Swatch *sw = palettes.resolve(rc.id);
                sw && sw->type != Swatch::Type::Solid) {
                QBrush b = sw->brush(outline.boundingRect());
                const qreal savedOpacity = p.opacity();
                p.setOpacity(savedOpacity * style.opacity * s.opacity);
                p.setBrush(b);
                p.drawPath(outline);
                p.setOpacity(savedOpacity); // Dividing back would zero it for opacity ~ 0
                continue;
            }
        }
        const auto colour = withAlpha(c, style.opacity * s.opacity);
        p.setBrush(s.modifiers.grain > 0 ? pencilGrain(s, colour, age) : QBrush(colour));
        p.drawPath(outline);
    }
    p.restore();
}

void Renderer::drawDrawing(
    QPainter &p, const Drawing &drawing, const PaletteList &palettes, const DrawingStyle &style)
{
    for (int i = 0; i < kArtLayerCount; ++i)
        if (style.artVisible[size_t(i)])
            drawArt(p, drawing.art[size_t(i)], palettes, style);
}

void Renderer::drawCel(QPainter &p, const Layer &layer, const Drawing &sourceDrawing,
    const PaletteList &palettes, const DrawingStyle &style, bool output, bool includeRoughs,
    std::optional<ArtLayer> focusArt)
{
    const int at = style.rigFrame >= 0 ? style.rigFrame : style.frame;
    std::optional<Drawing> posed;
    if (at >= 0 && (layer.rig || (layer.parent && layer.parent->rig))) {
        QRectF clip;
        if (style.wrapTile.isNull())
            clip = p.combinedTransform().inverted().mapRect(QRectF(0, 0, p.device()->width(), p.device()->height()));
        posed = rig::bend(layer, sourceDrawing, at, clip);
    }
    const Drawing &drawing = posed ? *posed : sourceDrawing;
    if (!style.wrapTile.isNull() && !output && style.wrapTile.width() > 0
        && style.wrapTile.height() > 0) {
        const QRectF tile = style.wrapTile;
        DrawingStyle plain = style;
        plain.wrapTile = QRectF();
        bool invertible = false;
        const QTransform inv = p.worldTransform().inverted(&invertible);
        if (invertible) {
            QRectF window = QRectF(p.window());
            if (p.hasClipping())
                window = window.intersected(p.clipBoundingRect());
            const QRectF vis = inv.mapRect(window);
            auto cellRange = [](double lo, double hi, double origin, double size, int &a, int &b) {
                a = int(std::floor((lo - origin) / size));
                b = int(std::floor((hi - origin) / size));
                b = std::min(b, a + 63); // Safety cap: 64 cells per axis (4096 in all)
            };
            int i0, i1, j0, j1;
            cellRange(vis.left(), vis.right(), tile.left(), tile.width(), i0, i1);
            cellRange(vis.top(), vis.bottom(), tile.top(), tile.height(), j0, j1);
            for (int j = j0; j <= j1; ++j) {
                for (int i = i0; i <= i1; ++i) {
                    p.save();
                    p.translate(i * tile.width(), j * tile.height());
                    p.setClipRect(tile, Qt::IntersectClip);
                    drawCel(p, layer, sourceDrawing, palettes, plain, output, includeRoughs, focusArt);
                    p.restore();
                }
            }
        }
        return;
    }
    for (int i = 0; i < kArtLayerCount; ++i) {
        DrawingStyle s = style;
        s.timingLayer = &layer;
        if (focusArt && ArtLayer(i) != *focusArt)
            s.opacity *= 0.35;
        if (style.artVisible[size_t(i)])
            drawArt(p, drawing.art[size_t(i)], palettes, s);
        // Sub-layers anchored on this art layer, back to front.
        for (const SubLayerDef &def : layer.subLayers) {
            if (int(def.anchor) != i || !def.visible)
                continue;
            if (output
                && (def.role == SubLayerDef::Role::Notes
                    || def.role == SubLayerDef::Role::ColorizeMask
                    || (def.role == SubLayerDef::Role::Rough && !includeRoughs)))
                continue;
            auto it = drawing.subArt.find(def.uid);
            if (it == drawing.subArt.end() || it->second.isEmpty())
                continue;
            DrawingStyle ss = s;
            ss.opacity *= std::clamp(def.opacity, 0.0, 1.0);
            drawArt(p, it->second, palettes, ss);
        }
    }
}

namespace {

    QSize devicePixelSize(QPaintDevice *device)
    {
        if (!device)
            return {};
        if (device->devType() == QInternal::Image)
            return static_cast<QImage *>(device)->size();
        const qreal dpr = device->devicePixelRatioF();
        return QSize(int(device->width() * dpr), int(device->height() * dpr));
    }

    bool canComposite(QPaintDevice *device)
    {
        return device && device->width() > 0
            && (device->devType() == QInternal::Image || device->devType() == QInternal::Widget);
    }

    // Effects that need an offscreen image. Colour Override does not: it
    // changes the colours the layer is drawn with.
    bool hasEnabledEffects(const Layer &l)
    {
        if (l.tint.isValid())
            return true;
        return std::any_of(l.effects.begin(), l.effects.end(), [&l](const LayerEffect &e) {
            // A cel applies unmasked Colour Override while drawing; a group, peg,
            // adjustment layer, or any masked Colour Override runs in applyLayerEffects.
            return e.enabled
                && (e.type != LayerEffect::Type::ColourOverride || l.type != LayerType::Drawing
                    || e.hasActiveMask());
        });
    }

} // namespace

namespace {

    QImage blankLike(QPaintDevice *device)
    {
        QImage img(devicePixelSize(device), QImage::Format_ARGB32_Premultiplied);
        img.setDevicePixelRatio(device->devicePixelRatioF());
        img.fill(Qt::transparent);
        return img;
    }

    // Keeps the pixels of `img` where the mask reveals them.
    void applyMask(QImage &img, const LayerMask &mask, const QTransform &maskToDevice)
    {
        QImage m(img.size(), QImage::Format_ARGB32_Premultiplied);
        m.setDevicePixelRatio(img.devicePixelRatio());
        m.fill(mask.outsideVisible ? QColor(Qt::white) : QColor(Qt::transparent));
        const BitmapCanvas &b = mask.art.bitmap;
        if (!b.isNull()) {
            // Marked pixels hide a reveal-all mask and reveal a hide-all one.
            QPainter mp(&m);
            mp.setRenderHint(QPainter::SmoothPixmapTransform, true);
            mp.setTransform(maskToDevice);
            mp.setCompositionMode(mask.outsideVisible ? QPainter::CompositionMode_DestinationOut
                                                      : QPainter::CompositionMode_SourceOver);
            mp.drawImage(b.bounds(), b.image());
        }
        QPainter ip(&img);
        ip.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        ip.drawImage(QPointF(0, 0), m);
    }

    // Blends `after` (filtered) with `before` (pre-effect) according to a
    // per-effect filter mask (G166): coverage 0 preserves exact `before`
    // pixels, coverage 1 keeps exact `after`, and intermediate values blend
    // linearly in premultiplied RGBA without alpha haloing.
    void blendWithMask(
        QImage &after, const QImage &before, const LayerMask &mask, const QTransform &maskToDevice)
    {
        if (after.isNull() || before.isNull() || after.size() != before.size())
            return;
        if (after.format() != QImage::Format_ARGB32_Premultiplied)
            after = after.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        const QImage src = before.format() == QImage::Format_ARGB32_Premultiplied
            ? before
            : before.convertToFormat(QImage::Format_ARGB32_Premultiplied);

        QImage cov(after.size(), QImage::Format_ARGB32_Premultiplied);
        cov.setDevicePixelRatio(after.devicePixelRatio());
        cov.fill(Qt::white);
        applyMask(cov, mask, maskToDevice);

        uchar *const rows = after.bits(); // Detaches here, not in the threads
        const qsizetype stride = after.bytesPerLine();
        const int width = after.width();
        fx::parallelRows(after.height(), [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                QRgb *a = reinterpret_cast<QRgb *>(rows + y * stride);
                const QRgb *b = reinterpret_cast<const QRgb *>(src.constScanLine(y));
                const QRgb *c = reinterpret_cast<const QRgb *>(cov.constScanLine(y));
                for (int x = 0; x < width; ++x) {
                    const int ca = qAlpha(c[x]);
                    if (ca == 0) {
                        a[x] = b[x];
                        continue;
                    }
                    if (ca == 255)
                        continue;
                    const double t = ca / 255.0;
                    auto mix = [&](int from, int to) {
                        return std::clamp(int(std::lround(from + (to - from) * t)), 0, 255);
                    };
                    const int al = mix(qAlpha(b[x]), qAlpha(a[x]));
                    a[x] = qRgba(std::min(mix(qRed(b[x]), qRed(a[x])), al),
                        std::min(mix(qGreen(b[x]), qGreen(a[x])), al),
                        std::min(mix(qBlue(b[x]), qBlue(a[x])), al), al);
                }
            }
        });
    }

    // Blends the adjusted image `adjusted` back towards `before` by `amount`
    // (the layer's opacity) and its mask, per pixel on premultiplied values: a
    // linear mix, so semi-transparent pixels do not gain alpha the way a
    // source-over of the adjusted image would.
    void mixAdjusted(QImage &adjusted, const QImage &before, double amount, const Layer &adj,
        int frame, const QTransform &stageToDevice)
    {
        amount = std::clamp(amount, 0.0, 1.0);
        const bool masked = adj.hasActiveMask();
        if (amount >= 0.999 && !masked)
            return;
        if (adjusted.size() != before.size() || adjusted.format() != before.format()
            || adjusted.format() != QImage::Format_ARGB32_Premultiplied)
            return;
        QImage cov;
        if (masked) {
            cov = QImage(adjusted.size(), QImage::Format_ARGB32_Premultiplied);
            cov.setDevicePixelRatio(adjusted.devicePixelRatio());
            cov.fill(Qt::white);
            applyMask(cov, *adj.mask,
                (adj.mask->linked ? adj.worldTransform(frame) : QTransform()) * stageToDevice);
        }
        uchar *const rows = adjusted.bits(); // Detaches here, not in the threads
        const qsizetype stride = adjusted.bytesPerLine();
        const int width = adjusted.width();
        fx::parallelRows(adjusted.height(), [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                QRgb *a = reinterpret_cast<QRgb *>(rows + y * stride);
                const QRgb *b = reinterpret_cast<const QRgb *>(before.constScanLine(y));
                const QRgb *c
                    = masked ? reinterpret_cast<const QRgb *>(cov.constScanLine(y)) : nullptr;
                for (int x = 0; x < width; ++x) {
                    const double t = amount * (c ? qAlpha(c[x]) / 255.0 : 1.0);
                    auto mix = [&](int from, int to) {
                        return std::clamp(int(std::lround(from + (to - from) * t)), 0, 255);
                    };
                    const int al = mix(qAlpha(b[x]), qAlpha(a[x]));
                    a[x] = qRgba(std::min(mix(qRed(b[x]), qRed(a[x])), al),
                        std::min(mix(qGreen(b[x]), qGreen(a[x])), al),
                        std::min(mix(qBlue(b[x]), qBlue(a[x])), al), al);
                }
            }
        });
    }

    // Clipped onto a base drawn with it (Renderer::drawClipGroup).
    bool isClipped(const Layer &l)
    {
        return l.clipToBelow && l.clipBase();
    }

    bool skippedInOutput(const Layer &l, const Renderer::Options &o)
    {
        // Selection stores never draw; drafts and director corrections stay out of output.
        return l.selectionStore || (o.output && (l.draft || (l.correction && !o.includeCorrections)));
    }

    double focusFactor(const Layer &l, const Renderer::Options &o)
    {
        const double dim = o.lit && !l.isContainer() && !o.lit(l) ? o.unlitOpacity : 1.0;
        return o.focusLayer && l.uid != o.focusLayer ? o.otherLayersOpacity * dim : dim;
    }

    // True when the view filter lets any leaf layer at or under `l` through (always
    // true without a filter). A container whose own effects, mask or blend are
    // applied on an image that holds none of the chosen layers would apply them
    // once per layer range of the run cache / bands (Vignette, FilmGrain...).
    bool filterReaches(const Layer &l, const std::function<bool(const Layer &)> &filter)
    {
        if (!filter)
            return true;
        if (!l.isContainer())
            return filter(l);
        for (const auto &c : l.children)
            if (filterReaches(*c, filter))
                return true;
        return false;
    }

    bool hasActiveAdjustment(const Layer &container, bool ignoreVisibility = false)
    {
        for (const auto &c : container.children)
            if ((c->visible || ignoreVisibility) && c->type == LayerType::Adjustment && hasEnabledEffects(*c)
                && !isClipped(*c))
                return true;
        return false;
    }

    const PaletteList &palettesOf(const Scene &scene, const Renderer::Options &o)
    {
        return o.palettes ? *o.palettes : scene.palettes;
    }

} // namespace

QImage Renderer::renderIsolated(
    QPainter &p, const Scene &scene, const Layer &layer, int frame, const Options &options)
{
    QPaintDevice *device = p.device();
    if (!(layer.visible || options.ignoreVisibility)
        || (skippedInOutput(layer, options) && !options.ignoreVisibility) || !canComposite(device))
        return {};
    const QTransform stageToDevice = p.transform();
    const qreal dpr = device->devicePixelRatioF();
    QImage img;
    if (layer.isContainer()) {
        const double own = layer.worldOpacity(frame);
        if (own <= 0.001)
            return {};
        img = blankLike(device);
        {
            QPainter ap(&img);
            ap.setRenderHints(p.renderHints());
            ap.setTransform(stageToDevice);
            drawChildren(ap, scene, layer, frame, options, 1.0 / own, &img);
        }
        if (options.applyEffects) {
            const double ppu = std::sqrt(std::abs(stageToDevice.determinant())) * dpr;
            applyLayerEffects(img, layer, scene, frame, options, stageToDevice, p.renderHints(), ppu);
        }
    } else if (layer.type == LayerType::Generator) {
        if (options.filter && !options.filter(layer))
            return {};
        img = blankLike(device);
        {
            QPainter gp(&img);
            gp.setRenderHints(p.renderHints());
            gp.setTransform(stageToDevice);
            const QPolygonF area = scene.cameraMatrixAt(frame).map(QPolygonF(scene.cameraRect()));
            renderGenerator(gp, scene, layer, frame, area);
        }
        if (options.applyEffects) {
            const double ppu = std::sqrt(std::abs(stageToDevice.determinant())) * dpr;
            applyLayerEffects(img, layer, scene, frame, options, stageToDevice, p.renderHints(), ppu);
        }
    } else if (layer.type == LayerType::Drawing) {
        if (options.filter && !options.filter(layer))
            return {};
        const int source = options.frameOverrideLayer == layer.uid && options.frameOverride >= 0
            ? options.frameOverride : layer.sourceFrame(frame);
        const Drawing *drawing = layer.drawingAt(source);
        if (!drawing)
            return {};
        const QTransform layerToDevice = layer.worldTransform(frame) * stageToDevice;
        img = blankLike(device);
        {
            QPainter lp(&img);
            lp.setRenderHints(p.renderHints());
            lp.setTransform(layerToDevice);
            DrawingStyle style;
            style.frame = source;
            style.rigFrame = frame;
            style.showInvisible = options.showInvisible;
            if (layer.correction && !options.output)
                style.tint = layer.correction->color;
            ColorOverrideMap overrides;
            if (options.applyEffects) {
                overrides = ColorOverrideMap::of(layer, palettesOf(scene, options));
                if (!overrides.isEmpty())
                    style.colorOverride = &overrides;
            }
            const bool isFocus = options.focusLayer && layer.uid == options.focusLayer;
            if (layer.wrapAround && !options.output)
                style.wrapTile = wrap::tileRect(layer, scene);
            if (isCheckDrawingMode(options.checkView)) {
                auto posed = rig::bend(layer, *drawing, frame);
                drawCheckCel(lp, layer, posed ? *posed : *drawing, palettesOf(scene, options),
                    options.checkView);
            } else
                drawCel(lp, layer, *drawing, palettesOf(scene, options), style, options.output,
                    options.includeRoughs,
                    isFocus ? options.focusArtLayer : std::optional<ArtLayer>());
        }
        if (layer.monochrome && !isCheckDrawingMode(options.checkView))
            thresholdMonochrome(img);
        if (!isCheckDrawingMode(options.checkView))
            if (const auto tone = comic::toneOf(layer))
                comic::applyTone(img, *tone, stageToDevice * QTransform::fromScale(dpr, dpr));
        if (options.checkView == CheckView::Gap)
            markEnclosedGaps(img, true);
        if (options.applyEffects) {
            const double ppu = transformScale(layerToDevice) * dpr;
            applyLayerEffects(img, layer, scene, frame, options, stageToDevice, p.renderHints(), ppu);
        }
    } else if (layer.type == LayerType::Instance) {
        if (options.filter && !options.filter(layer))
            return {};
        img = blankLike(device);
        const QTransform layerToDevice = layer.worldTransform(frame) * stageToDevice;
        {
            QPainter sp(&img);
            sp.setRenderHints(p.renderHints());
            sp.setTransform(layerToDevice);
            drawSymbol(sp, scene, layer, frame, options);
        }
        if (options.applyEffects) {
            const double ppu = transformScale(layerToDevice) * dpr;
            applyLayerEffects(img, layer, scene, frame, options, stageToDevice, p.renderHints(), ppu);
        }
    } else {
        return {}; // Adjustment layers draw nothing themselves
    }
    if (layer.hasActiveMask())
        applyMask(img, *layer.mask,
            (layer.mask->linked ? layer.worldTransform(frame) : QTransform()) * stageToDevice);
    return img;
}

void Renderer::applyLayerMask(
    QImage &img, const Layer &layer, int frame, const QTransform &stageToDevice)
{
    if (!layer.hasActiveMask() || img.isNull())
        return;
    applyMask(img, *layer.mask,
        (layer.mask->linked ? layer.worldTransform(frame) : QTransform()) * stageToDevice);
}

void Renderer::applyLayerEffects(QImage &image, const Layer &owner, const Scene &scene, int frame,
    const Options &options, const QTransform &stageToDevice, QPainter::RenderHints hints,
    double ppu)
{
    const qreal dpr = image.devicePixelRatio();
    const QTransform stageToPixel = stageToDevice * QTransform::fromScale(dpr, dpr);
    // A layer's or folder's own effects stay on its art; adjustment and
    // generator layers cover the whole frame.
    const bool keepAlpha = owner.type == LayerType::Drawing || owner.type == LayerType::Instance
        || owner.isContainer();
    // Matte layers being rendered right now: a matte that reads itself (directly
    // or through another matte) is skipped instead of recursing.
    thread_local std::vector<Uid> active;
    const QVector<LayerEffect> shown = owner.shownEffects();
    for (const LayerEffect &stored : shown) {
        if (!stored.enabled)
            continue;
        LayerEffect moved;
        if (stored.isAnimated())
            moved = stored.at(frame);
        const LayerEffect &e = moved.params.isEmpty() ? stored : moved;
        const bool activeMask = e.hasActiveMask();
        if (activeMask && !e.mask->outsideVisible && e.mask->art.bitmap.isNull())
            continue; // Hide-all filter mask with no painted coverage: effect is a no-op
        const bool needsMaskBlend = activeMask && !e.mask->art.bitmap.isNull();
        const QImage before = needsMaskBlend ? image : QImage();

        if (e.type == LayerEffect::Type::MatteTone) {
            const Uid matteUid = matteLayerOf(e);
            const Layer *matte = matteUid ? scene.findLayer(matteUid) : nullptr;
            if (!matte || matte == &owner
                || std::find(active.begin(), active.end(), matteUid) != active.end()
                || active.size() >= 8)
                continue;
            // The matte is drawn for this purpose even when hidden or a draft;
            // nothing else of the view (filter, light table) applies to it.
            Options mo = options;
            mo.filter = {};
            mo.focusLayer = 0;
            mo.otherLayersOpacity = 1.0;
            mo.ignoreVisibility = true;
            mo.drawBackground = false;
            QImage probe(image.size(), QImage::Format_ARGB32_Premultiplied);
            probe.setDevicePixelRatio(dpr);
            QImage matteImg;
            active.push_back(owner.uid);
            active.push_back(matteUid);
            {
                QPainter mp(&probe);
                mp.setRenderHints(hints);
                mp.setTransform(stageToDevice);
                matteImg = renderIsolated(mp, scene, *matte, frame, mo);
            }
            active.pop_back();
            active.pop_back();
            if (matteImg.isNull())
                continue;
            applyMatteTone(image, matteImg, e, ppu, matte->worldOpacity(frame));
        } else if (e.type == LayerEffect::Type::ColourOverride) {
            // Unmasked Colour Override on Drawing layers ran during drawCel;
            // groups, pegs, adjustments and masked overrides remap here.
            if (owner.type != LayerType::Drawing || activeMask) {
                ColorOverrideMap map;
                map.addEffect(e, scene.palettes);
                if (map.remapsBitmaps() && !image.isNull())
                    image = map.remapBitmap(image);
            }
        } else if (e.type == LayerEffect::Type::PaperTexture
            && e.params.value("followZone").toBool()) {
            const auto localToPixel = owner.worldTransform(frame) * stageToPixel;
            applyEffect(image, e, ppu, frame, &localToPixel, keepAlpha, scene.fps);
        } else {
            applyEffect(image, e, ppu, frame, &stageToPixel, keepAlpha, scene.fps);
        }

        if (needsMaskBlend) {
            blendWithMask(image, before, *e.mask,
                (e.mask->linked ? owner.worldTransform(frame) : QTransform()) * stageToDevice);
        }
    }
}

void Renderer::drawClipGroup(QPainter &p, const Scene &scene, const Layer &parent, size_t baseIndex,
    int frame, const Options &options, double opacityFactor)
{
    const Layer &base = *parent.children[baseIndex];
    if (!(base.visible || options.ignoreVisibility)
        || (skippedInOutput(base, options) && !options.ignoreVisibility))
        return; // A hidden base hides everything clipped to it
    // Clipped layers above the base, bottom to top.
    std::vector<const Layer *> clipped;
    for (size_t j = baseIndex; j-- > 0;) {
        const Layer *c = parent.children[j].get();
        if (!c->clipToBelow)
            break;
        clipped.push_back(c);
    }
    if (!canComposite(p.device())) {
        // No offscreen images on this device: draw them unclipped.
        drawLayer(p, scene, base, frame, options, opacityFactor);
        for (const Layer *c : clipped)
            drawLayer(p, scene, *c, frame, options, opacityFactor);
        return;
    }
    QImage group = renderIsolated(p, scene, base, frame, options);
    if (group.isNull())
        return; // The base shows nothing, so nothing clipped to it shows
    const QImage baseImage = group; // Its alpha bounds the whole group
    const double ppu = std::sqrt(std::abs(p.transform().determinant())) * group.devicePixelRatio();
    for (const Layer *c : clipped) {
        if (!(c->visible || options.ignoreVisibility)
            || (skippedInOutput(*c, options) && !options.ignoreVisibility))
            continue;
        const double own = c->transform.opacityAt(frame);
        if (own <= 0.001)
            continue;
        if (c->type == LayerType::Adjustment) {
            // A clipped adjustment layer changes only its base.
            if (!options.applyEffects || !hasEnabledEffects(*c))
                continue;
            if (options.filter && !options.filter(*c))
                continue;
            const QImage before = group;
            applyLayerEffects(group, *c, scene, frame, options, p.transform(), p.renderHints(), ppu);
            mixAdjusted(group, before, own, *c, frame, p.transform());
            restoreAlpha(group, baseImage);
            continue;
        }
        QImage img = renderIsolated(p, scene, *c, frame, options);
        if (img.isNull())
            continue;
        // Not clipped by the base's alpha here: the clipped layer covers the base at
        // full strength and restoreAlpha() below gives the result the base's alpha
        // (a DestinationIn would scale a semi-transparent base's coverage twice).
        {
            QPainter gp(&group);
            gp.setOpacity(own);
            compositeLayer(gp, std::move(img), c->blend);
        }
        restoreAlpha(group, baseImage);
    }
    // The base's opacity and blend mode apply to the whole clip group.
    const double opacity = base.worldOpacity(frame) * opacityFactor * focusFactor(base, options);
    if (opacity <= 0.001)
        return;
    p.save();
    p.resetTransform();
    p.setOpacity(p.opacity() * opacity);
    compositeLayer(p, std::move(group), base.blend);
    p.restore();
}

void Renderer::drawChildren(QPainter &p, const Scene &scene, const Layer &parent, int frame,
    const Options &options, double opacityFactor, QImage *accumulator)
{
    if (!options.pictures && SymbolPictures::worthIt(parent)) {
        SymbolPictures pictures;
        Options shared = options;
        shared.pictures = &pictures;
        drawChildren(p, scene, parent, frame, shared, opacityFactor, accumulator);
        return;
    }
    // Children are stored front to back; draw back to front.
    const auto order = rig::order(parent, frame);
    for (size_t pos = parent.children.size(); pos-- > 0;) {
        const size_t i = order.isEmpty() ? pos : size_t(order[qsizetype(pos)]);
        drawChild(p, scene, parent, i, frame, options, opacityFactor, accumulator);
    }
}

void Renderer::drawChild(QPainter &p, const Scene &scene, const Layer &parent, size_t i, int frame,
    const Options &options, double opacityFactor, QImage *accumulator)
{
    const Layer &child = *parent.children[i];
    if (isClipped(child))
        return; // Drawn with its base
    if (child.isClipBase()) {
        drawClipGroup(p, scene, parent, i, frame, options, opacityFactor);
        return;
    }
    if (child.type != LayerType::Adjustment || !(child.visible || options.ignoreVisibility)
        || !accumulator) {
        drawLayer(p, scene, child, frame, options, opacityFactor);
        return;
    }
    // Adjustment layer: its effects apply to everything drawn so far.
    if (!options.applyEffects || !hasEnabledEffects(child))
        return;
    if (options.filter && !options.filter(child))
        return; // Another range applies it (once)
    const QTransform t = p.transform();
    const QPainter::RenderHints hints = p.renderHints();
    p.end();
    QImage &acc = *accumulator;
    const QImage before = acc;
    const double ppu = std::sqrt(std::abs(t.determinant())) * acc.devicePixelRatio();
    applyLayerEffects(acc, child, scene, frame, options, t, hints, ppu);
    mixAdjusted(acc, before, child.worldOpacity(frame) * opacityFactor, child, frame, t);
    p.begin(&acc);
    p.setRenderHints(hints);
    p.setTransform(t);
}

void Renderer::drawGenerator(QPainter &p, const Scene &scene, const Layer &layer, int frame,
    const Options &options, double opacityFactor)
{
    if (options.filter && !options.filter(layer))
        return;
    const double opacity = layer.worldOpacity(frame) * opacityFactor * focusFactor(layer, options);
    if (opacity <= 0.001)
        return;
    const bool offscreen = canComposite(p.device())
        && (hasEnabledEffects(layer) || layer.blend != BlendMode::Normal || layer.hasActiveMask());
    if (!offscreen) {
        const QPolygonF area = scene.cameraMatrixAt(frame).map(QPolygonF(scene.cameraRect()));
        p.save();
        p.setOpacity(p.opacity() * opacity);
        p.setCompositionMode(toCompositionMode(layer.blend));
        renderGenerator(p, scene, layer, frame, area);
        p.restore();
        return;
    }
    QImage img = renderIsolated(p, scene, layer, frame, options);
    if (img.isNull())
        return;
    p.save();
    p.resetTransform();
    p.setOpacity(p.opacity() * opacity);
    compositeLayer(p, std::move(img), layer.blend);
    p.restore();
}

void Renderer::drawSymbol(QPainter &p, const Scene &scene, const Layer &layer, int frame,
    const Options &options)
{
    const Scene *sym = symbols::find(scene, layer.instance.symbol);
    // A file could name a symbol inside itself; the depth is the guard.
    thread_local int depth = 0;
    if (!sym || depth >= symbols::kMostNested)
        return;
    // What chooses among the layers of the picture does not reach into a symbol.
    Options inner = options;
    inner.filter = nullptr;
    inner.lit = nullptr;
    inner.focusLayer = 0;
    inner.focusArtLayer.reset();
    inner.frameOverrideLayer = 0;
    inner.ignoreVisibility = false;
    inner.palettes = &palettesOf(scene, options);
    inner.nodes = false; // A symbol shows its layers
    ++depth;
    const int local = layer.instance.localFrame(frame, sym->frameCount);
    const auto draw = [&](QPainter &painter) {
        drawLayer(painter, *sym, *sym->root, local, inner);
    };
    inner.pictures = nullptr;
    if (!options.pictures || options.checkView != CheckView::None || !canComposite(p.device())
        || !options.pictures->paint(p, scene, *sym, local, draw))
        draw(p);
    --depth;
}

void Renderer::drawInstance(QPainter &p, const Scene &scene, const Layer &layer, int frame,
    const Options &options, double opacityFactor)
{
    if (options.filter && !options.filter(layer))
        return;
    const double opacity = layer.worldOpacity(frame) * opacityFactor * focusFactor(layer, options);
    if (opacity <= 0.001)
        return;
    // Seen as one thing: whatever covers itself inside is put together first.
    const bool offscreen = canComposite(p.device())
        && (opacity < 0.999 || hasEnabledEffects(layer) || layer.blend != BlendMode::Normal
            || layer.hasActiveMask());
    if (!offscreen) {
        p.save();
        p.setTransform(layer.worldTransform(frame) * p.transform());
        p.setOpacity(p.opacity() * opacity);
        drawSymbol(p, scene, layer, frame, options);
        p.restore();
        return;
    }
    QImage img = renderIsolated(p, scene, layer, frame, options);
    if (img.isNull())
        return;
    p.save();
    p.resetTransform();
    p.setOpacity(p.opacity() * opacity);
    compositeLayer(p, std::move(img), layer.blend);
    p.restore();
}

void Renderer::drawInstanceSkins(QPainter &p, const Scene &scene, const Layer &layer, int frame,
    const OnionSkinSettings &s)
{
    const Scene *sym = symbols::find(scene, layer.instance.symbol);
    if (!sym || !p.device())
        return;
    // Skins are the neighbouring frames in which the instance looks or stands different.
    const auto differs = [&](int a, int b) {
        return layer.instance.localFrame(a, sym->frameCount) != layer.instance.localFrame(b, sym->frameCount)
            || layer.worldTransform(a) != layer.worldTransform(b);
    };
    for (const int direction : { -1, 1 }) {
        const int wanted = direction < 0 ? s.previous : s.next;
        int at = frame, found = 0;
        for (int f = frame + direction; found < wanted && f >= 0 && f < scene.frameCount; f += direction) {
            if (!differs(f, at))
                continue;
            at = f;
            const QVector<double> &strengths = direction < 0 ? s.previousOpacities : s.nextOpacities;
            const double strength = found < strengths.size() ? strengths[found] : 0.25;
            ++found;
            QImage img(p.device()->width() * p.device()->devicePixelRatio(),
                p.device()->height() * p.device()->devicePixelRatio(), QImage::Format_ARGB32_Premultiplied);
            if (img.isNull())
                return;
            img.setDevicePixelRatio(p.device()->devicePixelRatio());
            img.fill(Qt::transparent);
            {
                QPainter sp(&img);
                sp.setRenderHints(p.renderHints());
                sp.setTransform(layer.worldTransform(f) * p.transform());
                Options options;
                options.output = true;
                options.includeRoughs = true;
                drawSymbol(sp, scene, layer, f, options);
                if (s.mode != OnionSkinSettings::Mode::Original) {
                    sp.resetTransform();
                    sp.setCompositionMode(QPainter::CompositionMode_SourceIn);
                    sp.fillRect(img.rect(), direction < 0 ? s.previousColor : s.nextColor);
                }
            }
            p.save();
            p.resetTransform();
            p.setOpacity(p.opacity() * strength);
            p.drawImage(QPointF(), img);
            p.restore();
        }
    }
}

void Renderer::drawContainer(QPainter &p, const Scene &scene, const Layer &layer, int frame,
    const Options &options, double opacityFactor)
{
    // Composited separately when the container has its own effects, blend
    // mode or mask (precomp), or holds adjustment layers.
    const bool pass = layer.blend == BlendMode::PassThrough;
    const bool ownComp = layer.hasActiveMask() || isolatesChildBlends(layer)
        || (options.applyEffects && (hasEnabledEffects(layer) || !directGroupBlend(layer)));
    const bool adjust = options.applyEffects && hasActiveAdjustment(layer, options.ignoreVisibility);
    QPaintDevice *device = p.device();
    if ((ownComp || adjust) && !filterReaches(layer, options.filter))
        return; // None of the chosen layers is in here
    if ((!ownComp && !adjust) || !canComposite(device)) {
        drawChildren(p, scene, layer, frame, options, opacityFactor, nullptr);
        return;
    }
    if (pass && device->devType() == QInternal::Image
        && !(options.applyEffects && hasEnabledEffects(layer))) {
        const double own = layer.worldOpacity(frame);
        const double amount = own * opacityFactor;
        if (amount <= 0.001)
            return;
        if (!adjust && !layer.hasActiveMask() && amount >= 0.999) {
            drawChildren(p, scene, layer, frame, options, opacityFactor, nullptr);
            return;
        }
        // Let children (including adjustments) see the existing backdrop, then
        // interpolate the whole change once. Overlapping children must not
        // accumulate the group's opacity or apply its mask twice.
        QImage before = static_cast<QImage *>(device)->convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QImage result = before.copy();
        if (result.isNull())
            return;
        {
            QPainter ap(&result);
            ap.setRenderHints(p.renderHints());
            ap.setTransform(p.transform());
            drawChildren(ap, scene, layer, frame, options, 1.0 / own, &result);
        }
        mixAdjusted(result, before, amount, layer, frame, p.transform());
        p.save();
        p.resetTransform();
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.drawImage(QPointF(), result);
        p.restore();
        return;
    }
    if (ownComp) {
        QImage img = renderIsolated(p, scene, layer, frame, options);
        if (img.isNull())
            return;
        p.save();
        p.resetTransform();
        p.setOpacity(p.opacity() * opacityFactor * layer.worldOpacity(frame));
        compositeLayer(p, std::move(img), layer.blend);
        p.restore();
        return;
    }
    // Only adjustment layers: children composite onto one image (at their
    // normal opacity), which then goes on as is.
    QImage acc = blankLike(device);
    {
        QPainter ap(&acc);
        ap.setRenderHints(p.renderHints());
        ap.setTransform(p.transform());
        drawChildren(ap, scene, layer, frame, options, opacityFactor, &acc);
    }
    p.save();
    p.resetTransform();
    p.drawImage(QPointF(0, 0), acc);
    p.restore();
}

void Renderer::drawLayer(QPainter &p, const Scene &scene, const Layer &layer, int frame,
    const Options &options, double opacityFactor)
{
    if (!(layer.visible || options.ignoreVisibility)
        || (skippedInOutput(layer, options) && !options.ignoreVisibility))
        return;

    if (options.nodes && &layer == scene.root.get() && nodes::drawsThrough(scene, options)) {
        nodes::render(p, scene, frame, options);
        return;
    }

    if (layer.isContainer()) {
        drawContainer(p, scene, layer, frame, options, opacityFactor);
        return;
    }
    if (layer.type == LayerType::Adjustment)
        return; // Applied by its parent while compositing (drawContainer)
    if (layer.type == LayerType::Generator) {
        drawGenerator(p, scene, layer, frame, options, opacityFactor);
        return;
    }
    if (layer.type == LayerType::Instance) {
        drawInstance(p, scene, layer, frame, options, opacityFactor);
        return;
    }
    if (options.filter && !options.filter(layer))
        return;
    const int source = options.frameOverrideLayer == layer.uid && options.frameOverride >= 0
        ? options.frameOverride : layer.sourceFrame(frame);
    const Drawing *drawing = layer.drawingAt(source);
    if (!drawing)
        return;

    const double opacity = layer.worldOpacity(frame) * opacityFactor * focusFactor(layer, options);
    if (opacity <= 0.001)
        return;

    if (isCheckDrawingMode(options.checkView) && canComposite(p.device())) {
        // Check views draw each layer alone, without effects or blend modes.
        Options o = options;
        o.applyEffects = false;
        const QImage img = renderIsolated(p, scene, layer, frame, o);
        if (img.isNull())
            return;
        p.save();
        p.resetTransform();
        p.setOpacity(p.opacity() * opacity);
        p.drawImage(QPointF(0, 0), img);
        p.restore();
        return;
    }
    const bool hasEffects = options.applyEffects && hasEnabledEffects(layer);
    const bool needsOffscreen = layer.monochrome || hasEffects || layer.blend != BlendMode::Normal
        || layer.hasActiveMask() || comic::hasTone(layer);
    if (!needsOffscreen || !canComposite(p.device())) {
        DrawingStyle style;
        style.frame = source;
        style.rigFrame = frame;
        style.showInvisible = options.showInvisible;
        if (layer.correction && !options.output)
            style.tint = layer.correction->color;
        ColorOverrideMap overrides;
        if (options.applyEffects) {
            overrides = ColorOverrideMap::of(layer, palettesOf(scene, options));
            if (!overrides.isEmpty())
                style.colorOverride = &overrides;
        }
        const bool isFocus = options.focusLayer && layer.uid == options.focusLayer;
        if (layer.wrapAround && !options.output)
            style.wrapTile = wrap::tileRect(layer, scene);
        p.save();
        p.setTransform(layer.worldTransform(frame) * p.transform());
        p.setOpacity(p.opacity() * opacity);
        drawCel(p, layer, *drawing, palettesOf(scene, options), style, options.output, options.includeRoughs,
            isFocus ? options.focusArtLayer : std::optional<ArtLayer>());
        p.restore();
        return;
    }
    QImage img = renderIsolated(p, scene, layer, frame, options);
    if (img.isNull())
        return;
    p.save();
    p.resetTransform();
    p.setOpacity(p.opacity() * opacity);
    compositeLayer(p, std::move(img), layer.blend);
    p.restore();
}

void Renderer::drawStage(QPainter &p, const Scene &scene, int frame, const Options &options)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    if (options.drawBackground) {
        if (options.checkView == CheckView::None)
            p.fillRect(scene.cameraRect(), scene.backgroundColor);
        else
            paintCheckBackground(p, QPolygonF(scene.cameraRect()), options.checkView,
                scene.backgroundColor);
    }
    drawLayer(p, scene, *scene.root, frame, options);
    p.restore();
}

void Renderer::drawOnionSkins(
    QPainter &p, const Scene &scene, const Layer &layer, int frame, const OnionSkinSettings &s)
{
    if (layer.type == LayerType::Instance) {
        drawInstanceSkins(p, scene, layer, frame, s);
        return;
    }
    const auto skins = onionskin::visibleSkins(layer, frame, s);
    if (skins.isEmpty())
        return;

    // Drawings in order of first appearance: gives each one a stable key colour.
    QHash<QString, int> uniqueOrder;
    if (s.mode == OnionSkinSettings::Mode::KeyColours)
        for (const QString &n : layer.exposure)
            if (!n.isEmpty() && !uniqueOrder.contains(n))
                uniqueOrder.insert(n, int(uniqueOrder.size()));

    const QTransform stage = p.transform();
    // Farthest first so nearer skins draw on top.
    for (auto it = skins.crbegin(); it != skins.crend(); ++it) {
        const auto &skin = *it;
        const int source = skin.sourceFrame;
        const Drawing *d = layer.drawingAt(source);
        if (!d)
            continue;
        DrawingStyle style;
        style.opacity = skin.opacity;
        if (s.mode == OnionSkinSettings::Mode::KeyColours)
            style.tint = OnionSkinSettings::keyColour(
                uniqueOrder.value(layer.exposure.value(source), -1));
        else if (s.mode != OnionSkinSettings::Mode::Original)
            style.tint = skin.before ? s.previousColor : s.nextColor;
        style.outlineOnly = s.mode == OnionSkinSettings::Mode::Outline;
        p.save();
        style.frame = source;
        style.rigFrame = skin.frame;
        p.setTransform(layer.worldTransform(s.registered ? frame : skin.frame)
            * QTransform::fromTranslate(skin.shift.x(), skin.shift.y()) * stage);
        // Notes never show in onion skins; roughs do.
        drawCel(p, layer, *d, scene.palettes, style, true, true);
        p.restore();
    }
}

namespace {

    // Mirrors the decisions of drawLayer/drawContainer/drawGenerator: true
    // when nothing under `layer` goes through an offscreen image.
    bool bandSafe(const Layer &layer, const Renderer::Options &options)
    {
        if (!layer.visible)
            return true;
        if (layer.selectionStore || (options.output && (layer.draft || (layer.correction && !options.includeCorrections))))
            return true; // Not drawn
        if (layer.rig)
            return false; // The mesh rasteriser already divides its work into bands.
        // Masks and clip groups composite through offscreen images.
        if (layer.hasActiveMask() || layer.clipToBelow || layer.isClipBase())
            return false;
        if (layer.isContainer()) {
            if (isolatesChildBlends(layer)
                || (options.applyEffects && (hasEnabledEffects(layer) || !directGroupBlend(layer))))
                return false;
            for (const auto &child : layer.children) {
                if (options.applyEffects && child->visible
                    && child->type == LayerType::Adjustment && hasEnabledEffects(*child))
                    return false;
                if (!bandSafe(*child, options))
                    return false;
            }
            return true;
        }
        switch (layer.type) {
        case LayerType::Adjustment:
            return true; // Checked by its parent; draws nothing itself
        case LayerType::Drawing:
            if (options.filter && !options.filter(layer))
                return true;
            // Effects (a matte one reads another layer too) need offscreen images.
            if (options.applyEffects && (hasEnabledEffects(layer) || layerReadsOtherLayers(layer)))
                return false;
            return !layer.monochrome && !comic::hasTone(layer) && layer.blend == BlendMode::Normal;
        default:
            return false; // Generators, and any layer type added later
        }
    }

    struct Band {
        int top = 0; // Logical rows [top, bottom); the last band runs to the end
        int bottom = 0;
        bool last = false;
    };

} // namespace

bool Renderer::canRenderInBands(const Layer &layer, const Options &options)
{
    return options.checkView == CheckView::None && bandSafe(layer, options);
}

bool Renderer::canRenderInBands(const Scene &scene, const Options &options)
{
    // Check views flatten each layer through an offscreen image (the gap check
    // reads whole images), so they keep the serial path.
    if (options.checkView != CheckView::None
        || (options.nodes && nodes::drawsThrough(scene, options)))
        return false;
    return scene.root && bandSafe(*scene.root, options);
}

QThreadPool *Renderer::renderThreadPool()
{
    // A pool of its own: its threads never expire (their band caches stay
    // warm) and other users of the global pool cannot starve the canvas.
    static QThreadPool *pool = [] {
        auto *p = new QThreadPool;
        p->setExpiryTimeout(-1);
        p->setMaxThreadCount(std::max(1, QThread::idealThreadCount()));
        return p;
    }();
    return pool;
}

bool Renderer::renderInBands(QImage &image, const Scene &scene, int frame,
    const std::function<void(QPainter &)> &paint,
    const std::function<bool(const Layer &)> &drawnLayers)
{
    if (image.isNull())
        return false;
    QThreadPool *pool = renderThreadPool();
    // One task per thread; each takes three interleaved bands, which
    // balanced better than more tasks with dynamic scheduling (measured).
    const int tasks = pool->maxThreadCount();
    const qreal dpr = image.devicePixelRatio();
    const int logicalHeight = int(image.height() / dpr);
    // Band edges must be whole logical rows that are also whole device rows,
    // or neighbouring bands would share a partly covered row.
    int step = 0;
    for (int k = 1; k <= 8 && !step; ++k)
        if (std::abs(k * dpr - std::round(k * dpr)) < 1e-6)
            step = k;
    // A few bands per task balance uneven content; each band costs a walk of
    // the layers, so not many more.
    const int bandCount = std::min(tasks * 3, logicalHeight / 48);
    if (tasks < 2 || step == 0 || bandCount < 2)
        return false;

    QVector<Band> bands;
    int top = 0;
    for (int i = 1; i <= bandCount; ++i) {
        const int bottom = i == bandCount
            ? logicalHeight
            : int(std::lround(double(logicalHeight) * i / bandCount / step)) * step;
        if (bottom <= top)
            continue;
        bands.push_back({ top, bottom, i == bandCount });
        top = bottom;
    }
    if (bands.size() < 2)
        return false;

    // Bounds of everything that can be drawn at this frame, so bands skip
    // what they do not cover before any per-path work.
    BoundsTable table;
    for (const Layer *layer : scene.layersInOrder()) {
        if (!layer->isDrawingLayer() || (drawnLayers && !drawnLayers(*layer)))
            continue;
        const Drawing *d = layer->drawingAt(layer->sourceFrame(frame));
        if (!d)
            continue;
        for (const ArtContent &art : d->art)
            addArtBounds(table, art);
        for (const auto &[uid, art] : d->subArt)
            addArtBounds(table, art);
    }

    // One render at a time owns the slots (callers on other threads wait).
    static QMutex mutex;
    QMutexLocker lock(&mutex);
    static std::vector<std::unique_ptr<BandSlot>> bandSlots;
    while (int(bandSlots.size()) < tasks)
        bandSlots.push_back(std::make_unique<BandSlot>());

    uchar *bits = image.bits(); // Detach once, on this thread
    const int width = image.width();
    const int height = image.height();
    const qsizetype stride = image.bytesPerLine();
    const QImage::Format format = image.format();
    const int logicalWidth = int(std::ceil(width / dpr)) + 1;

    QList<int> taskIds;
    for (int t = 0; t < tasks && t < bands.size(); ++t)
        taskIds.push_back(t);
    QtConcurrent::blockingMap(pool, taskIds, [&](const int &t) {
        BandSlot *const previousSlot = t_slot;
        const BoundsTable *const previousBounds = t_bounds;
        t_slot = bandSlots[size_t(t)].get();
        t_bounds = &table;
        // The same task always takes the same, interleaved bands.
        for (qsizetype b = t; b < bands.size(); b += taskIds.size()) {
            const Band &band = bands[b];
            // A separate QImage over the same pixels gives each band its own
            // paint engine; the clips keep the writes apart.
            QImage view(bits, width, height, stride, format);
            view.setDevicePixelRatio(dpr);
            QPainter p(&view);
            const int bottom = band.last ? logicalHeight + 1 : band.bottom;
            p.setClipRect(QRect(0, band.top, logicalWidth, bottom - band.top));
            paint(p);
        }
        t_slot = previousSlot;
        t_bounds = previousBounds;
    });
    return true;
}

QImage Renderer::renderFrame(const Scene &scene, int frame, double scale, bool transparent)
{
    const QSize size(std::max(1, int(std::lround(scene.width * scale))),
        std::max(1, int(std::lround(scene.height * scale))));
    QImage img(size, QImage::Format_ARGB32_Premultiplied);
    img.fill(transparent ? QColor(Qt::transparent) : scene.backgroundColor);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.setTransform(scene.cameraToOutput(frame, scale));
    Options opt;
    opt.drawBackground = false;
    opt.output = true;
    drawLayer(p, scene, *scene.root, frame, opt);
    if (scene.cut.slateOnRenders)
        paintSlate(p, scene, frame, size);
    p.end();
    return img;
}

QImage Renderer::renderThumbnail(const Layer &layer, const Drawing &sourceDrawing, const PaletteList &palettes,
    const QSize &size, const QColor &background, int frame)
{
    auto posed = rig::bend(layer, sourceDrawing, frame);
    const Drawing &drawing = posed ? *posed : sourceDrawing;
    QImage img(size, QImage::Format_ARGB32_Premultiplied);
    img.fill(background);
    QRectF b = drawing.bounds();
    if (b.isEmpty())
        return img;
    b.adjust(-4, -4, 4, 4);
    const double s = std::min(size.width() / b.width(), size.height() / b.height());
    if (layer.monochrome)
        img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.translate(size.width() / 2.0, size.height() / 2.0);
    p.scale(s, s);
    p.translate(-b.center());
    drawCel(p, layer, drawing, palettes, DrawingStyle {});
    if (layer.monochrome) {
        p.end();
        thresholdMonochrome(img);
        QPainter back(&img);
        back.setCompositionMode(QPainter::CompositionMode_DestinationOver);
        back.fillRect(img.rect(), background);
    }
    return img;
}

namespace {

    // Hue shift (fraction of a turn) and saturation scale on 0..255 channels.
    // Achromatic pixels keep their colour, like QColor's hue of -1.
    inline void adjustHsl(int &ri, int &gi, int &bi, float hueShift, float sat)
    {
        const float r = ri / 255.0f, g = gi / 255.0f, b = bi / 255.0f;
        const float mx = std::max({ r, g, b }), mn = std::min({ r, g, b });
        const float d = mx - mn;
        if (d <= 0.0f)
            return;
        const float l = (mx + mn) * 0.5f;
        float s = l > 0.5f ? d / (2.0f - mx - mn) : d / (mx + mn);
        float h;
        if (mx == r)
            h = (g - b) / d + (g < b ? 6.0f : 0.0f);
        else if (mx == g)
            h = (b - r) / d + 2.0f;
        else
            h = (r - g) / d + 4.0f;
        h = std::fmod(h / 6.0f + hueShift + 1.0f, 1.0f);
        s = std::clamp(s * sat, 0.0f, 1.0f);
        const float q = l < 0.5f ? l * (1.0f + s) : l + s - l * s;
        const float p = 2.0f * l - q;
        auto chan = [&](float t) {
            t = std::fmod(t + 1.0f, 1.0f);
            float v;
            if (t < 1.0f / 6.0f)
                v = p + (q - p) * 6.0f * t;
            else if (t < 0.5f)
                v = q;
            else if (t < 2.0f / 3.0f)
                v = p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
            else
                v = p;
            return std::clamp(int(v * 255.0f + 0.5f), 0, 255);
        };
        ri = chan(h + 1.0f / 3.0f);
        gi = chan(h);
        bi = chan(h - 1.0f / 3.0f);
    }

    // A box radius below one pixel: mix in a one-pixel blur in proportion to
    // the variance asked for, so small radii and small renders still soften.
    void faintBlur(QImage &image, double extent)
    {
        const int weight = qRound((extent * extent + extent) * 0.5 * 256);
        if (weight <= 0 || image.isNull())
            return;
        fx::ensurePremultiplied(image);
        QImage soft = image.copy();
        if (soft.isNull())
            return;
        fx::boxBlur(soft, 1, 1, 3);
        uchar *const rows = image.bits(); // Detaches here, not in the threads
        const qsizetype stride = image.bytesPerLine();
        const int width = image.width();
        fx::parallelRows(image.height(), [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                QRgb *a = reinterpret_cast<QRgb *>(rows + y * stride);
                const QRgb *b = reinterpret_cast<const QRgb *>(soft.constScanLine(y));
                for (int x = 0; x < width; ++x) {
                    auto mix = [&](int from, int to) {
                        return (from * (256 - weight) + to * weight + 128) >> 8;
                    };
                    a[x] = qRgba(mix(qRed(a[x]), qRed(b[x])), mix(qGreen(a[x]), qGreen(b[x])),
                        mix(qBlue(a[x]), qBlue(b[x])), mix(qAlpha(a[x]), qAlpha(b[x])));
                }
            }
        });
    }

} // namespace

void Renderer::boxBlur(QImage &image, int radius)
{
    if (radius < 1 || image.isNull())
        return;
    // Three box passes approximate a Gaussian blur (multi-threaded).
    fx::boxBlur(image, radius, radius, 3);
}

void Renderer::applyEffect(QImage &image, const LayerEffect &effect, double ppu, int frame,
    const QTransform *stageToPixel, bool keepAlpha, double fps)
{
    if (applyExtendedEffect(image, effect, ppu, frame, stageToPixel, keepAlpha, fps))
        return;
    const auto num = [&](const char *key, double def) {
        return effect.params.value(QLatin1String(key), def).toDouble();
    };
    const auto col = [&](const char *key, const QColor &def) {
        const QVariant v = effect.params.value(QLatin1String(key));
        return v.canConvert<QColor>() ? v.value<QColor>() : def;
    };
    const qreal dpr = image.devicePixelRatio();

    switch (effect.type) {
    case LayerEffect::Type::Blur: {
        const double extent = num("radius", 6) * ppu / 3.0;
        const int r = safeRound(extent, 0, 200);
        if (r > 0)
            boxBlur(image, r);
        else if (extent > 0.0)
            faintBlur(image, extent);
        break;
    }
    case LayerEffect::Type::Glow: {
        QImage glow = image.copy();
        glow.setDevicePixelRatio(dpr);
        {
            QPainter gp(&glow);
            gp.setCompositionMode(QPainter::CompositionMode_SourceIn);
            gp.fillRect(QRectF(QPointF(0, 0), glow.deviceIndependentSize()),
                col("color", QColor(255, 240, 180)));
        }
        boxBlur(glow, std::clamp(safeRound(num("radius", 12) * ppu / 3.0, 1, 200), 1, 200));
        const double intensity = std::clamp(num("intensity", 1.0), 0.0, 3.0);
        QPainter p(&image);
        p.setCompositionMode(QPainter::CompositionMode_Plus);
        for (double left = intensity; left > 0.001; left -= 1.0) {
            p.setOpacity(std::min(1.0, left));
            p.drawImage(QPointF(0, 0), glow);
        }
        break;
    }
    case LayerEffect::Type::DropShadow: {
        QImage shadow = image.copy();
        shadow.setDevicePixelRatio(dpr);
        {
            QPainter sp(&shadow);
            sp.setCompositionMode(QPainter::CompositionMode_SourceIn);
            sp.fillRect(QRectF(QPointF(0, 0), shadow.deviceIndependentSize()),
                col("color", QColor(0, 0, 0, 120)));
        }
        boxBlur(shadow, std::clamp(safeRound(num("radius", 6) * ppu / 3.0, 0, 200), 0, 200));
        QImage result(image.size(), QImage::Format_ARGB32_Premultiplied);
        result.setDevicePixelRatio(dpr);
        result.fill(Qt::transparent);
        QPainter p(&result);
        p.drawImage(QPointF(num("offsetX", 8) * ppu / dpr, num("offsetY", 8) * ppu / dpr), shadow);
        p.drawImage(QPointF(0, 0), image);
        p.end();
        image = result;
        break;
    }
    case LayerEffect::Type::ColorAdjust: {
        const double brightness = std::clamp(num("brightness", 0), -1000.0, 1000.0) / 100.0 * 255.0;
        const double contrast = (100.0 + std::clamp(num("contrast", 0), -1000.0, 1000.0)) / 100.0;
        const double saturation = (100.0 + std::clamp(num("saturation", 0), -1000.0, 1000.0)) / 100.0;
        const int hue = safeRound(num("hue", 0), -100000, 100000);
        if (image.format() != QImage::Format_ARGB32_Premultiplied)
            image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        image.detach();
        uint8_t lut[256];
        for (int v = 0; v < 256; ++v)
            lut[v] = uint8_t(std::clamp(
                int(std::lround((v - 127.5) * contrast + 127.5 + brightness)), 0, 255));
        const float hueShift = float(hue) / 360.0f;
        const bool useHsl = hue != 0 || saturation != 1.0;
        const float sat = float(saturation);
        uchar *const bits = image.bits();
        const qsizetype bpl = image.bytesPerLine();
        const int w = image.width();
        fx::parallelRows(image.height(), [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                QRgb *line = reinterpret_cast<QRgb *>(bits + qsizetype(y) * bpl);
                for (int x = 0; x < w; ++x) {
                    const int a = qAlpha(line[x]);
                    if (a == 0)
                        continue;
                    const QRgb u = a == 255 ? line[x] : qUnpremultiply(line[x]);
                    int r = qRed(u), g = qGreen(u), b = qBlue(u);
                    if (useHsl)
                        adjustHsl(r, g, b, hueShift, sat);
                    line[x] = qPremultiply(qRgba(lut[r], lut[g], lut[b], a));
                }
            }
        });
        break;
    }
    case LayerEffect::Type::Tint: {
        const QColor tint = col("color", QColor(255, 140, 60));
        const double amount = std::clamp(num("amount", 0.35), 0.0, 1.0);
        for (int y = 0; y < image.height(); ++y) {
            QRgb *line = reinterpret_cast<QRgb *>(image.scanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                const int a = qAlpha(line[x]);
                if (a == 0)
                    continue;
                const QRgb c = qUnpremultiply(line[x]);
                auto mix = [&](int v, int t) { return int(std::lround(v + (t - v) * amount)); };
                line[x] = qPremultiply(qRgba(mix(qRed(c), tint.red()), mix(qGreen(c), tint.green()),
                    mix(qBlue(c), tint.blue()), a));
            }
        }
        break;
    }
    default:
        break; // Extended effects: render/Effects.cpp
    }
}

} // namespace wp
