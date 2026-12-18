#include "tools/inkpaint/AutoPaintLines.h"

#include "app/CelRangeOps.h"
#include "render/Renderer.h"
#include "tools/drawing/TraceLines.h"

#include <QCoreApplication>
#include <QLineF>
#include <QPainter>
#include <QSet>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <vector>

namespace wp::autopaintlines {

namespace {

    constexpr int kMaxPaintRaster = 4096;
    constexpr qint64 kMaxPaintPixels = qint64(32) * 1024 * 1024;
    constexpr int kMinLineAlpha = 16;
    constexpr int kMinPaintAlpha = 128;

    QString tr(const char *s, const char *disambig = nullptr, int n = -1)
    {
        return QCoreApplication::translate("wp::AutoPaintLines", s, disambig, n);
    }

    double luminance(const QColor &c)
    {
        return 0.2126 * c.red() + 0.7152 * c.green() + 0.0722 * c.blue();
    }

    int colorDistMax(const QColor &a, const QColor &b)
    {
        return std::max({ std::abs(a.red() - b.red()), std::abs(a.green() - b.green()),
            std::abs(a.blue() - b.blue()) });
    }

    bool isChromatic(const QColor &c)
    {
        const int hi = std::max({ c.red(), c.green(), c.blue() });
        const int lo = std::min({ c.red(), c.green(), c.blue() });
        return (hi - lo) >= 35;
    }

    struct PaintHit {
        ColorId id = 0; // Non-zero when sourced from a palette swatch
        QColor color; // Opaque RGB
    };

    struct VoteEntry {
        ColorId id = 0;
        QColor color;
        int votes = 0;
        double lum = 0.0;
    };

    // Groups votes by exact swatch ID when present, else by quantized RGB key.
    struct VoteBox {
        std::vector<VoteEntry> entries;

        void add(const PaintHit &hit)
        {
            if (!hit.color.isValid())
                return;
            for (VoteEntry &e : entries) {
                if ((hit.id != 0 && e.id == hit.id)
                    || (hit.id == 0 && e.id == 0 && colorDistMax(e.color, hit.color) <= 4)) {
                    ++e.votes;
                    return;
                }
            }
            VoteEntry e;
            e.id = hit.id;
            e.color = QColor(hit.color.red(), hit.color.green(), hit.color.blue());
            e.votes = 1;
            e.lum = luminance(e.color);
            entries.push_back(e);
        }

        bool isEmpty() const { return entries.empty(); }

        VoteEntry pick(PickRule rule) const
        {
            if (entries.empty())
                return {};
            auto best = entries.begin();
            for (auto it = std::next(entries.begin()); it != entries.end(); ++it) {
                bool better = false;
                if (rule == PickRule::Dominant) {
                    if (it->votes != best->votes)
                        better = it->votes > best->votes;
                    else
                        better = it->lum < best->lum;
                } else if (rule == PickRule::Darker) {
                    if (std::abs(it->lum - best->lum) > 1e-3)
                        better = it->lum < best->lum;
                    else
                        better = it->votes > best->votes;
                } else {
                    if (std::abs(it->lum - best->lum) > 1e-3)
                        better = it->lum > best->lum;
                    else
                        better = it->votes > best->votes;
                }
                if (better)
                    best = it;
            }
            return *best;
        }
    };

    QColor sampleBitmapPixel(const BitmapCanvas &bm, const QPointF &local)
    {
        if (bm.isNull() || bm.scale <= 0.0)
            return {};
        const QPointF px = bm.toPixel(local);
        const int x = int(std::floor(px.x()));
        const int y = int(std::floor(px.y()));
        if (x < 0 || y < 0 || x >= bm.image.width() || y >= bm.image.height())
            return {};
        const QImage &img = bm.image;
        QRgb raw = 0;
        if (img.format() == QImage::Format_ARGB32_Premultiplied
            || img.format() == QImage::Format_ARGB32) {
            raw = reinterpret_cast<const QRgb *>(img.constScanLine(y))[x];
        } else {
            raw = img.pixel(x, y);
        }
        if (img.format() != QImage::Format_ARGB32)
            raw = qUnpremultiply(raw);
        if (qAlpha(raw) < kMinPaintAlpha)
            return {};
        return QColor(qRed(raw), qGreen(raw), qBlue(raw));
    }

    // Samples surrounding painted fill colour at `local` (in target drawing space)
    // from the same drawing's fill/bitmap layers and (optionally) other visible
    // drawing layers mapped via world transforms.
    struct PaintSampler {
        const Scene &scene;
        const Layer &targetLayer;
        const Drawing &targetDrawing;
        int frame = 0;
        QTransform targetWorld;
        bool includeReferLayers = true;

        struct OtherSource {
            const Layer *layer = nullptr;
            const Drawing *drawing = nullptr;
            QTransform targetToOther; // Maps target local -> other local
        };
        QVector<OtherSource> others;

        PaintSampler(const Scene &sc, const Layer &tl, const Drawing &td, int f, bool refer)
            : scene(sc)
            , targetLayer(tl)
            , targetDrawing(td)
            , frame(f)
            , targetWorld(tl.worldTransform(f))
            , includeReferLayers(refer)
        {
            if (!includeReferLayers)
                return;
            // Front-to-back layer order so top visible painted layers win over lower ones.
            for (const Layer *l : scene.layersInOrder()) {
                if (!l || l == &targetLayer || !l->isDrawingLayer() || !l->isEffectivelyVisible()
                    || l->selectionStore || l->correction.has_value() || l->draft)
                    continue;
                const Drawing *od = l->drawingAt(l->sourceFrame(frame));
                if (!od)
                    continue;
                bool ok = false;
                const QTransform invOther = l->worldTransform(frame).inverted(&ok);
                if (!ok)
                    continue;
                others.push_back({ l, od, targetWorld * invOther });
            }
        }

        static bool sampleDrawingPaint(const Scene &scene, const Layer &layer, const Drawing &d,
            const QPointF &local, bool includeLineBitmap, PaintHit *out)
        {
            static constexpr ArtLayer fillOrder[kArtLayerCount] = {
                ArtLayer::Colour,
                ArtLayer::Overlay,
                ArtLayer::Line,
                ArtLayer::Underlay,
            };
            // 1. Vector fills (preserve exact swatch ColorId).
            for (ArtLayer a : fillOrder) {
                const ArtContent &art = d.layer(a);
                for (int i = int(art.fills.size()) - 1; i >= 0; --i) {
                    if (!art.fills[i].path.contains(local))
                        continue;
                    out->id = art.fills[i].color;
                    out->color = scene.palettes.colorOf(out->id);
                    return true;
                }
            }
            for (int i = int(layer.subLayers.size()) - 1; i >= 0; --i) {
                const SubLayerDef &sub = layer.subLayers[i];
                if (!sub.visible || sub.role == SubLayerDef::Role::Notes
                    || sub.role == SubLayerDef::Role::Rough
                    || sub.role == SubLayerDef::Role::ColourTrace)
                    continue;
                const auto it = d.subArt.find(sub.uid);
                if (it == d.subArt.end())
                    continue;
                for (int k = int(it->second.fills.size()) - 1; k >= 0; --k) {
                    if (!it->second.fills[k].path.contains(local))
                        continue;
                    out->id = it->second.fills[k].color;
                    out->color = scene.palettes.colorOf(out->id);
                    return true;
                }
            }
            // 2. Painted bitmaps (Colour first, then Overlay, Underlay, optionally Line).
            for (ArtLayer a : fillOrder) {
                if (a == ArtLayer::Line && !includeLineBitmap)
                    continue;
                const QColor c = sampleBitmapPixel(d.layer(a).bitmap, local);
                if (!c.isValid())
                    continue;
                out->color = c;
                out->id = scene.palettes.findColor(c);
                return true;
            }
            for (int i = int(layer.subLayers.size()) - 1; i >= 0; --i) {
                const SubLayerDef &sub = layer.subLayers[i];
                if (!sub.visible || sub.role == SubLayerDef::Role::Notes
                    || sub.role == SubLayerDef::Role::Rough
                    || sub.role == SubLayerDef::Role::ColourTrace)
                    continue;
                const auto it = d.subArt.find(sub.uid);
                if (it == d.subArt.end())
                    continue;
                const QColor c = sampleBitmapPixel(it->second.bitmap, local);
                if (!c.isValid())
                    continue;
                out->color = c;
                out->id = scene.palettes.findColor(c);
                return true;
            }
            return false;
        }

        bool sample(const QPointF &local, PaintHit *out) const
        {
            if (sampleDrawingPaint(scene, targetLayer, targetDrawing, local, false, out))
                return true;
            for (const OtherSource &o : others) {
                const QPointF oLocal = o.targetToOther.map(local);
                if (sampleDrawingPaint(scene, *o.layer, *o.drawing, oLocal, true, out))
                    return true;
            }
            return false;
        }

        // Pre-renders external paint sources into a single raster image aligned
        // with `bm` (padded by `pad` pixels on all sides) so bitmap line autopaint
        // performs O(1) pixel reads per ray probe.
        QImage renderExternalPaint(
            const BitmapCanvas &bm, int pad, const BitmapCanvas *excludeSelf) const
        {
            const int W = bm.image.width() + 2 * pad;
            const int H = bm.image.height() + 2 * pad;
            if (W <= 0 || H <= 0 || W > kMaxPaintRaster || H > kMaxPaintRaster
                || qint64(W) * qint64(H) > kMaxPaintPixels)
                return {};
            QImage out(W, H, QImage::Format_ARGB32_Premultiplied);
            if (out.isNull())
                return {};
            out.fill(Qt::transparent);

            const QTransform localToExt = QTransform::fromTranslate(-bm.origin.x(), -bm.origin.y())
                * QTransform::fromScale(1.0 / bm.scale, 1.0 / bm.scale)
                * QTransform::fromTranslate(pad, pad);

            auto paintArtFillsAndBitmaps = [&](QPainter &p, const ArtContent &art, bool drawBm) {
                for (const FillRegion &f : art.fills) {
                    p.setPen(Qt::NoPen);
                    p.setBrush(scene.palettes.brushOf(f.color, f.path.boundingRect()));
                    p.drawPath(f.path);
                }
                if (drawBm && !art.bitmap.isNull() && &art.bitmap != excludeSelf
                    && art.bitmap.scale > 0.0) {
                    p.save();
                    p.translate(art.bitmap.origin);
                    p.scale(art.bitmap.scale, art.bitmap.scale);
                    p.drawImage(0, 0, art.bitmap.image);
                    p.restore();
                }
            };

            QPainter p(&out);
            p.setRenderHint(QPainter::Antialiasing, false);

            // Back-to-front: other layers first (reverse of layersInOrder), then target drawing.
            for (int i = int(others.size()) - 1; i >= 0; --i) {
                const OtherSource &o = others[i];
                bool ok = false;
                const QTransform otherToTarget = o.targetToOther.inverted(&ok);
                if (!ok)
                    continue;
                p.save();
                p.setTransform(otherToTarget * localToExt);
                for (ArtLayer a : { ArtLayer::Underlay, ArtLayer::Colour, ArtLayer::Line, ArtLayer::Overlay })
                    paintArtFillsAndBitmaps(p, o.drawing->layer(a), true);
                for (const SubLayerDef &sub : o.layer->subLayers) {
                    if (!sub.visible || sub.role == SubLayerDef::Role::Notes
                        || sub.role == SubLayerDef::Role::Rough
                        || sub.role == SubLayerDef::Role::ColourTrace)
                        continue;
                    const auto it = o.drawing->subArt.find(sub.uid);
                    if (it != o.drawing->subArt.end())
                        paintArtFillsAndBitmaps(p, it->second, true);
                }
                p.restore();
            }

            // Target drawing's own paint layers (back-to-front, excluding the line bitmap itself).
            p.save();
            p.setTransform(localToExt);
            for (ArtLayer a : { ArtLayer::Underlay, ArtLayer::Colour, ArtLayer::Overlay })
                paintArtFillsAndBitmaps(p, targetDrawing.layer(a), true);
            paintArtFillsAndBitmaps(p, targetDrawing.layer(ArtLayer::Line), false);
            for (const SubLayerDef &sub : targetLayer.subLayers) {
                if (!sub.visible || sub.role == SubLayerDef::Role::Notes
                    || sub.role == SubLayerDef::Role::Rough
                    || sub.role == SubLayerDef::Role::ColourTrace)
                    continue;
                const auto it = targetDrawing.subArt.find(sub.uid);
                if (it != targetDrawing.subArt.end())
                    paintArtFillsAndBitmaps(p, it->second, true);
            }
            p.restore();
            return out;
        }
    };

    struct PendingSwatch {
        ColorId id = 0;
        QString name;
        QColor color;
    };

    // Resolves or allocates a swatch id for `color` without mutating the document yet.
    ColorId resolveOrPlanSwatch(const PaletteList &palettes, const PaintHit &hit,
        bool createMissing, QVector<PendingSwatch> &pending)
    {
        if (hit.id != 0)
            return hit.id;
        if (const ColorId existing = palettes.findColor(hit.color); existing != 0)
            return existing;
        for (const PendingSwatch &ps : pending) {
            if (colorDistMax(ps.color, hit.color) <= 2)
                return ps.id;
        }
        if (!createMissing)
            return 0;
        PendingSwatch ps;
        ps.id = newUid();
        ps.color = QColor(hit.color.red(), hit.color.green(), hit.color.blue());
        ps.name = tr("Auto %1").arg(ps.color.name());
        pending.push_back(ps);
        return ps.id;
    }

    QVector<QColor> collectProtectedColors(const PaletteList &palettes)
    {
        QVector<QColor> out;
        for (const Palette &pal : palettes.palettes) {
            for (const Swatch &sw : pal.swatches) {
                if (sw.isProtected)
                    out.push_back(sw.representativeColor());
            }
        }
        return out;
    }

    bool matchesAnyColor(const QColor &c, const QVector<QColor> &list, int tol)
    {
        for (const QColor &ref : list) {
            if (colorDistMax(c, ref) <= tol)
                return true;
        }
        return false;
    }

    bool strokeQualifies(const VectorStroke &s, bool isTraceSubLayer, const PaletteList &palettes,
        ColorId currentColor, const Options &opts, int &protectedSkipped)
    {
        if (!s.isValid() || s.type == StrokeType::Invisible)
            return false;
        if (opts.respectProtected && palettes.isProtected(s.color)) {
            ++protectedSkipped;
            return false;
        }
        switch (opts.targetLines) {
        case TargetLines::AllLines:
            return true;
        case TargetLines::CurrentSwatchOnly:
            return s.color == currentColor;
        case TargetLines::ColourLines:
            if (isTraceSubLayer)
                return true;
            return isChromatic(palettes.colorOf(s.color));
        }
        return false;
    }

    // Samples surrounding fill colours along `stroke` using perpendicular probes on
    // both sides (+N / -N), returning true if `stroke.color` was changed.
    bool autoPaintVectorStroke(VectorStroke &s, const PaintSampler &sampler,
        const PaletteList &palettes, const Options &opts, const SelectionMask *selection,
        QVector<PendingSwatch> &pending)
    {
        const int n = int(s.points.size());
        if (n == 0)
            return false;

        const double halfW = std::max(0.5, double(s.width) * 0.5);
        const double radius = std::clamp(opts.sampleRadius, 1.0, 64.0);
        const QVector<double> probeDists = [&]() {
            QVector<double> ds;
            const int steps = std::clamp(int(std::ceil(radius / 2.0)), 2, 16);
            for (int i = 1; i <= steps; ++i)
                ds.push_back(halfW + (radius * double(i)) / double(steps));
            return ds;
        }();

        VoteBox votes;
        bool anyPointInSelection = (selection == nullptr);

        auto probePoint = [&](const QPointF &pos, const QPointF &normal) {
            if (selection && selection->coverageAt(sampler.targetWorld.map(pos)) < 0.5)
                return;
            anyPointInSelection = true;

            bool gotAnySide = false;
            for (double sign : { -1.0, 1.0 }) {
                for (double dist : probeDists) {
                    PaintHit hit;
                    if (sampler.sample(pos + normal * (sign * dist), &hit)) {
                        votes.add(hit);
                        gotAnySide = true;
                        break;
                    }
                }
            }
            if (!gotAnySide) {
                PaintHit centerHit;
                if (sampler.sample(pos, &centerHit))
                    votes.add(centerHit);
            }
        };

        if (n == 1) {
            static const QPointF dirs[4] = { { 1, 0 }, { 0, 1 }, { 0.7071, 0.7071 },
                { -0.7071, 0.7071 } };
            for (const QPointF &d : dirs)
                probePoint(s.points[0].pos, d);
        } else {
            const int segCount = s.closed ? n : (n - 1);
            for (int i = 0; i < segCount; ++i) {
                const QPointF a = s.points[i].pos;
                const QPointF b = s.points[(i + 1) % n].pos;
                const QPointF delta = b - a;
                const double len = std::hypot(delta.x(), delta.y());
                if (len < 1e-6)
                    continue;
                const QPointF normal(-delta.y() / len, delta.x() / len);
                const int samples = std::clamp(int(std::ceil(len / 4.0)), 2, 64);
                for (int k = 1; k <= samples; ++k) {
                    const double t = (double(k) - 0.5) / double(samples);
                    probePoint(a + delta * t, normal);
                }
            }
        }

        if (!anyPointInSelection || votes.isEmpty())
            return false;

        const VoteEntry win = votes.pick(opts.pickRule);
        const PaintHit winHit { win.id, win.color };
        const ColorId targetId
            = resolveOrPlanSwatch(palettes, winHit, opts.createMissingSwatches, pending);
        if (targetId == 0 || targetId == s.color)
            return false;

        s.color = targetId;
        return true;
    }

    // Recolours qualifying pixels of `bm` using external paint (from Colour art /
    // refer layers) and/or surrounding non-line pixels on `bm` itself.
    // Preserves each pixel's exact alpha channel (honouring anti-aliasing and lockAlpha).
    int autoPaintBitmap(BitmapCanvas &bm, bool isLineOnlySurface, bool isTraceSubLayer,
        const PaintSampler &sampler, const PaletteList &palettes, const QColor &currentColor,
        const QVector<QColor> &protectedColors, const QVector<QColor> &traceColors,
        const Options &opts, const SelectionMask *selection, int &protectedSkipped)
    {
        if (bm.isNull() || bm.scale <= 0.0)
            return 0;

        const int W = bm.image.width();
        const int H = bm.image.height();
        if (W <= 0 || H <= 0)
            return 0;

        const int tol = std::clamp(opts.colorTolerance, 0, 255);
        const int pad = std::clamp(int(std::ceil(opts.sampleRadius / bm.scale)) + 8, 4, 48);
        const QImage ext = sampler.renderExternalPaint(bm, pad, &bm);
        const bool hasExt = !ext.isNull();

        // Ensure ARGB32_Premultiplied working copy.
        QImage srcImg = bm.image.format() == QImage::Format_ARGB32_Premultiplied
            ? bm.image
            : bm.image.convertToFormat(QImage::Format_ARGB32_Premultiplied);

        // Classify qualifying line pixels vs non-line painted pixels.
        std::vector<uint8_t> isLine(size_t(W) * size_t(H), 0);
        int lineCount = 0;
        for (int y = 0; y < H; ++y) {
            const QRgb *row = reinterpret_cast<const QRgb *>(srcImg.constScanLine(y));
            for (int x = 0; x < W; ++x) {
                const QRgb premul = row[x];
                const int a = qAlpha(premul);
                if (a < kMinLineAlpha)
                    continue;
                const QRgb unp = qUnpremultiply(premul);
                const QColor c(qRed(unp), qGreen(unp), qBlue(unp));
                if (opts.respectProtected && !protectedColors.isEmpty()
                    && matchesAnyColor(c, protectedColors, std::min(tol, 16))) {
                    ++protectedSkipped;
                    continue;
                }
                bool match = false;
                switch (opts.targetLines) {
                case TargetLines::AllLines:
                    // On a dedicated line/trace surface, all pixels are lines.
                    // On a colour surface, only treat as lines if external paint exists.
                    match = isLineOnlySurface || isTraceSubLayer || hasExt;
                    break;
                case TargetLines::CurrentSwatchOnly:
                    match = colorDistMax(c, currentColor) <= tol;
                    break;
                case TargetLines::ColourLines:
                    if (isTraceSubLayer)
                        match = true;
                    else if (isLineOnlySurface)
                        match = isChromatic(c);
                    else
                        match = matchesAnyColor(c, traceColors, tol);
                    break;
                }
                if (match) {
                    isLine[size_t(y) * size_t(W) + size_t(x)] = 1;
                    ++lineCount;
                }
            }
        }
        if (lineCount == 0)
            return 0;

        static constexpr int kDirs[8][2] = {
            { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 },
            { 1, 1 }, { -1, 1 }, { 1, -1 }, { -1, -1 },
        };
        const int maxSearch = pad;

        auto readExt = [&](int x, int y, QColor *out) -> bool {
            if (!hasExt)
                return false;
            const int ex = x + pad;
            const int ey = y + pad;
            if (ex < 0 || ey < 0 || ex >= ext.width() || ey >= ext.height())
                return false;
            const QRgb px = reinterpret_cast<const QRgb *>(ext.constScanLine(ey))[ex];
            if (qAlpha(px) < kMinPaintAlpha)
                return false;
            const QRgb unp = qUnpremultiply(px);
            *out = QColor(qRed(unp), qGreen(unp), qBlue(unp));
            return true;
        };

        auto readSelfFill = [&](int x, int y, QColor *out) -> bool {
            if (x < 0 || y < 0 || x >= W || y >= H)
                return false;
            if (isLine[size_t(y) * size_t(W) + size_t(x)])
                return false;
            const QRgb px = reinterpret_cast<const QRgb *>(srcImg.constScanLine(y))[x];
            if (qAlpha(px) < kMinPaintAlpha)
                return false;
            const QRgb unp = qUnpremultiply(px);
            *out = QColor(qRed(unp), qGreen(unp), qBlue(unp));
            return true;
        };

        QImage dstImg = srcImg.copy();
        int changedPixels = 0;

        for (int y = 0; y < H; ++y) {
            const QRgb *srcRow = reinterpret_cast<const QRgb *>(srcImg.constScanLine(y));
            QRgb *dstRow = reinterpret_cast<QRgb *>(dstImg.scanLine(y));
            for (int x = 0; x < W; ++x) {
                if (!isLine[size_t(y) * size_t(W) + size_t(x)])
                    continue;
                if (selection) {
                    const QPointF local(bm.origin.x() + (double(x) + 0.5) * bm.scale,
                        bm.origin.y() + (double(y) + 0.5) * bm.scale);
                    if (selection->coverageAt(sampler.targetWorld.map(local)) < 0.5)
                        continue;
                }

                VoteBox votes;
                for (const auto &d : kDirs) {
                    const int dx = d[0], dy = d[1];
                    for (int step = 1; step <= maxSearch; ++step) {
                        const int nx = x + dx * step;
                        const int ny = y + dy * step;
                        const bool insideSelf = (nx >= 0 && ny >= 0 && nx < W && ny < H);
                        if (insideSelf && isLine[size_t(ny) * size_t(W) + size_t(nx)])
                            continue; // Walk through the line's own thickness to reach surrounding paint.

                        QColor c;
                        if (readExt(nx, ny, &c) || readSelfFill(nx, ny, &c)) {
                            votes.add({ 0, c });
                            break;
                        }
                        if (step > int(std::ceil(opts.sampleRadius / bm.scale)) + 2)
                            break;
                    }
                }
                if (votes.isEmpty()) {
                    QColor under;
                    if (readExt(x, y, &under))
                        votes.add({ 0, under });
                }
                if (votes.isEmpty())
                    continue;

                const VoteEntry win = votes.pick(opts.pickRule);
                const QRgb oldPremul = srcRow[x];
                const int a = qAlpha(oldPremul);
                const QRgb newPremul
                    = qPremultiply(qRgba(win.color.red(), win.color.green(), win.color.blue(), a));
                if (newPremul != oldPremul) {
                    dstRow[x] = newPremul;
                    ++changedPixels;
                }
            }
        }

        if (changedPixels == 0)
            return 0;

        BitmapCanvas updated = bm;
        updated.image = std::move(dstImg);
        if (selection && !selection->isEmpty())
            clipBitmapToSelection(updated, &bm, *selection, sampler.targetWorld);

        bm = std::move(updated);
        return changedPixels;
    }

    struct TargetDrawing {
        Uid layerUid = 0;
        QString drawingName;
        int frame = 0; // Representative timeline frame for world transforms
    };

    QVector<TargetDrawing> collectTargets(const Document &doc, fillops::ApplyTo to, QString *why)
    {
        QVector<TargetDrawing> out;
        auto fail = [&](const QString &msg) {
            if (why)
                *why = msg;
            return QVector<TargetDrawing>();
        };

        const int curFrame = doc.currentFrame();
        QSet<QString> seen;
        auto addIfValid = [&](const Layer *l, const QString &name, int frame) {
            if (!l || name.isEmpty() || !l->findDrawing(name))
                return;
            const QString key = QStringLiteral("%1:%2").arg(l->uid).arg(name);
            if (seen.contains(key))
                return;
            seen.insert(key);
            out.push_back({ l->uid, name, frame });
        };

        auto layerEditable = [](const Layer *l) {
            return l && l->isDrawingLayer() && !l->selectionStore && l->fileSource.isEmpty()
                && !l->isEffectivelyLocked() && l->isEffectivelyVisible();
        };

        if (to == fillops::ApplyTo::VisibleLayers) {
            const Layer *solo = doc.layer(doc.viewOptions().soloLayer);
            for (const Layer *l : doc.scene().drawingLayers()) {
                if (!layerEditable(l) || (solo && !solo->soloIncludes(l)))
                    continue;
                const QString name = l->drawingNameAt(l->sourceFrame(curFrame));
                addIfValid(l, name, curFrame);
            }
            if (out.isEmpty())
                return fail(tr("There are no editable drawings at this frame."));
            return out;
        }

        if (to == fillops::ApplyTo::CellRange) {
            const CellSelection sel = doc.effectiveCellSelection();
            for (Uid uid : sel.layers) {
                const Layer *l = doc.layer(uid);
                if (!layerEditable(l))
                    continue;
                const int a = std::max(0, sel.from);
                const int b = std::min(doc.scene().frameCount - 1, sel.to);
                for (int f = a; f <= b; ++f) {
                    const QString name = l->drawingNameAt(l->sourceFrame(f));
                    addIfValid(l, name, f);
                }
            }
            if (out.isEmpty())
                return fail(tr("There are no editable drawings in the selected cells."));
            return out;
        }

        const Layer *cur = doc.currentLayer();
        if (!cur || !cur->isDrawingLayer() || cur->selectionStore)
            return fail(tr("Select an editable drawing layer first."));
        if (cur->isEffectivelyLocked())
            return fail(tr("The layer \"%1\" is locked.").arg(cur->name));
        if (!cur->isEffectivelyVisible())
            return fail(tr("The layer \"%1\" is hidden.").arg(cur->name));
        if (!cur->fileSource.isEmpty())
            return fail(tr("The layer \"%1\" is file-linked and cannot be edited.").arg(cur->name));

        const QString curName = cur->drawingNameAt(cur->sourceFrame(curFrame));
        if (to == fillops::ApplyTo::Current) {
            if (curName.isEmpty() || !cur->findDrawing(curName))
                return fail(tr("There is no drawing in this cell."));
            addIfValid(cur, curName, curFrame);
            return out;
        }

        // ApplyTo::AllDrawings: prefer curFrame for current drawing, then every
        // exposed drawing across the timeline (deduplicating held cels).
        if (!curName.isEmpty())
            addIfValid(cur, curName, curFrame);
        for (int f = 0; f < doc.scene().frameCount; ++f) {
            const QString name = cur->drawingNameAt(cur->sourceFrame(f));
            addIfValid(cur, name, f);
        }
        // Also include any unexposed drawings in cur->drawings.
        for (const QString &name : cur->drawingNames())
            addIfValid(cur, name, curFrame);
        if (out.isEmpty())
            return fail(tr("There are no drawings on this layer."));
        return out;
    }

} // namespace

Result autoPaintLines(Document &doc, const Options &options)
{
    Result res;
    QString why;
    const QVector<TargetDrawing> targets = collectTargets(doc, options.applyTo, &why);
    if (targets.isEmpty()) {
        res.error = why.isEmpty() ? tr("No editable drawings found.") : why;
        return res;
    }

    const Scene &scene = doc.scene();
    const PaletteList &palettes = scene.palettes;
    const ColorId curColorId = doc.currentColor();
    const QColor curColor = palettes.colorOf(curColorId);
    const QVector<QColor> protectedColors
        = options.respectProtected ? collectProtectedColors(palettes) : QVector<QColor>();
    const QVector<QColor> traceColors = {
        tracelines::traceColour(palettes, 0),
        tracelines::traceColour(palettes, 1),
        tracelines::traceColour(palettes, 2),
    };
    const SelectionMask *selPtr = doc.hasSelection() ? &doc.selection() : nullptr;

    struct PendingDrawing {
        Uid layerUid = 0;
        Drawing drawing;
    };
    QVector<PendingDrawing> updates;
    QVector<PendingSwatch> pendingSwatches;

    for (const TargetDrawing &td : targets) {
        const Layer *layer = doc.layer(td.layerUid);
        if (!layer)
            continue;
        const Drawing *orig = layer->findDrawing(td.drawingName);
        if (!orig)
            continue;

        // Read paint from the unmodified original drawing so recolouring lines
        // does not cascade into adjacent line probes.
        const PaintSampler sampler(scene, *layer, *orig, td.frame, options.includeReferLayers);
        Drawing copy = *orig;
        bool drawingChanged = false;

        auto processArt = [&](ArtContent &art, bool isLineOnlySurface, bool isTraceSubLayer) {
            for (VectorStroke &s : art.strokes) {
                if (!strokeQualifies(
                        s, isTraceSubLayer, palettes, curColorId, options, res.protectedSkipped))
                    continue;
                if (autoPaintVectorStroke(
                        s, sampler, palettes, options, selPtr, pendingSwatches)) {
                    ++res.strokesRepainted;
                    drawingChanged = true;
                }
            }
            if (!art.bitmap.isNull()) {
                const int px = autoPaintBitmap(art.bitmap, isLineOnlySurface, isTraceSubLayer,
                    sampler, palettes, curColor, protectedColors, traceColors, options, selPtr,
                    res.protectedSkipped);
                if (px > 0) {
                    res.bitmapPixelsRepainted += px;
                    drawingChanged = true;
                }
            }
        };

        processArt(copy.layer(ArtLayer::Line), true, false);
        processArt(copy.layer(ArtLayer::Overlay), true, false);
        processArt(copy.layer(ArtLayer::Colour), false, false);
        processArt(copy.layer(ArtLayer::Underlay), false, false);

        if (options.includeSubLayers) {
            for (const SubLayerDef &sub : layer->subLayers) {
                if (!sub.visible || sub.locked || sub.role == SubLayerDef::Role::Notes
                    || sub.role == SubLayerDef::Role::Rough)
                    continue;
                auto it = copy.subArt.find(sub.uid);
                if (it == copy.subArt.end())
                    continue;
                const bool isTrace = sub.role == SubLayerDef::Role::ColourTrace;
                const bool isLineSurf = isTrace || sub.anchor == ArtLayer::Line
                    || sub.anchor == ArtLayer::Overlay;
                processArt(it->second, isLineSurf, isTrace);
            }
        }

        if (drawingChanged) {
            updates.push_back({ td.layerUid, std::move(copy) });
            ++res.drawingsUpdated;
        }
    }

    if (updates.isEmpty()) {
        if (res.protectedSkipped > 0)
            res.error = tr("All qualifying lines use protected colours and were skipped.");
        else if (doc.hasSelection())
            res.error = tr("No qualifying lines with surrounding paint were found inside the "
                           "current selection.");
        else
            res.error = tr("No qualifying lines with surrounding painted areas were found.");
        return res;
    }

    doc.beginMacro(tr("Autopaint Lines"));
    if (!pendingSwatches.isEmpty()) {
        doc.modifyPalettes(tr("Add Autopaint Swatches"), [&](PaletteList &list) {
            if (list.palettes.isEmpty()) {
                Palette p;
                p.uid = newUid();
                p.name = tr("Palette");
                list.palettes.push_back(p);
            }
            for (const PendingSwatch &ps : pendingSwatches) {
                Swatch sw;
                sw.id = ps.id;
                sw.name = ps.name;
                sw.color = ps.color;
                list.palettes.first().swatches.push_back(sw);
            }
        });
        res.swatchesAdded = int(pendingSwatches.size());
    }
    for (const PendingDrawing &u : updates)
        doc.setDrawing(u.layerUid, u.drawing, tr("Autopaint Lines"));
    doc.endMacro();

    res.applied = true;
    res.message = tr("Autopainted lines across %n drawing(s).", nullptr, res.drawingsUpdated);
    if (res.protectedSkipped > 0)
        res.message += tr(" (%n protected skipped)", nullptr, res.protectedSkipped);
    return res;
}

} // namespace wp::autopaintlines
