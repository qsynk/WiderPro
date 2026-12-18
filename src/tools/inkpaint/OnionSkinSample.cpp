#include "tools/inkpaint/OnionSkinSample.h"

#include "geom/StrokeGeometry.h"

#include <algorithm>
#include <cmath>

namespace wp::onionskin {

namespace {

    // Samples a bitmap canvas at `local` (drawing coordinates); returns an
    // invalid QColor when out of bounds or transparent (alpha < 8).
    QColor sampleBitmapAt(const BitmapCanvas &bm, const QPointF &local)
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
        if (qAlpha(raw) < 8)
            return {};
        return QColor(qRed(raw), qGreen(raw), qBlue(raw));
    }

    // Samples an untinted fill colour (vector fill or painted bitmap) from one
    // onion-skinned drawing. Prioritizes the Colour art layer and vector fills
    // before falling back to other art layers / visible non-Notes sub-layers.
    bool sampleDrawingFill(const Scene &scene, const Layer &layer, const Drawing &d,
        const QPointF &local, double strokeTol, bool includeStrokes, Sample *out)
    {
        // Build art sources in fill-sampling priority order:
        // Colour art first (primary cel paint layer), then Overlay, Line, Underlay.
        // Notes sub-layers are never shown in onion skins (Renderer::drawOnionSkins).
        QVector<const ArtContent *> vectorFills;
        QVector<const ArtContent *> bitmaps;

        auto collectLayerArt = [&](ArtLayer a) {
            const ArtContent &art = d.layer(a);
            if (!art.fills.isEmpty() || !art.strokes.isEmpty())
                vectorFills.push_back(&art);
            if (!art.bitmap.isNull())
                bitmaps.push_back(&art);
        };

        collectLayerArt(ArtLayer::Colour);
        collectLayerArt(ArtLayer::Overlay);
        collectLayerArt(ArtLayer::Line);
        collectLayerArt(ArtLayer::Underlay);

        // Visible non-Notes sub-layers (front to back).
        for (int i = int(layer.subLayers.size()) - 1; i >= 0; --i) {
            const SubLayerDef &sub = layer.subLayers[i];
            if (!sub.visible || sub.role == SubLayerDef::Role::Notes)
                continue;
            const auto it = d.subArt.find(sub.uid);
            if (it == d.subArt.end())
                continue;
            if (!it->second.fills.isEmpty() || !it->second.strokes.isEmpty())
                vectorFills.push_back(&it->second);
            if (!it->second.bitmap.isNull())
                bitmaps.push_back(&it->second);
        }

        // 1. Vector fills (preserve exact palette ColorId).
        for (const ArtContent *src : std::as_const(vectorFills)) {
            for (int i = int(src->fills.size()) - 1; i >= 0; --i) {
                if (!src->fills[i].path.contains(local))
                    continue;
                out->valid = true;
                out->fromFill = true;
                out->id = src->fills[i].color;
                out->color = scene.palettes.colorOf(out->id);
                return true;
            }
        }

        // 2. Painted bitmap pixels (Colour art first, then others).
        for (const ArtContent *src : std::as_const(bitmaps)) {
            const QColor c = sampleBitmapAt(src->bitmap, local);
            if (!c.isValid())
                continue;
            out->valid = true;
            out->fromFill = true;
            out->color = c;
            out->id = scene.palettes.findColor(c);
            return true;
        }

        // 3. Optional fallback: vector strokes (used by Dropper on unpainted skins).
        if (includeStrokes) {
            for (const ArtContent *src : std::as_const(vectorFills)) {
                for (int i = int(src->strokes.size()) - 1; i >= 0; --i) {
                    const VectorStroke &s = src->strokes[i];
                    if (s.type == StrokeType::Invisible || !geom::hitStroke(s, local, strokeTol))
                        continue;
                    out->valid = true;
                    out->fromFill = false;
                    out->id = s.color;
                    out->color = scene.palettes.colorOf(s.color);
                    return true;
                }
            }
        }
        return false;
    }

    bool sampleCutImage(const Scene &scene, int frame, const QImage &img, const QPointF &stage,
        Sample *out)
    {
        if (img.isNull())
            return false;
        bool ok = false;
        const QTransform invCam = scene.cameraMatrixAt(frame).inverted(&ok);
        if (!ok)
            return false;
        const QPointF camPt = invCam.map(stage);
        const QRectF rect = scene.cameraRect();
        if (!rect.contains(camPt))
            return false;
        const double u = (camPt.x() - rect.left()) / std::max(1e-6, rect.width());
        const double v = (camPt.y() - rect.top()) / std::max(1e-6, rect.height());
        const int x = std::clamp(int(std::floor(u * img.width())), 0, img.width() - 1);
        const int y = std::clamp(int(std::floor(v * img.height())), 0, img.height() - 1);
        const QColor c = img.pixelColor(x, y);
        if (c.alpha() < 8)
            return false;
        out->valid = true;
        out->fromFill = true;
        out->fromCut = true;
        out->color = QColor(c.red(), c.green(), c.blue());
        out->id = scene.palettes.findColor(out->color);
        return true;
    }

} // namespace

QVector<SkinTarget> visibleSkins(
    const Layer &layer, int frame, const OnionSkinSettings &s)
{
    QVector<SkinTarget> skins;
    if (!s.enabled || !layer.isDrawingLayer() || !layer.isEffectivelyVisible()
        || layer.selectionStore)
        return skins;

    const int count = int(layer.exposure.size());
    if (count <= 0)
        return skins;
    const QString currentName = layer.drawingNameAt(layer.sourceFrame(frame));

    for (int dir : { -1, 1 }) {
        const int wanted = dir < 0 ? s.previous : s.next;
        if (wanted <= 0)
            continue;
        int found = 0;
        QString last = currentName;
        for (int f = frame + dir; f >= 0 && f < count && found < wanted; f += dir) {
            const int src = layer.sourceFrame(f);
            const QString name = layer.drawingNameAt(src);
            if (s.byDrawings) {
                if (name.isEmpty() || name == last)
                    continue;
                last = name;
            }
            const Drawing *d = layer.findDrawing(name);
            if (!d) {
                if (!s.byDrawings)
                    ++found;
                continue;
            }
            if (!drawingPassesMarkFilter(*d, s.markFilter))
                continue;
            ++found;
            // Match Renderer::drawOnionSkins opacity check so 0-opacity skins are skipped.
            const QVector<double> &perOffset = dir < 0 ? s.previousOpacities : s.nextOpacities;
            double op = 0.0;
            if (found - 1 < perOffset.size()) {
                op = std::clamp(perOffset[found - 1], 0.0, 1.0);
            } else {
                const double fade = 1.0 - double(found - 1) / double(wanted);
                op = std::clamp(s.opacity * fade, 0.05, 1.0);
            }
            if (op <= 0.0)
                continue;
            skins.push_back({ layer.uid, f, src, found, dir < 0, name });
        }
    }

    // Nearest first; prefer previous skin over next skin at equal distance.
    std::stable_sort(skins.begin(), skins.end(), [](const SkinTarget &a, const SkinTarget &b) {
        if (a.distance != b.distance)
            return a.distance < b.distance;
        return a.before && !b.before;
    });
    return skins;
}

Sample sampleFillColor(const Document &doc, const QPointF &stage, bool allLayersOverride,
    double viewScale, bool includeStrokes)
{
    Sample out;
    const OnionSkinSettings &onion = doc.onionSkin();
    if (!onion.enabled)
        return out;

    const Scene &scene = doc.scene();
    const int frame = doc.currentFrame();
    const double safeViewScale = std::max(1e-6, viewScale);

    QVector<const Layer *> layers;
    const Layer *solo = doc.layer(doc.viewOptions().soloLayer);
    const bool searchAll = onion.allLayers || allLayersOverride;
    if (searchAll) {
        // Front-to-back order, prioritizing the current layer first when visible.
        if (const Layer *cur = doc.currentLayer();
            cur && cur->isDrawingLayer() && cur->isEffectivelyVisible() && !cur->selectionStore
            && (!solo || solo->soloIncludes(cur))) {
            layers.push_back(cur);
        }
        for (const Layer *l : scene.layersInOrder()) {
            if (!l || !l->isDrawingLayer() || !l->isEffectivelyVisible() || l->selectionStore)
                continue;
            if (solo && !solo->soloIncludes(l))
                continue;
            if (!layers.contains(l))
                layers.push_back(l);
        }
    } else if (const Layer *cur = doc.currentLayer();
        cur && cur->isDrawingLayer() && cur->isEffectivelyVisible() && !cur->selectionStore) {
        layers.push_back(cur);
    }

    for (const Layer *layer : layers) {
        const QVector<SkinTarget> skins = visibleSkins(*layer, frame, onion);
        for (const SkinTarget &skin : skins) {
            const Drawing *d = layer->findDrawing(skin.drawingName);
            if (!d)
                continue;
            const QTransform world
                = layer->worldTransform(onion.registered ? frame : skin.frame);
            bool ok = false;
            const QTransform inv = world.inverted(&ok);
            if (!ok)
                continue;
            const QPointF local = inv.map(stage);
            const double stageScale = std::sqrt(std::abs(world.determinant()));
            const double strokeTol = 1.5 / safeViewScale / std::max(1e-6, stageScale);
            if (sampleDrawingFill(scene, *layer, *d, local, strokeTol, includeStrokes, &out)) {
                out.layerUid = layer->uid;
                out.frame = skin.frame;
                out.drawingName = skin.drawingName;
                return out;
            }
        }
    }

    // Fallback: session-only adjacent cut onion skins (CelReferences::draw).
    if (!onion.previousCut.isNull() && frame + 1 <= onion.previous) {
        const double op = onion.previousOpacities.value(frame, onion.opacity / (frame + 1));
        if (op > 0.0 && sampleCutImage(scene, frame, onion.previousCut, stage, &out))
            return out;
    }
    if (!onion.nextCut.isNull() && scene.frameCount - frame <= onion.next) {
        const int dist = scene.frameCount - frame;
        const double op = onion.nextOpacities.value(dist - 1, onion.opacity / std::max(1, dist));
        if (op > 0.0 && sampleCutImage(scene, frame, onion.nextCut, stage, &out))
            return out;
    }

    return out;
}

} // namespace wp::onionskin
