#include "app/OptimizeOps.h"

#include "core/Document.h"
#include "core/EffectParams.h"

#include <QCoreApplication>
#include <QHash>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace wp {

namespace {

    QString tr(const char *s)
    {
        return QCoreApplication::translate("wp::Optimize", s);
    }

    bool near(double a, double b, double eps = 1e-5)
    {
        return std::abs(a - b) <= eps;
    }

    bool nearPt(const QPointF &a, const QPointF &b)
    {
        return near(a.x(), b.x()) && near(a.y(), b.y());
    }

    bool pathsEqual(const QPainterPath &a, const QPainterPath &b)
    {
        if (a.fillRule() != b.fillRule() || a.elementCount() != b.elementCount())
            return false;
        const int n = a.elementCount();
        for (int i = 0; i < n; ++i) {
            const QPainterPath::Element ea = a.elementAt(i);
            const QPainterPath::Element eb = b.elementAt(i);
            if (ea.type != eb.type || !near(ea.x, eb.x) || !near(ea.y, eb.y))
                return false;
        }
        return true;
    }

    bool strokesEqual(const VectorStroke &a, const VectorStroke &b)
    {
        const auto &x = a.modifiers;
        const auto &y = b.modifiers;
        // Animated strokes restart at exposure boundaries. Combining two
        // identical adjacent cels could change their build or boil timing.
        if (x.animated() || y.animated() || x.buildFrames != y.buildFrames || x.boil != y.boil
            || x.boilStep != y.boilStep || x.thickness != y.thickness || x.dash != y.dash
            || x.gap != y.gap)
            return false;
        if (a.type != b.type || a.color != b.color || !near(a.width, b.width)
            || !near(a.minWidth, b.minWidth) || a.closed != b.closed || a.smooth != b.smooth
            || a.cap != b.cap || a.join != b.join || !near(a.opacity, b.opacity)
            || a.points.size() != b.points.size())
            return false;
        for (int i = 0; i < a.points.size(); ++i) {
            const StrokePoint &pa = a.points[i];
            const StrokePoint &pb = b.points[i];
            if (!nearPt(pa.pos, pb.pos) || !near(pa.pressure, pb.pressure)
                || !near(pa.tiltX, pb.tiltX) || !near(pa.tiltY, pb.tiltY))
                return false;
        }
        return true;
    }

    bool bitmapsEqual(const BitmapCanvas &a, const BitmapCanvas &b)
    {
        if (a.isNull() && b.isNull())
            return true;
        if (a.isNull() != b.isNull())
            return false;
        if (!nearPt(a.origin, b.origin) || !near(a.scale, b.scale))
            return false;
        if (a.image.size() != b.image.size() || a.image.format() != b.image.format())
            return false;
        const int rowBytes = a.image.width() * (a.image.depth() / 8);
        if (rowBytes <= 0)
            return true;
        for (int y = 0; y < a.image.height(); ++y) {
            if (std::memcmp(a.image.constScanLine(y), b.image.constScanLine(y), size_t(rowBytes))
                != 0)
                return false;
        }
        return true;
    }

    bool artContentEqual(const ArtContent &a, const ArtContent &b)
    {
        if (a.fills.size() != b.fills.size() || a.strokes.size() != b.strokes.size())
            return false;
        if (!bitmapsEqual(a.bitmap, b.bitmap))
            return false;
        for (int i = 0; i < a.fills.size(); ++i) {
            if (a.fills[i].textSource != b.fills[i].textSource
                || a.fills[i].color != b.fills[i].color
                || !pathsEqual(a.fills[i].path, b.fills[i].path))
                return false;
        }
        for (int i = 0; i < a.strokes.size(); ++i) {
            if (!strokesEqual(a.strokes[i], b.strokes[i]))
                return false;
        }
        return true;
    }

    bool swatchesVisuallyEqual(const Swatch &a, const Swatch &b)
    {
        if (a.type != b.type)
            return false;
        if (a.type == Swatch::Type::Solid)
            return a.color.rgba() == b.color.rgba();
        if (!near(a.gradientAngle, b.gradientAngle) || a.stops.size() != b.stops.size())
            return false;
        for (int i = 0; i < a.stops.size(); ++i) {
            if (!near(a.stops[i].first, b.stops[i].first)
                || a.stops[i].second.rgba() != b.stops[i].second.rgba())
                return false;
        }
        return true;
    }

    void collectArtColors(const ArtContent &art, QSet<ColorId> *out)
    {
        for (const VectorStroke &s : art.strokes)
            if (s.color != 0)
                out->insert(s.color);
        for (const FillRegion &f : art.fills)
            if (f.color != 0)
                out->insert(f.color);
    }

    void collectTreeColors(const Layer *root, QSet<ColorId> *out)
    {
        if (!root)
            return;
        for (const LayerEffect &fx : root->effects) {
            if (fx.type != LayerEffect::Type::ColourOverride)
                continue;
            const auto pairs = colorOverridesFromVariant(fx.params.value(QStringLiteral("pairs")));
            for (const ColorOverridePair &p : pairs) {
                if (p.from != 0)
                    out->insert(p.from);
                if (p.toId != 0)
                    out->insert(p.toId);
            }
        }
        if (root->isDrawingLayer()) {
            for (const auto &[name, drawing] : root->drawings) {
                Q_UNUSED(name);
                for (int i = 0; i < kArtLayerCount; ++i)
                    collectArtColors(drawing.art[i], out);
                for (const auto &[subUid, art] : drawing.subArt) {
                    Q_UNUSED(subUid);
                    collectArtColors(art, out);
                }
            }
        }
        for (const auto &child : root->children)
            collectTreeColors(child.get(), out);
    }

    struct OptimizationPlan {
        // Palette plan
        QHash<ColorId, ColorId> swatchRemap; // removed duplicate id -> canonical id
        QSet<ColorId> swatchesToDelete; // per-palette removal (for non-cloned ids)
        struct PaletteRemoval {
            Uid paletteUid = 0;
            QSet<ColorId> ids;
        };
        QVector<PaletteRemoval> paletteRemovals;
        int mergedSwatches = 0;
        int unusedSwatches = 0;
        int remappedColorRefs = 0;

        // Drawing plan per layer
        struct LayerDrawingPlan {
            Uid layerUid = 0;
            QHash<QString, QString> drawingRemap; // duplicate name -> canonical name
            QStringList duplicateDeletes;
            QStringList unusedDeletes;
            int remappedCells = 0;
        };
        QVector<LayerDrawingPlan> layerPlans;
    };

    int countColorRemapsInArt(const ArtContent &art, const QHash<ColorId, ColorId> &remap)
    {
        int n = 0;
        for (const VectorStroke &s : art.strokes)
            if (remap.contains(s.color))
                ++n;
        for (const FillRegion &f : art.fills)
            if (remap.contains(f.color))
                ++n;
        return n;
    }

    int countColorRemapsInTree(const Layer *root, const QHash<ColorId, ColorId> &remap)
    {
        if (!root || remap.isEmpty())
            return 0;
        int n = 0;
        for (const LayerEffect &fx : root->effects) {
            if (fx.type != LayerEffect::Type::ColourOverride)
                continue;
            const auto pairs = colorOverridesFromVariant(fx.params.value(QStringLiteral("pairs")));
            for (const ColorOverridePair &p : pairs) {
                if (remap.contains(p.from))
                    ++n;
                if (remap.contains(p.toId))
                    ++n;
            }
        }
        if (root->isDrawingLayer()) {
            for (const auto &[name, drawing] : root->drawings) {
                Q_UNUSED(name);
                for (int i = 0; i < kArtLayerCount; ++i)
                    n += countColorRemapsInArt(drawing.art[i], remap);
                for (const auto &[subUid, art] : drawing.subArt) {
                    Q_UNUSED(subUid);
                    n += countColorRemapsInArt(art, remap);
                }
            }
        }
        for (const auto &child : root->children)
            n += countColorRemapsInTree(child.get(), remap);
        return n;
    }

    OptimizationPlan buildPlan(const Scene &scene, const OptimizeOptions &options)
    {
        OptimizationPlan plan;

        // 1. Collect colour usage across active timeline and all inactive timelines.
        QSet<ColorId> activeUsed;
        collectTreeColors(scene.root.get(), &activeUsed);

        QSet<ColorId> inactiveUsed;
        for (const auto &[tlName, tlScene] : scene.otherTimelines) {
            Q_UNUSED(tlName);
            if (tlScene)
                collectTreeColors(tlScene->root.get(), &inactiveUsed);
        }
        QSet<ColorId> allUsed = activeUsed;
        allUsed.unite(inactiveUsed);

        // Identify cloned ColorIds (shared across >= 2 palettes for day/night swaps).
        QHash<ColorId, int> idPaletteCount;
        for (const Palette &pal : scene.palettes.palettes) {
            QSet<ColorId> seenInPal;
            for (const Swatch &s : pal.swatches) {
                if (!seenInPal.contains(s.id)) {
                    seenInPal.insert(s.id);
                    idPaletteCount[s.id] += 1;
                }
            }
        }

        // 2. Plan duplicate swatch merging (within each palette, skipping cloned/inactive-used ids).
        QHash<Uid, QSet<ColorId>> perPalRemovals;
        if (options.mergeDuplicateSwatches) {
            for (const Palette &pal : scene.palettes.palettes) {
                QVector<const Swatch *> kept;
                for (const Swatch &s : pal.swatches) {
                    const bool isCloned = idPaletteCount.value(s.id) > 1;
                    const bool usedInOtherTimeline = inactiveUsed.contains(s.id);
                    const bool blockedProtected = options.keepProtectedSwatches && s.isProtected;
                    if (isCloned || usedInOtherTimeline || blockedProtected) {
                        kept.push_back(&s);
                        continue;
                    }
                    const Swatch *match = nullptr;
                    for (const Swatch *k : kept) {
                        if (k->id != s.id && swatchesVisuallyEqual(*k, s)) {
                            match = k;
                            break;
                        }
                    }
                    if (match) {
                        plan.swatchRemap.insert(s.id, match->id);
                        perPalRemovals[pal.uid].insert(s.id);
                        if (allUsed.contains(s.id))
                            allUsed.insert(match->id);
                        ++plan.mergedSwatches;
                    } else {
                        kept.push_back(&s);
                    }
                }
            }
            plan.remappedColorRefs = countColorRemapsInTree(scene.root.get(), plan.swatchRemap);
        }

        // 3. Plan unused swatch removal (preserving >= 1 swatch per palette).
        if (options.removeUnusedSwatches) {
            for (const Palette &pal : scene.palettes.palettes) {
                int remaining = int(pal.swatches.size()) - int(perPalRemovals[pal.uid].size());
                for (const Swatch &s : pal.swatches) {
                    if (remaining <= 1)
                        break;
                    if (perPalRemovals[pal.uid].contains(s.id))
                        continue;
                    if (allUsed.contains(s.id))
                        continue;
                    if (options.keepProtectedSwatches && s.isProtected)
                        continue;
                    perPalRemovals[pal.uid].insert(s.id);
                    --remaining;
                    ++plan.unusedSwatches;
                }
            }
        }

        for (const Palette &pal : scene.palettes.palettes) {
            const auto it = perPalRemovals.constFind(pal.uid);
            if (it != perPalRemovals.constEnd() && !it->isEmpty())
                plan.paletteRemovals.push_back({ pal.uid, *it });
        }

        // 4. Plan drawing optimizations per unlocked, non-selection, non-linked drawing layer.
        if (options.removeUnusedDrawings || options.mergeIdenticalDrawings) {
            for (Layer *layer : scene.drawingLayers()) {
                if (!layer || layer->isEffectivelyLocked() || layer->selectionStore
                    || !layer->fileSource.isEmpty() || layer->drawings.empty())
                    continue;

                OptimizationPlan::LayerDrawingPlan lp;
                lp.layerUid = layer->uid;

                QSet<QString> exposed;
                QVector<QString> firstAppearanceOrder;
                for (const QString &cell : layer->exposure) {
                    if (!cell.isEmpty() && layer->drawings.count(cell)) {
                        if (!exposed.contains(cell)) {
                            exposed.insert(cell);
                            firstAppearanceOrder.push_back(cell);
                        }
                    }
                }

                // Chart anchors remain meaningful even outside the current exposures.
                QSet<QString> anchors;
                for (const auto &chart : layer->charts) {
                    anchors.insert(chart.fromDrawing);
                    anchors.insert(chart.toDrawing);
                }

                // Step A: Unused drawings (never exposed on the layer's timeline).
                QSet<QString> removedNames;
                if (options.removeUnusedDrawings) {
                    for (const QString &name : layer->drawingNames()) {
                        if (!exposed.contains(name) && !anchors.contains(name)) {
                            lp.unusedDeletes.push_back(name);
                            removedNames.insert(name);
                        }
                    }
                }

                // Step B: Merge identical remaining drawings on this layer.
                // Prefer canonical order by first exposure appearance, then natural name order.
                if (options.mergeIdenticalDrawings) {
                    QStringList candidates;
                    for (const QString &name : firstAppearanceOrder)
                        if (!removedNames.contains(name))
                            candidates.push_back(name);
                    for (const QString &name : layer->drawingNames())
                        if (!removedNames.contains(name) && !exposed.contains(name))
                            candidates.push_back(name);

                    QVector<QString> kept;
                    for (const QString &name : candidates) {
                        if (anchors.contains(name))
                            continue;
                        const Drawing &d = layer->drawings.at(name);
                        QString canonical;
                        for (const QString &k : kept) {
                            if (drawingsAreIdentical(layer->drawings.at(k), d)) {
                                canonical = k;
                                break;
                            }
                        }
                        if (!canonical.isEmpty()) {
                            lp.drawingRemap.insert(name, canonical);
                            lp.duplicateDeletes.push_back(name);
                        } else {
                            kept.push_back(name);
                        }
                    }

                    if (!lp.drawingRemap.isEmpty()) {
                        for (const QString &cell : layer->exposure)
                            if (lp.drawingRemap.contains(cell))
                                ++lp.remappedCells;
                    }
                }

                if (!lp.unusedDeletes.isEmpty() || !lp.duplicateDeletes.isEmpty())
                    plan.layerPlans.push_back(std::move(lp));
            }
        }

        return plan;
    }

    bool remapArtContent(ArtContent &art, const QHash<ColorId, ColorId> &remap)
    {
        bool changed = false;
        for (VectorStroke &s : art.strokes) {
            const auto it = remap.constFind(s.color);
            if (it != remap.constEnd()) {
                s.color = *it;
                changed = true;
            }
        }
        for (FillRegion &f : art.fills) {
            const auto it = remap.constFind(f.color);
            if (it != remap.constEnd()) {
                f.color = *it;
                changed = true;
            }
        }
        return changed;
    }

} // namespace

bool drawingsAreIdentical(const Drawing &a, const Drawing &b)
{
    if (a.references.size() != b.references.size())
        return false;
    for (int i = 0; i < a.references.size(); ++i) {
        const auto &x = a.references[i];
        const auto &y = b.references[i];
        if (x.label != y.label || x.visible != y.visible || x.opacity != y.opacity
            || x.image != y.image)
            return false;
    }
    if (a.mark != b.mark || a.retake != b.retake || a.retakeRound != b.retakeRound
        || !nearPt(a.pivot, b.pivot))
        return false;

    for (int i = 0; i < kArtLayerCount; ++i) {
        if (!artContentEqual(a.art[i], b.art[i]))
            return false;
    }

    // Compare subArt treating missing entries as equivalent to empty ArtContent.
    static const ArtContent kEmptyArt;
    QSet<Uid> subKeys;
    for (const auto &[uid, _] : a.subArt)
        subKeys.insert(uid);
    for (const auto &[uid, _] : b.subArt)
        subKeys.insert(uid);
    for (Uid uid : subKeys) {
        const auto ita = a.subArt.find(uid);
        const auto itb = b.subArt.find(uid);
        const ArtContent &ca = (ita == a.subArt.end()) ? kEmptyArt : ita->second;
        const ArtContent &cb = (itb == b.subArt.end()) ? kEmptyArt : itb->second;
        if (!artContentEqual(ca, cb))
            return false;
    }
    return true;
}

OptimizeReport analyzeScene(const Scene &scene, const OptimizeOptions &options)
{
    const OptimizationPlan plan = buildPlan(scene, options);
    OptimizeReport report;
    report.unusedSwatches = plan.unusedSwatches;
    report.mergedSwatches = plan.mergedSwatches;
    report.remappedColorRefs = plan.remappedColorRefs;
    for (const auto &lp : plan.layerPlans) {
        report.unusedDrawings += int(lp.unusedDeletes.size());
        report.mergedDrawings += int(lp.duplicateDeletes.size());
        report.remappedCells += lp.remappedCells;
    }
    return report;
}

OptimizeReport optimizeScene(Document *doc, const OptimizeOptions &options)
{
    OptimizeReport report;
    if (!doc)
        return report;

    const OptimizationPlan plan = buildPlan(doc->scene(), options);
    report.unusedSwatches = plan.unusedSwatches;
    report.mergedSwatches = plan.mergedSwatches;
    report.remappedColorRefs = plan.remappedColorRefs;
    for (const auto &lp : plan.layerPlans) {
        report.unusedDrawings += int(lp.unusedDeletes.size());
        report.mergedDrawings += int(lp.duplicateDeletes.size());
        report.remappedCells += lp.remappedCells;
    }
    if (!report.hasChanges())
        return report;

    doc->beginMacro(tr("Optimize Palettes and Drawings"));

    // 1. Remap duplicate ColorIds in every drawing and ColourOverride effect.
    if (!plan.swatchRemap.isEmpty()) {
        const QVector<Layer *> layers = doc->scene().layersInOrder();
        for (Layer *layer : layers) {
            if (!layer)
                continue;
            // Remap ColourOverride effect pairs.
            bool fxNeedsUpdate = false;
            for (const LayerEffect &fx : layer->effects) {
                if (fx.type != LayerEffect::Type::ColourOverride)
                    continue;
                const auto pairs
                    = colorOverridesFromVariant(fx.params.value(QStringLiteral("pairs")));
                for (const ColorOverridePair &p : pairs) {
                    if (plan.swatchRemap.contains(p.from) || plan.swatchRemap.contains(p.toId)) {
                        fxNeedsUpdate = true;
                        break;
                    }
                }
                if (fxNeedsUpdate)
                    break;
            }
            if (fxNeedsUpdate) {
                doc->modifyLayer(layer->uid, tr("Remap Effect Colours"), [&](Layer &l) {
                    for (LayerEffect &fx : l.effects) {
                        if (fx.type != LayerEffect::Type::ColourOverride)
                            continue;
                        auto pairs
                            = colorOverridesFromVariant(fx.params.value(QStringLiteral("pairs")));
                        bool changed = false;
                        for (ColorOverridePair &p : pairs) {
                            if (const auto it = plan.swatchRemap.constFind(p.from);
                                it != plan.swatchRemap.constEnd()) {
                                p.from = *it;
                                changed = true;
                            }
                            if (const auto it = plan.swatchRemap.constFind(p.toId);
                                it != plan.swatchRemap.constEnd()) {
                                p.toId = *it;
                                changed = true;
                            }
                        }
                        if (changed)
                            fx.params.insert(
                                QStringLiteral("pairs"), colorOverridesToVariant(pairs));
                    }
                });
            }

            // Remap drawing strokes and fills.
            if (layer->isDrawingLayer()) {
                const QStringList names = layer->drawingNames();
                for (const QString &name : names) {
                    const Drawing *orig = layer->findDrawing(name);
                    if (!orig)
                        continue;
                    Drawing updated = *orig;
                    bool changed = false;
                    for (int i = 0; i < kArtLayerCount; ++i)
                        changed |= remapArtContent(updated.art[i], plan.swatchRemap);
                    for (auto &[subUid, art] : updated.subArt) {
                        Q_UNUSED(subUid);
                        changed |= remapArtContent(art, plan.swatchRemap);
                    }
                    if (changed)
                        doc->setDrawing(layer->uid, updated, tr("Remap Duplicate Swatch"));
                }
            }
        }
    }

    // 2. Remove merged duplicates and unused swatches from palettes.
    if (!plan.paletteRemovals.isEmpty()) {
        doc->modifyPalettes(tr("Optimize Palettes"), [&](PaletteList &pl) {
            for (const auto &rem : plan.paletteRemovals) {
                Palette *pal = pl.findPalette(rem.paletteUid);
                if (!pal)
                    continue;
                QVector<Swatch> kept;
                kept.reserve(pal->swatches.size());
                for (const Swatch &s : pal->swatches) {
                    if (!rem.ids.contains(s.id))
                        kept.push_back(s);
                }
                if (!kept.isEmpty())
                    pal->swatches = std::move(kept);
            }
        });
    }

    // Keep Document::currentColor() valid if its swatch was merged or deleted.
    const ColorId curColor = doc->currentColor();
    if (const auto it = plan.swatchRemap.constFind(curColor); it != plan.swatchRemap.constEnd()) {
        doc->setCurrentColor(*it);
    } else if (!doc->scene().palettes.resolve(curColor)
        && !doc->scene().palettes.palettes.isEmpty()
        && !doc->scene().palettes.palettes.first().swatches.isEmpty()) {
        doc->setCurrentColor(doc->scene().palettes.palettes.first().swatches.first().id);
    }

    // 3. Remap exposure cells and delete identical/unused drawings per layer.
    for (const auto &lp : plan.layerPlans) {
        Layer *layer = doc->layer(lp.layerUid);
        if (!layer)
            continue;
        if (!lp.drawingRemap.isEmpty()) {
            QVector<QString> newExp = layer->exposure;
            bool expChanged = false;
            for (QString &cell : newExp) {
                const auto it = lp.drawingRemap.constFind(cell);
                if (it != lp.drawingRemap.constEnd()) {
                    cell = *it;
                    expChanged = true;
                }
            }
            if (expChanged)
                doc->setExposure(layer->uid, newExp, tr("Remap Identical Drawings"));
        }
        for (const QString &dup : lp.duplicateDeletes)
            doc->deleteDrawing(layer->uid, dup);
        for (const QString &unused : lp.unusedDeletes)
            doc->deleteDrawing(layer->uid, unused);
    }

    doc->endMacro();
    return report;
}

} // namespace wp
