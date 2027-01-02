#include "render/EffectSpill.h"

#include "core/EffectCatalog.h"
#include "core/Scene.h"
#include "render/Effects.h"

#include <QTransform>

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace wp {

std::optional<double> effectSpill(const LayerEffect &effect, double ppu)
{
    using T = LayerEffect::Type;
    // The largest of these parameters, as the file has them (they may lie
    // beyond what the sliders offer).
    const auto num = [&](const char *key, double def) {
        return std::abs(effect.params.value(QLatin1String(key), def).toDouble());
    };
    const auto within = [ppu](double units) -> std::optional<double> {
        const double px = units * ppu + 4;
        return std::isfinite(px) ? std::optional<double>(px) : std::nullopt;
    };
    switch (effect.type) {
    case T::Blur:
        return within(num("radius", 6));
    case T::Glow:
        return within(num("radius", 12));
    case T::Diffusion:
        return within(num("radius", 18));
    case T::DropShadow:
        return within(num("radius", 6) + std::max(num("offsetX", 8), num("offsetY", 8)));
    case T::ChromaticAberration:
        return within(num("amount", 3));
    case T::MotionBlur:
        return within(num("distance", 24));
    case T::Outline:
        return within(num("width", 3));
    case T::MatteTone:
        return within(num("softness", 0));
    case T::LiquidShapes:
        return within(num("radius", 16));
    case T::ColorAdjust:
    case T::Tint:
    case T::ColorGrade:
    case T::Posterize:
    case T::ToneCurve:
    case T::Levels:
    case T::ColorBalance:
    case T::GradientMap:
    case T::Binarization:
    case T::InvertColours:
    case T::ColourOverride:
        return 0.0; // Each pixel by itself
    case T::Bloom:
    case T::FilmGrain:
    case T::PaperTexture:
    case T::Vignette:
    case T::RadialBlur:
    case T::SpinBlur:
    case T::VolumeLight:
        return std::nullopt;
    default:
        break;
    }
    // Effects of the library. Their reach says how far colour is carried; how
    // far each one looks around (a soft edge inwards, say) is not the same. So
    // only those that work on the spot, and those listed here with the lengths
    // they look along, are redrawn in part; tst_partial_repaint compares each
    // with a whole repaint.
    const EffectInfo *info = effectInfo(effect.type);
    if (!info || !info->inRust)
        return std::nullopt;
    const double reach = rustEffectReach(effect, ppu);
    if (reach < 0)
        return std::nullopt;
    if (reach == 0)
        return 0.0;
    struct Looks {
        const char *id;
        std::initializer_list<const char *> lengths;
    };
    static const Looks local[] = { { "feather", { "radius" } }, { "lensBlur", { "radius" } },
        { "surfaceBlur", { "radius" } }, { "sharpen", {} }, { "unsharpMask", { "radius" } },
        { "innerShadow", { "radius", "offsetX", "offsetY" } }, { "rimLight", { "width" } },
        { "lineWidth", { "amount" } }, { "mosaic", { "size" } }, { "painting", { "radius" } },
        { "reduceNoise", {} } };
    for (const Looks &l : local) {
        if (info->id != QLatin1String(l.id))
            continue;
        double looks = 0;
        for (const char *key : l.lengths)
            looks += num(key, info->defaults.value(QLatin1String(key)).toDouble());
        const double px = reach + 2 * looks * ppu + 8;
        return std::isfinite(px) ? std::optional<double>(px) : std::nullopt;
    }
    return std::nullopt;
}

std::optional<double> layerSpill(const Layer &layer, int frame, double ppu)
{
    double sum = 0;
    for (const LayerEffect &stored : layer.shownEffects()) {
        if (!stored.enabled)
            continue;
        const auto one = effectSpill(stored.isAnimated() ? stored.at(frame) : stored, ppu);
        if (!one)
            return std::nullopt;
        sum += *one;
    }
    return sum;
}

std::optional<double> sceneSpill(const Scene &scene, int frame, double stagePixels)
{
    double sum = 0;
    bool known = true;
    scene.forEachLayer([&](Layer *layer) {
        if (!known || (layer->effects.empty() && !layer->tint.isValid()))
            return;
        // A layer's effects are measured in its own units.
        const QTransform t = layer->worldTransform(frame);
        const double own = std::sqrt(std::abs(t.determinant()));
        const auto one = layerSpill(*layer, frame, stagePixels * std::max(1.0, own));
        if (one)
            sum += *one;
        else
            known = false;
    });
    return known ? std::optional<double>(sum) : std::nullopt;
}

} // namespace wp
