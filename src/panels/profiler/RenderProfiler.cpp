#include "panels/profiler/RenderProfiler.h"

#include "core/EffectParams.h"
#include "render/Renderer.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QImage>
#include <QPainter>
#include <QStringList>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

    bool hasAnyEnabledEffect(const Layer &l)
    {
        return std::any_of(
            l.effects.cbegin(), l.effects.cend(), [](const LayerEffect &fx) { return fx.enabled; });
    }

    bool layerBlocksParallelBands(const Layer &l)
    {
        if (l.type == LayerType::Generator || l.type == LayerType::Adjustment)
            return true;
        if (hasAnyEnabledEffect(l) || layerReadsOtherLayers(l))
            return true;
        if (l.monochrome)
            return true;
        if (l.isContainer())
            return l.blend != BlendMode::Normal && l.blend != BlendMode::PassThrough;
        return l.blend != BlendMode::Normal;
    }

    void countArtComplexity(
        const ArtContent &art, int *strokes, int *fills, qint64 *bitmapPixels)
    {
        *strokes += int(art.strokes.size());
        *fills += int(art.fills.size());
        if (!art.bitmap.isNull())
            *bitmapPixels += qint64(art.bitmap.image.width()) * art.bitmap.image.height();
    }

} // namespace

FrameProfile profileFrame(const Scene &scene, int frame, double scale)
{
    FrameProfile fp;
    fp.frame = frame;
    fp.scale = std::clamp(scale, 0.125, 1.0);
    fp.width = std::max(1, int(std::lround(scene.width * fp.scale)));
    fp.height = std::max(1, int(std::lround(scene.height * fp.scale)));

    Renderer::Options fullOpts;
    fullOpts.applyEffects = true;
    fp.canRenderInBands = Renderer::canRenderInBands(scene, fullOpts);

    // 1. Measure full frame render (also serves as sample input for Adjustment layers).
    QElapsedTimer fullTimer;
    fullTimer.start();
    const QImage fullImage = Renderer::renderFrame(scene, frame, fp.scale, false);
    fp.fullFrameMs = double(fullTimer.nsecsElapsed()) / 1e6;

    // 2. Reusable offscreen painter with exact camera-to-output transform.
    QImage device(fp.width, fp.height, QImage::Format_ARGB32_Premultiplied);
    device.fill(Qt::transparent);
    QPainter painter(&device);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QTransform stageToPixel = scene.cameraToOutput(frame, fp.scale);
    painter.setTransform(stageToPixel);
    const double ppu = std::sqrt(std::abs(stageToPixel.determinant()));

    Renderer::Options baseOpts;
    baseOpts.drawBackground = false;
    baseOpts.applyEffects = false;

    Renderer::Options withFxOpts = baseOpts;
    withFxOpts.applyEffects = true;

    for (const Layer *layer : scene.layersInOrder()) {
        if (!layer || !layer->isEffectivelyVisible() || layer->selectionStore)
            continue;

        const bool hasFx = hasAnyEnabledEffect(*layer);
        // Containers are only profiled separately if they carry enabled effects.
        if (layer->isContainer() && !hasFx)
            continue;

        LayerProfile lp;
        lp.layerUid = layer->uid;
        lp.name = layer->name;
        lp.type = layer->type;
        lp.blocksParallelBands = layerBlocksParallelBands(*layer);

        if (layer->isDrawingLayer()) {
            if (const Drawing *d = layer->drawingAt(layer->sourceFrame(frame))) {
                for (int i = 0; i < kArtLayerCount; ++i)
                    countArtComplexity(d->art[i], &lp.strokes, &lp.fills, &lp.bitmapPixels);
                for (const auto &[subUid, art] : d->subArt) {
                    Q_UNUSED(subUid);
                    countArtComplexity(art, &lp.strokes, &lp.fills, &lp.bitmapPixels);
                }
            }
        }

        // Measure base layer render and obtain the isolated image for effect timing.
        QImage isolated;
        if (layer->type == LayerType::Adjustment) {
            isolated = fullImage.isNull() ? device.copy() : fullImage.copy();
        } else {
            QElapsedTimer baseTimer;
            baseTimer.start();
            isolated = Renderer::renderIsolated(painter, scene, *layer, frame, baseOpts);
            lp.baseMs = double(baseTimer.nsecsElapsed()) / 1e6;
        }

        // Measure each enabled effect individually.
        if (hasFx && !isolated.isNull()) {
            QImage work = isolated;
            for (int i = 0; i < layer->effects.size(); ++i) {
                const LayerEffect &fx = layer->effects[i];
                if (!fx.enabled)
                    continue;
                EffectProfile ep;
                ep.effectIndex = i;
                ep.type = fx.type;
                ep.name = LayerEffect::typeName(fx.type);

                if (LayerEffect::isImageEffect(fx.type)) {
                    QElapsedTimer fxTimer;
                    fxTimer.start();
                    Renderer::applyEffect(work, fx, ppu, frame, &stageToPixel);
                    ep.ms = double(fxTimer.nsecsElapsed()) / 1e6;
                } else {
                    // Scene-driven effect (MatteTone / ColourOverride): time full isolated render.
                    ep.sceneDriven = true;
                    QElapsedTimer fxTimer;
                    fxTimer.start();
                    (void)Renderer::renderIsolated(painter, scene, *layer, frame, withFxOpts);
                    const double fullLayerMs = double(fxTimer.nsecsElapsed()) / 1e6;
                    ep.ms = std::max(0.0, fullLayerMs - lp.baseMs);
                }
                lp.effectsMs += ep.ms;
                lp.effects.push_back(std::move(ep));
            }
        }

        lp.totalMs = lp.baseMs + lp.effectsMs;
        fp.sumLayerMs += lp.totalMs;
        fp.layers.push_back(std::move(lp));
    }

    painter.end();

    const double denom = fp.sumLayerMs > 1e-6 ? fp.sumLayerMs : 1.0;
    for (LayerProfile &lp : fp.layers)
        lp.sharePercent = (lp.totalMs / denom) * 100.0;

    std::sort(fp.layers.begin(), fp.layers.end(),
        [](const LayerProfile &a, const LayerProfile &b) { return a.totalMs > b.totalMs; });

    return fp;
}

QString formatProfileReport(const FrameProfile &p)
{
    QStringList lines;
    lines << QCoreApplication::translate("wp::RenderProfiler",
                 "WiderPro Render Profile — Frame %1 (%2x%3 @ %4%)")
                 .arg(p.frame + 1)
                 .arg(p.width)
                 .arg(p.height)
                 .arg(int(std::lround(p.scale * 100.0)));
    lines << QCoreApplication::translate("wp::RenderProfiler",
                 "Full frame: %1 ms | Measured layers sum: %2 ms | Parallel band render: %3")
                 .arg(p.fullFrameMs, 0, 'f', 2)
                 .arg(p.sumLayerMs, 0, 'f', 2)
                 .arg(p.canRenderInBands
                         ? QCoreApplication::translate("wp::RenderProfiler", "Yes")
                         : QCoreApplication::translate("wp::RenderProfiler", "No (serial)"));
    lines << QString();
    for (const LayerProfile &lp : p.layers) {
        lines << QStringLiteral("%1 (%2): %3 ms (%4%) [base %5 ms, fx %6 ms]%7")
                     .arg(lp.name, layerTypeName(lp.type))
                     .arg(lp.totalMs, 0, 'f', 2)
                     .arg(lp.sharePercent, 0, 'f', 1)
                     .arg(lp.baseMs, 0, 'f', 2)
                     .arg(lp.effectsMs, 0, 'f', 2)
                     .arg(lp.blocksParallelBands ? QStringLiteral(" [serial]") : QString());
        for (const EffectProfile &ep : lp.effects) {
            lines << QStringLiteral("   - %1: %2 ms%3")
                         .arg(ep.name)
                         .arg(ep.ms, 0, 'f', 2)
                         .arg(ep.sceneDriven ? QStringLiteral(" (scene-driven)") : QString());
        }
    }
    return lines.join(QLatin1Char('\n'));
}

} // namespace wp
