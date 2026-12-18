#include "app/MatchLinesOps.h"

#include "app/CelRangeOps.h"
#include "render/AlphaLock.h"

#include <QCoreApplication>
#include <QLineF>
#include <QPainter>
#include <QSet>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <vector>

namespace wp::matchlines {

namespace {

    constexpr int kMaxBitmapSide = 8192;
    constexpr qint64 kMaxBitmapPixels = qint64(64) * 1024 * 1024;

    QString tr(const char *s, const char *disambig = nullptr, int n = -1)
    {
        return QCoreApplication::translate("wp::MatchLines", s, disambig, n);
    }

    bool isEditableTarget(const Layer *l)
    {
        return l && l->isDrawingLayer() && !l->selectionStore && l->fileSource.isEmpty()
            && !l->isEffectivelyLocked() && l->isEffectivelyVisible();
    }

    bool isValidSource(const Layer *l)
    {
        return l && l->isDrawingLayer() && !l->selectionStore;
    }

    // Collects source art layers in back-to-front draw order, skipping Notes sub-layers.
    QVector<const ArtContent *> collectSourceArt(
        const Layer &source, const Drawing &d, bool includeSubLayers)
    {
        QVector<const ArtContent *> out;
        static constexpr ArtLayer order[kArtLayerCount] = {
            ArtLayer::Underlay,
            ArtLayer::Colour,
            ArtLayer::Line,
            ArtLayer::Overlay,
        };
        for (ArtLayer a : order) {
            const ArtContent &art = d.layer(a);
            if (!art.isEmpty())
                out.push_back(&art);
            if (!includeSubLayers)
                continue;
            for (const SubLayerDef &sub : source.subLayers) {
                if (!sub.visible || sub.role == SubLayerDef::Role::Notes || sub.anchor != a)
                    continue;
                const auto it = d.subArt.find(sub.uid);
                if (it != d.subArt.end() && !it->second.isEmpty())
                    out.push_back(&it->second);
            }
        }
        return out;
    }

    bool sourceHasMergeableArt(
        const Layer &source, const Drawing &d, bool includeFills, bool includeSubLayers)
    {
        for (const ArtContent *art : collectSourceArt(source, d, includeSubLayers)) {
            if (!art->strokes.isEmpty() || !art->bitmap.isNull())
                return true;
            if (includeFills && !art->fills.isEmpty())
                return true;
        }
        return false;
    }

    // Quantized transform + source drawing key so frames with identical relative
    // placement share a single cel instead of duplicating work.
    struct OpKey {
        QString srcDrawing;
        std::array<qint64, 6> m {};
        bool operator==(const OpKey &o) const { return srcDrawing == o.srcDrawing && m == o.m; }
        bool operator<(const OpKey &o) const
        {
            if (srcDrawing != o.srcDrawing)
                return srcDrawing < o.srcDrawing;
            return m < o.m;
        }
    };

    OpKey makeOpKey(const QString &srcDrawing, const QTransform &rel)
    {
        auto q = [](double v) -> qint64 { return qint64(std::llround(v * 10000.0)); };
        OpKey k;
        k.srcDrawing = srcDrawing;
        k.m = { q(rel.m11()), q(rel.m12()), q(rel.m21()), q(rel.m22()), q(rel.dx()), q(rel.dy()) };
        return k;
    }

    QString allocateSplitName(const QString &base, QSet<QString> &reserved)
    {
        for (int n = 1; n < 100000; ++n) {
            const QString candidate = QStringLiteral("%1_m%2").arg(base).arg(n);
            if (!reserved.contains(candidate)) {
                reserved.insert(candidate);
                return candidate;
            }
        }
        QString fallback = base + QStringLiteral("_match");
        while (reserved.contains(fallback))
            fallback.append(QLatin1Char('_'));
        reserved.insert(fallback);
        return fallback;
    }

    // Tints an ARGB32_Premultiplied image to solid `tint` RGB while keeping each
    // pixel's original alpha (matches how correction layers display on canvas).
    QImage tintImagePreservingAlpha(const QImage &src, const QColor &tint)
    {
        QImage img = src.format() == QImage::Format_ARGB32_Premultiplied
            ? src.copy()
            : src.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        const int r = tint.red();
        const int g = tint.green();
        const int b = tint.blue();
        for (int y = 0; y < img.height(); ++y) {
            QRgb *row = reinterpret_cast<QRgb *>(img.scanLine(y));
            for (int x = 0; x < img.width(); ++x) {
                const int a = qAlpha(row[x]);
                if (a == 0)
                    continue;
                row[x] = qPremultiply(qRgba(r, g, b, a));
            }
        }
        return img;
    }

    // Subdivides long stroke segments so clipping against a narrow selection mask
    // does not skip over interior segments.
    QVector<StrokePoint> densifyPoints(const VectorStroke &s, double maxSegLen)
    {
        QVector<StrokePoint> pts;
        if (s.points.isEmpty())
            return pts;
        pts.reserve(s.points.size());
        const int n = int(s.points.size());
        const int segCount = s.closed ? n : (n - 1);
        pts.push_back(s.points.first());
        for (int i = 0; i < segCount; ++i) {
            const StrokePoint &a = s.points[i];
            const StrokePoint &b = s.points[(i + 1) % n];
            const double len = QLineF(a.pos, b.pos).length();
            const int steps = std::clamp(int(std::ceil(len / std::max(0.5, maxSegLen))), 1, 256);
            for (int k = 1; k <= steps; ++k) {
                const double t = double(k) / double(steps);
                StrokePoint p = a;
                p.pos = a.pos + (b.pos - a.pos) * t;
                p.pressure = float(a.pressure + (b.pressure - a.pressure) * t);
                p.tiltX = float(a.tiltX + (b.tiltX - a.tiltX) * t);
                p.tiltY = float(a.tiltY + (b.tiltY - a.tiltY) * t);
                pts.push_back(p);
            }
        }
        return pts;
    }

    QVector<VectorStroke> clipStrokeToSelection(
        const VectorStroke &s, const SelectionMask &sel, const QTransform &dstWorld)
    {
        QVector<VectorStroke> out;
        if (s.points.isEmpty())
            return out;
        if (s.points.size() == 1) {
            if (sel.coverageAt(dstWorld.map(s.points[0].pos)) >= 0.5) {
                VectorStroke copy = s;
                copy.uid = newUid();
                out.push_back(std::move(copy));
            }
            return out;
        }
        // Check if every vertex and midpoint is already inside to keep original
        // geometry untouched when fully selected.
        const QVector<StrokePoint> dense = densifyPoints(s, 2.0);
        bool allInside = true;
        bool anyInside = false;
        for (const StrokePoint &pt : dense) {
            const bool inside = sel.coverageAt(dstWorld.map(pt.pos)) >= 0.5;
            allInside = allInside && inside;
            anyInside = anyInside || inside;
        }
        if (!anyInside)
            return out;
        if (allInside) {
            VectorStroke copy = s;
            copy.uid = newUid();
            out.push_back(std::move(copy));
            return out;
        }

        VectorStroke current;
        auto flush = [&]() {
            if (current.points.size() >= 2) {
                current.uid = newUid();
                current.closed = false;
                out.push_back(current);
            }
            current.points.clear();
        };
        for (const StrokePoint &pt : dense) {
            const bool inside = sel.coverageAt(dstWorld.map(pt.pos)) >= 0.5;
            if (inside) {
                if (current.points.isEmpty()) {
                    current = s;
                    current.points.clear();
                }
                current.points.push_back(pt);
            } else {
                flush();
            }
        }
        flush();
        return out;
    }

    QRect tightOpaqueRect(const QImage &img)
    {
        if (img.isNull())
            return {};
        int minX = img.width(), minY = img.height(), maxX = -1, maxY = -1;
        for (int y = 0; y < img.height(); ++y) {
            const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
            for (int x = 0; x < img.width(); ++x) {
                if (qAlpha(row[x]) == 0)
                    continue;
                minX = std::min(minX, x);
                maxX = std::max(maxX, x);
                minY = std::min(minY, y);
                maxY = std::max(maxY, y);
            }
        }
        if (maxX < 0)
            return {};
        return QRect(minX, minY, maxX - minX + 1, maxY - minY + 1);
    }

    bool bitmapsEqual(const BitmapCanvas &a, const BitmapCanvas &b)
    {
        const QRect ra = a.isNull() ? QRect() : tightOpaqueRect(a.image);
        const QRect rb = b.isNull() ? QRect() : tightOpaqueRect(b.image);
        if (ra.isEmpty() && rb.isEmpty())
            return true;
        if (ra.isEmpty() != rb.isEmpty())
            return false;
        if (std::abs(a.scale - b.scale) > 1e-9 || ra.size() != rb.size())
            return false;
        const QPointF posA = a.origin + QPointF(ra.topLeft()) * a.scale;
        const QPointF posB = b.origin + QPointF(rb.topLeft()) * b.scale;
        if (std::abs(posA.x() - posB.x()) > 1e-4 || std::abs(posA.y() - posB.y()) > 1e-4)
            return false;
        for (int y = 0; y < ra.height(); ++y) {
            const QRgb *rowA = reinterpret_cast<const QRgb *>(a.image.constScanLine(ra.y() + y)) + ra.x();
            const QRgb *rowB = reinterpret_cast<const QRgb *>(b.image.constScanLine(rb.y() + y)) + rb.x();
            if (std::memcmp(rowA, rowB, size_t(ra.width()) * sizeof(QRgb)) != 0)
                return false;
        }
        return true;
    }

    // Composites one or more transformed source bitmaps into `dst` (respecting
    // placement, optional tint colour, target lockAlpha, and optional SelectionMask).
    // Returns true if `dst` actually changed.
    bool compositeBitmapsInto(BitmapCanvas &dst, const QVector<const BitmapCanvas *> &srcBitmaps,
        const QTransform &rel, Placement placement, const QColor &tintColor, bool lockAlpha,
        const SelectionMask *selection, const QTransform &dstWorld)
    {
        if (srcBitmaps.isEmpty())
            return false;

        const BitmapCanvas origDst = dst;
        if (lockAlpha && origDst.isNull())
            return false; // Locked alpha on an empty bitmap accepts no new pixels.

        // Choose output pixel scale (keep target's scale so existing target pixels
        // never blur or resample; fall back to first source's scale if target empty).
        double scale = (!origDst.isNull() && origDst.scale > 1e-6) ? origDst.scale : 0.0;
        if (scale <= 0.0) {
            for (const BitmapCanvas *sb : srcBitmaps) {
                if (sb && !sb->isNull() && sb->scale > 1e-6) {
                    scale = sb->scale;
                    break;
                }
            }
        }
        if (scale <= 0.0)
            scale = 1.0;

        // Compute union bounds in target local coordinates.
        QRectF area = origDst.isNull() ? QRectF() : origDst.bounds();
        for (const BitmapCanvas *sb : srcBitmaps) {
            if (!sb || sb->isNull() || sb->scale <= 0.0)
                continue;
            const QRectF r = rel.mapRect(sb->bounds());
            if (!r.isEmpty())
                area = area.isNull() ? r : area.united(r);
        }
        if (area.isNull() || !std::isfinite(area.width()) || !std::isfinite(area.height()))
            return false;

        // Snap output origin to original destination pixel grid to preserve exact pixels.
        const QPointF refOrigin = origDst.isNull() ? area.topLeft() : origDst.origin;
        const double minPxX = std::floor((area.left() - refOrigin.x()) / scale) - 1.0;
        const double minPxY = std::floor((area.top() - refOrigin.y()) / scale) - 1.0;
        const double maxPxX = std::ceil((area.right() - refOrigin.x()) / scale) + 1.0;
        const double maxPxY = std::ceil((area.bottom() - refOrigin.y()) / scale) + 1.0;
        const double wd = maxPxX - minPxX;
        const double hd = maxPxY - minPxY;
        if (!(wd >= 1.0 && hd >= 1.0 && wd <= kMaxBitmapSide && hd <= kMaxBitmapSide)
            || qint64(wd) * qint64(hd) > kMaxBitmapPixels)
            return false;

        const QPointF outOrigin(refOrigin.x() + minPxX * scale, refOrigin.y() + minPxY * scale);
        QImage outImg(int(wd), int(hd), QImage::Format_ARGB32_Premultiplied);
        if (outImg.isNull())
            return false;
        outImg.fill(Qt::transparent);

        const QTransform localToOutPx = QTransform::fromTranslate(-outOrigin.x(), -outOrigin.y())
            * QTransform::fromScale(1.0 / scale, 1.0 / scale);

        {
            QPainter p(&outImg);
            if (!origDst.isNull()) {
                p.setCompositionMode(QPainter::CompositionMode_Source);
                const int ox = qRound((origDst.origin.x() - outOrigin.x()) / scale);
                const int oy = qRound((origDst.origin.y() - outOrigin.y()) / scale);
                p.drawImage(ox, oy, origDst.image);
            }
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            p.setCompositionMode(placement == Placement::Above
                    ? QPainter::CompositionMode_SourceOver
                    : QPainter::CompositionMode_DestinationOver);
            for (const BitmapCanvas *sb : srcBitmaps) {
                if (!sb || sb->isNull() || sb->scale <= 0.0)
                    continue;
                const QImage srcImg = tintColor.isValid()
                    ? tintImagePreservingAlpha(sb->image, tintColor)
                    : sb->image;
                const QTransform srcPxToLocal = QTransform::fromScale(sb->scale, sb->scale)
                    * QTransform::fromTranslate(sb->origin.x(), sb->origin.y());
                p.save();
                p.setTransform(srcPxToLocal * rel * localToOutPx);
                p.drawImage(0, 0, srcImg);
                p.restore();
            }
        }

        if (lockAlpha && !origDst.isNull()) {
            const QPoint refOffset(qRound((outOrigin.x() - origDst.origin.x()) / scale),
                qRound((outOrigin.y() - origDst.origin.y()) / scale));
            restoreAlpha(outImg, outImg.rect(), origDst.image, refOffset);
        }

        BitmapCanvas result;
        result.image = outImg;
        result.origin = outOrigin;
        result.scale = scale;

        if (selection && !selection->isEmpty()) {
            clipBitmapToSelection(
                result, origDst.isNull() ? nullptr : &origDst, *selection, dstWorld);
        }

        if (bitmapsEqual(result, origDst))
            return false;

        // If lockAlpha or selection trimmed all changes back to original extent, keep
        // clean pixel data; otherwise install the composited bitmap.
        dst = std::move(result);
        return true;
    }

    struct MergeStats {
        int strokes = 0;
        int fills = 0;
        int bitmaps = 0;
        bool changed() const { return strokes > 0 || fills > 0 || bitmaps > 0; }
    };

    // Merges source drawing art into `dstArt` in target local coordinates.
    MergeStats mergeIntoArt(ArtContent &dstArt, const Layer &source, const Drawing &srcDrawing,
        const QTransform &rel, const Options &opts, ColorId overrideSwatchId,
        const QColor &tintColor, bool targetLockAlpha, const SelectionMask *selection,
        const QTransform &dstWorld)
    {
        MergeStats stats;
        const QVector<const ArtContent *> parts
            = collectSourceArt(source, srcDrawing, opts.includeSubLayers);
        if (parts.isEmpty())
            return stats;

        QVector<VectorStroke> mergedStrokes;
        QVector<FillRegion> mergedFills;
        QVector<const BitmapCanvas *> srcBitmaps;

        QPainterPath localSelOutline;
        bool hasLocalSelOutline = false;
        if (selection && !selection->isEmpty() && opts.includeFills) {
            bool ok = false;
            const QTransform invDst = dstWorld.inverted(&ok);
            if (ok) {
                localSelOutline = invDst.map(selection->outline());
                hasLocalSelOutline = !localSelOutline.isEmpty();
            }
        }

        for (const ArtContent *part : parts) {
            if (!part->strokes.isEmpty() || (opts.includeFills && !part->fills.isEmpty())) {
                ArtContent tmp;
                tmp.strokes = part->strokes;
                if (opts.includeFills)
                    tmp.fills = part->fills;
                transformArt(tmp, rel);

                for (VectorStroke &s : tmp.strokes) {
                    if (overrideSwatchId != 0)
                        s.color = overrideSwatchId;
                    if (selection && !selection->isEmpty()) {
                        const QVector<VectorStroke> pieces
                            = clipStrokeToSelection(s, *selection, dstWorld);
                        for (const VectorStroke &piece : pieces)
                            mergedStrokes.push_back(piece);
                    } else {
                        s.uid = newUid();
                        mergedStrokes.push_back(std::move(s));
                    }
                }

                if (opts.includeFills) {
                    for (FillRegion &f : tmp.fills) {
                        if (overrideSwatchId != 0)
                            f.color = overrideSwatchId;
                        if (selection && !selection->isEmpty()) {
                            if (!hasLocalSelOutline)
                                continue;
                            f.path = f.path.intersected(localSelOutline);
                            if (f.path.isEmpty())
                                continue;
                        }
                        f.uid = newUid();
                        mergedFills.push_back(std::move(f));
                    }
                }
            }
            if (!part->bitmap.isNull())
                srcBitmaps.push_back(&part->bitmap);
        }

        if (!mergedStrokes.isEmpty()) {
            stats.strokes = int(mergedStrokes.size());
            if (opts.placement == Placement::Above) {
                for (VectorStroke &s : mergedStrokes)
                    dstArt.strokes.push_back(std::move(s));
            } else {
                QVector<VectorStroke> combined;
                combined.reserve(mergedStrokes.size() + dstArt.strokes.size());
                for (VectorStroke &s : mergedStrokes)
                    combined.push_back(std::move(s));
                for (VectorStroke &s : dstArt.strokes)
                    combined.push_back(std::move(s));
                dstArt.strokes = std::move(combined);
            }
        }

        if (!mergedFills.isEmpty()) {
            stats.fills = int(mergedFills.size());
            if (opts.placement == Placement::Above) {
                for (FillRegion &f : mergedFills)
                    dstArt.fills.push_back(std::move(f));
            } else {
                QVector<FillRegion> combined;
                combined.reserve(mergedFills.size() + dstArt.fills.size());
                for (FillRegion &f : mergedFills)
                    combined.push_back(std::move(f));
                for (FillRegion &f : dstArt.fills)
                    combined.push_back(std::move(f));
                dstArt.fills = std::move(combined);
            }
        }

        if (!srcBitmaps.isEmpty()) {
            if (compositeBitmapsInto(dstArt.bitmap, srcBitmaps, rel, opts.placement, tintColor,
                    targetLockAlpha, selection, dstWorld)) {
                stats.bitmaps = 1;
            }
        }
        return stats;
    }

} // namespace

Uid defaultSourceLayer(const Document &doc)
{
    if (const Layer *cur = doc.currentLayer(); isValidSource(cur) && cur->correction.has_value())
        return cur->uid;
    for (const Layer *l : doc.scene().layersInOrder()) {
        if (isValidSource(l) && l->correction.has_value() && l->isEffectivelyVisible())
            return l->uid;
    }
    for (const Layer *l : doc.scene().layersInOrder()) {
        if (isValidSource(l) && l->correction.has_value())
            return l->uid;
    }
    if (const Layer *cur = doc.currentLayer(); isValidSource(cur))
        return cur->uid;
    return 0;
}

Uid defaultTargetLayer(const Document &doc, Uid sourceLayer)
{
    const QVector<Layer *> ordered = doc.scene().layersInOrder();
    int srcIdx = -1;
    for (int i = 0; i < ordered.size(); ++i) {
        if (ordered[i] && ordered[i]->uid == sourceLayer) {
            srcIdx = i;
            break;
        }
    }
    // Prefer nearest editable non-correction drawing layer below source.
    if (srcIdx >= 0) {
        for (int i = srcIdx + 1; i < ordered.size(); ++i) {
            if (isEditableTarget(ordered[i]) && !ordered[i]->correction.has_value())
                return ordered[i]->uid;
        }
    }
    if (const Layer *cur = doc.currentLayer();
        cur && cur->uid != sourceLayer && isEditableTarget(cur) && !cur->correction.has_value()) {
        return cur->uid;
    }
    for (const Layer *l : ordered) {
        if (l && l->uid != sourceLayer && isEditableTarget(l) && !l->correction.has_value())
            return l->uid;
    }
    for (const Layer *l : ordered) {
        if (l && l->uid != sourceLayer && isEditableTarget(l))
            return l->uid;
    }
    return 0;
}

QVector<int> scopeFrames(const Document &doc, Scope scope)
{
    QVector<int> frames;
    const int total = doc.scene().frameCount;
    if (total <= 0)
        return frames;
    if (scope == Scope::CurrentFrame) {
        frames.push_back(std::clamp(doc.currentFrame(), 0, total - 1));
        return frames;
    }
    if (scope == Scope::CellSelection) {
        const CellSelection sel = doc.effectiveCellSelection();
        const int a = std::clamp(sel.from, 0, total - 1);
        const int b = std::clamp(sel.to, a, total - 1);
        for (int f = a; f <= b; ++f)
            frames.push_back(f);
        return frames;
    }
    for (int f = 0; f < total; ++f)
        frames.push_back(f);
    return frames;
}

Result mergeCorrectionLines(Document &doc, const Options &options)
{
    Result res;
    const Scene &scene = doc.scene();

    const Uid srcUid = options.sourceLayer ? options.sourceLayer : defaultSourceLayer(doc);
    const Uid dstUid = options.targetLayer ? options.targetLayer : defaultTargetLayer(doc, srcUid);

    const Layer *source = doc.layer(srcUid);
    const Layer *target = doc.layer(dstUid);
    if (!isValidSource(source)) {
        res.error = tr("Choose a valid source drawing or correction layer.");
        return res;
    }
    if (!target || !target->isDrawingLayer() || target->selectionStore) {
        res.error = tr("Choose a valid target drawing layer.");
        return res;
    }
    if (source->uid == target->uid) {
        res.error = tr("Source and target layers must be different.");
        return res;
    }
    if (target->isEffectivelyLocked()) {
        res.error = tr("The target layer \"%1\" is locked.").arg(target->name);
        return res;
    }
    if (!target->isEffectivelyVisible()) {
        res.error = tr("The target layer \"%1\" is hidden.").arg(target->name);
        return res;
    }
    if (!target->fileSource.isEmpty()) {
        res.error = tr("The target layer \"%1\" is file-linked and cannot be edited.")
                        .arg(target->name);
        return res;
    }
    if (options.targetSubLayer != 0) {
        const SubLayerDef *sub = target->subLayer(options.targetSubLayer);
        if (!sub) {
            res.error = tr("The selected target sub-layer no longer exists.");
            return res;
        }
        if (sub->locked) {
            res.error = tr("The target sub-layer \"%1\" is locked.").arg(sub->name);
            return res;
        }
        if (!sub->visible) {
            res.error = tr("The target sub-layer \"%1\" is hidden.").arg(sub->name);
            return res;
        }
    }

    const QVector<int> frames = scopeFrames(doc, options.scope);
    if (frames.isEmpty()) {
        res.error = tr("There are no frames to process.");
        return res;
    }

    // Resolve colour override (swatch creation is deferred until we know at least
    // one frame actually produces merged content, preventing orphaned swatches).
    ColorId overrideSwatchId = 0;
    QColor tintColor;
    bool needNewSwatch = false;
    QString newSwatchName;
    if (options.colourMode == ColourMode::CorrectionTint) {
        tintColor = source->correction ? source->correction->color : QColor(Qt::black);
        overrideSwatchId = scene.palettes.findColor(tintColor);
        if (overrideSwatchId == 0) {
            overrideSwatchId = newUid();
            needNewSwatch = true;
            newSwatchName = source->correction
                ? tr("Correction (%1)").arg(source->name)
                : tr("Matched %1").arg(tintColor.name());
        }
    } else if (options.colourMode == ColourMode::CurrentColour) {
        overrideSwatchId = doc.currentColor();
        tintColor = scene.palettes.colorOf(overrideSwatchId);
    }

    struct FramePlan {
        int frame = 0;
        QString srcDrawing;
        QString dstDrawing;
        QTransform rel;
        QTransform dstWorld;
        OpKey key;
    };

    QVector<FramePlan> plans;
    bool sawAnySource = false;
    bool sawAnyTarget = false;
    for (int f : frames) {
        const Drawing *srcD = source->drawingAt(source->sourceFrame(f));
        if (!srcD
            || !sourceHasMergeableArt(*source, *srcD, options.includeFills, options.includeSubLayers))
            continue;
        sawAnySource = true;

        const Drawing *dstD = target->drawingAt(target->sourceFrame(f));
        if (!dstD)
            continue;
        sawAnyTarget = true;

        const QTransform srcWorld = source->worldTransform(f);
        const QTransform dstWorld = target->worldTransform(f);
        bool ok = false;
        const QTransform invDst = dstWorld.inverted(&ok);
        if (!ok)
            continue;

        FramePlan fp;
        fp.frame = f;
        fp.srcDrawing = srcD->name;
        fp.dstDrawing = dstD->name;
        fp.rel = srcWorld * invDst;
        fp.dstWorld = dstWorld;
        fp.key = makeOpKey(srcD->name, fp.rel);
        plans.push_back(std::move(fp));
    }

    if (plans.isEmpty()) {
        if (!sawAnySource)
            res.error = tr("No correction lines were found in \"%1\" on the selected frames.")
                            .arg(source->name);
        else if (!sawAnyTarget)
            res.error = tr("No target cel is exposed in \"%1\" on the selected frames.")
                            .arg(target->name);
        else
            res.error = tr("Nothing could be merged on the selected frames.");
        return res;
    }

    // Group planned frames by target drawing name to handle held cels accurately.
    std::map<QString, QVector<int>> plansByTarget;
    for (int i = 0; i < plans.size(); ++i)
        plansByTarget[plans[i].dstDrawing].push_back(i);

    const SelectionMask *selPtr = doc.hasSelection() ? &doc.selection() : nullptr;

    QVector<QString> newExposure = target->exposure;
    if (newExposure.size() < scene.frameCount)
        newExposure.resize(scene.frameCount);
    bool exposureChanged = false;

    QSet<QString> reservedNames;
    for (const auto &kv : target->drawings)
        reservedNames.insert(kv.first);

    QVector<Drawing> updatedDrawings;
    QVector<int> mergedFrames;

    const bool canSplitHolds
        = options.splitHeldCels && target->playback.mode == CelPlayback::Mode::Normal;

    for (const auto &[dstName, planIndices] : plansByTarget) {
        const Drawing *origDrawing = target->findDrawing(dstName);
        if (!origDrawing)
            continue;

        // Find every timeline frame in target->exposure that currently holds `dstName`.
        QVector<int> allHeldFrames;
        for (int f = 0; f < int(target->exposure.size()); ++f) {
            if (target->exposure[f] == dstName)
                allHeldFrames.push_back(f);
        }

        // Group this target drawing's planned frames by unique OpKey.
        std::map<OpKey, QVector<int>> byKey;
        for (int pi : planIndices)
            byKey[plans[pi].key].push_back(pi);

        // If every single held exposure of `dstName` receives the exact same
        // correction at the exact same relative transform (and selection doesn't
        // vary per frame — selection is stage-space so if dstWorld is identical,
        // it also matches), merge once in place without splitting!
        bool coversAllHeld = (int(planIndices.size()) == int(allHeldFrames.size()));
        if (coversAllHeld) {
            QSet<int> plannedSet;
            for (int pi : planIndices)
                plannedSet.insert(plans[pi].frame);
            for (int hf : allHeldFrames) {
                if (!plannedSet.contains(hf)) {
                    coversAllHeld = false;
                    break;
                }
            }
        }
        bool dstWorldUniform = true;
        if (selPtr && planIndices.size() > 1) {
            const OpKey w0 = makeOpKey(QString(), plans[planIndices[0]].dstWorld);
            for (int k = 1; k < planIndices.size(); ++k) {
                if (!(makeOpKey(QString(), plans[planIndices[k]].dstWorld) == w0)) {
                    dstWorldUniform = false;
                    break;
                }
            }
        }

        const bool mergeInPlace
            = !canSplitHolds || (byKey.size() == 1 && coversAllHeld && dstWorldUniform);

        if (mergeInPlace) {
            Drawing copy = *origDrawing;
            ArtContent &dstArt = options.targetSubLayer
                ? copy.subArt[options.targetSubLayer]
                : copy.layer(options.targetArtLayer);
            bool anyMerged = false;
            for (const auto &[k, idxList] : byKey) {
                const FramePlan &rep = plans[idxList.first()];
                const Drawing *srcD = source->findDrawing(rep.srcDrawing);
                if (!srcD)
                    continue;
                const MergeStats st = mergeIntoArt(dstArt, *source, *srcD, rep.rel, options,
                    overrideSwatchId, tintColor, target->lockAlpha, selPtr, rep.dstWorld);
                if (st.changed()) {
                    anyMerged = true;
                    res.strokesMerged += st.strokes;
                    res.fillsMerged += st.fills;
                    res.bitmapsMerged += st.bitmaps;
                    for (int pi : idxList)
                        mergedFrames.push_back(plans[pi].frame);
                }
            }
            if (anyMerged) {
                updatedDrawings.push_back(std::move(copy));
                ++res.drawingsUpdated;
            }
        } else {
            // Split held cel: untouched frames keep `dstName`, while each distinct
            // (OpKey, dstWorld-if-selected) group gets its own cloned cel.
            std::map<std::pair<OpKey, OpKey>, QVector<int>> groups;
            for (int pi : planIndices) {
                const OpKey worldKey
                    = selPtr ? makeOpKey(QString(), plans[pi].dstWorld) : OpKey {};
                groups[{ plans[pi].key, worldKey }].push_back(pi);
            }
            for (const auto &[gk, idxList] : groups) {
                const FramePlan &rep = plans[idxList.first()];
                const Drawing *srcD = source->findDrawing(rep.srcDrawing);
                if (!srcD)
                    continue;
                Drawing splitCopy = *origDrawing;
                splitCopy.name = allocateSplitName(dstName, reservedNames);
                ArtContent &dstArt = options.targetSubLayer
                    ? splitCopy.subArt[options.targetSubLayer]
                    : splitCopy.layer(options.targetArtLayer);
                const MergeStats st = mergeIntoArt(dstArt, *source, *srcD, rep.rel, options,
                    overrideSwatchId, tintColor, target->lockAlpha, selPtr, rep.dstWorld);
                if (!st.changed())
                    continue;
                res.strokesMerged += st.strokes;
                res.fillsMerged += st.fills;
                res.bitmapsMerged += st.bitmaps;
                for (int pi : idxList) {
                    const int f = plans[pi].frame;
                    if (f >= 0 && f < newExposure.size()) {
                        newExposure[f] = splitCopy.name;
                        exposureChanged = true;
                    }
                    mergedFrames.push_back(f);
                }
                updatedDrawings.push_back(std::move(splitCopy));
                ++res.drawingsUpdated;
                ++res.heldCelsSplit;
            }
        }
    }

    if (updatedDrawings.isEmpty()) {
        res.error = doc.hasSelection()
            ? tr("No correction lines intersected the current selection.")
            : (target->lockAlpha
                    ? tr("Alpha lock prevented adding pixels onto transparent areas of \"%1\".")
                          .arg(target->name)
                    : tr("No correction lines were merged."));
        return res;
    }

    std::sort(mergedFrames.begin(), mergedFrames.end());
    mergedFrames.erase(std::unique(mergedFrames.begin(), mergedFrames.end()), mergedFrames.end());
    res.framesProcessed = int(mergedFrames.size());

    // Commit everything as ONE atomic undo macro.
    doc.beginMacro(tr("Match Lines"));
    if (needNewSwatch) {
        doc.modifyPalettes(tr("Add Correction Swatch"), [&](PaletteList &list) {
            if (list.palettes.isEmpty()) {
                Palette p;
                p.uid = newUid();
                p.name = tr("Palette");
                list.palettes.push_back(p);
            }
            Swatch sw;
            sw.id = overrideSwatchId;
            sw.name = newSwatchName;
            sw.color = tintColor;
            list.palettes.first().swatches.push_back(sw);
        });
    }
    for (const Drawing &d : updatedDrawings)
        doc.setDrawing(dstUid, d, tr("Match Lines"));
    if (exposureChanged)
        doc.setExposure(dstUid, newExposure, tr("Split Held Cels for Match Lines"));
    if (options.hideSourceLayer && source->visible) {
        doc.modifyLayer(
            srcUid, tr("Hide Source Layer"), [](Layer &l) { l.visible = false; });
    }
    if (options.clearSourceDrawings && !source->isEffectivelyLocked()
        && source->playback.mode == CelPlayback::Mode::Normal) {
        QVector<QString> srcExp = source->exposure;
        bool cleared = false;
        for (int f : mergedFrames) {
            if (f >= 0 && f < srcExp.size() && !srcExp[f].isEmpty()) {
                srcExp[f].clear();
                cleared = true;
            }
        }
        if (cleared)
            doc.setExposure(srcUid, srcExp, tr("Clear Merged Correction Cells"));
    }
    doc.endMacro();

    res.applied = true;
    res.message = res.heldCelsSplit > 0
        ? tr("Merged correction lines into %n cel(s) (%1 split from held cels).", nullptr,
              res.drawingsUpdated)
              .arg(res.heldCelsSplit)
        : tr("Merged correction lines into %n cel(s).", nullptr, res.drawingsUpdated);
    return res;
}

} // namespace wp::matchlines
