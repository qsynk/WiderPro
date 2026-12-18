#include "panels/effects/EffectPresets.h"

#include "app/CommandRegistry.h"

#include <QCoreApplication>
#include <QUndoCommand>

#include <algorithm>

#include <utility>

namespace wp {

namespace {

    QString tr(const char *s)
    {
        return QCoreApplication::translate("wp::Effects", s);
    }

    constexpr int kShakeCommandId = 9101;

    class ShakeCommand : public QUndoCommand {
    public:
        ShakeCommand(Document *doc, const CameraShake &before, const CameraShake &after,
            const QString &text, QString key)
            : QUndoCommand(text)
            , m_doc(doc)
            , m_before(before)
            , m_after(after)
            , m_key(std::move(key))
        {
        }
        int id() const override { return kShakeCommandId; }
        bool mergeWith(const QUndoCommand *other) override
        {
            if (other->id() != kShakeCommandId || m_key.isEmpty())
                return false;
            const auto *o = static_cast<const ShakeCommand *>(other);
            if (o->m_key != m_key)
                return false;
            m_after = o->m_after;
            return true;
        }
        void undo() override { apply(m_before); }
        void redo() override { apply(m_after); }

    private:
        void apply(const CameraShake &s)
        {
            m_doc->scene().cameraShake = s;
            m_doc->notifyCameraChanged();
        }
        Document *m_doc;
        CameraShake m_before, m_after;
        QString m_key;
    };

    LayerEffect make(LayerEffect::Type t, const QVariantMap &overrides)
    {
        LayerEffect e = LayerEffect::create(t);
        for (auto it = overrides.begin(); it != overrides.end(); ++it)
            e.params[it.key()] = it.value();
        return e;
    }

} // namespace

QString effectPresetName(EffectPreset preset)
{
    switch (preset) {
    case EffectPreset::AnimeDiffusion:
        return tr("Anime diffusion");
    case EffectPreset::Sunlight:
        return tr("Sunlight (para + bloom)");
    case EffectPreset::NightGlow:
        return tr("Night glow");
    case EffectPreset::FilmLook:
        return tr("Film look (grain + vignette + grade)");
    case EffectPreset::Dream:
        return tr("Dream (diffusion + chromatic aberration)");
    case EffectPreset::ZoneTexture:
        return tr("Follow colour zone (current colour)");
    case EffectPreset::Impact:
        return tr("Impact (motion blur + aberration + shake)");
    }
    return {};
}

QVector<EffectPreset> allEffectPresets()
{
    return { EffectPreset::AnimeDiffusion, EffectPreset::Sunlight, EffectPreset::NightGlow,
        EffectPreset::FilmLook, EffectPreset::Dream, EffectPreset::Impact,
        EffectPreset::ZoneTexture };
}

QVector<LayerEffect> effectPresetEffects(EffectPreset preset)
{
    using T = LayerEffect::Type;
    switch (preset) {
    case EffectPreset::AnimeDiffusion:
        return { make(T::Diffusion,
                     { { "radius", 22.0 }, { "intensity", 0.55 }, { "mode", 0 },
                         { "threshold", 0.3 } }),
            make(T::ColorGrade, { { "saturation", 1.08 } }) };
    case EffectPreset::Sunlight:
        return { make(T::Bloom,
            { { "threshold", 0.65 }, { "radius", 30.0 }, { "intensity", 1.1 },
                { "color", QColor(255, 226, 170) } }) };
    case EffectPreset::NightGlow:
        return { make(T::ColorGrade,
                     { { "lift", QColor(6, 10, 26) }, { "gamma", QColor(116, 124, 142) },
                         { "saturation", 0.9 }, { "temperature", -35.0 } }),
            make(T::Bloom,
                { { "threshold", 0.6 }, { "radius", 28.0 }, { "intensity", 1.2 },
                    { "color", QColor(150, 190, 255) } }),
            make(T::Vignette, { { "amount", 0.35 }, { "softness", 0.7 } }) };
    case EffectPreset::FilmLook:
        return { make(T::ColorGrade,
                     { { "gain", QColor(255, 248, 238) }, { "saturation", 0.95 },
                         { "temperature", 8.0 } }),
            make(T::FilmGrain, { { "amount", 0.06 }, { "size", 1.0 } }),
            make(T::Vignette, { { "amount", 0.35 }, { "softness", 0.6 } }) };
    case EffectPreset::Dream:
        return { make(T::Diffusion,
                     { { "radius", 34.0 }, { "intensity", 0.8 }, { "mode", 0 },
                         { "threshold", 0.0 } }),
            make(T::ChromaticAberration, { { "amount", 2.5 }, { "angle", 0.0 } }) };
    case EffectPreset::ZoneTexture:
        return { make(T::PaperTexture, { { "followZone", true }, { "amount", .55 } }) };
    case EffectPreset::Impact:
        return { make(T::MotionBlur, { { "angle", 0.0 }, { "distance", 40.0 } }),
            make(T::ChromaticAberration, { { "amount", 5.0 }, { "angle", 0.0 } }) };
    }
    return {};
}

Layer *addAdjustmentLayer(Document &doc)
{
    doc.beginMacro(tr("New Adjustment Layer"));
    Layer *l = doc.addLayer(LayerType::Adjustment);
    const Uid uid = l ? l->uid : 0;
    doc.endMacro();
    if (uid)
        doc.setCurrentLayer(uid);
    return doc.scene().findLayer(uid);
}

Layer *addGeneratorLayer(Document &doc, GeneratorSettings::Type type, const QString &particlePreset)
{
    GeneratorSettings gen = GeneratorSettings::create(type);
    QString name = GeneratorSettings::typeName(type);
    BlendMode blend = BlendMode::Normal;
    switch (type) {
    case GeneratorSettings::Type::LightLeak:
    case GeneratorSettings::Type::LensFlare:
        blend = BlendMode::Screen;
        break;
    case GeneratorSettings::Type::Particles:
        blend = BlendMode::Screen;
        if (!particlePreset.isEmpty()) {
            gen.params[QStringLiteral("preset")] = particlePreset;
            name = particlePreset.left(1).toUpper() + particlePreset.mid(1);
            if (particlePreset == QLatin1String("rain")) {
                gen.params[QStringLiteral("color")] = QColor(190, 205, 230, 200);
                gen.params[QStringLiteral("size")] = 4.0;
                gen.params[QStringLiteral("count")] = 220;
            } else if (particlePreset == QLatin1String("snow")) {
                gen.params[QStringLiteral("color")] = QColor(255, 255, 255, 230);
                gen.params[QStringLiteral("count")] = 200;
            } else if (particlePreset == QLatin1String("dust")) {
                gen.params[QStringLiteral("count")] = 90;
            } else if (particlePreset == QLatin1String("petals")) {
                gen.params[QStringLiteral("color")] = QColor(255, 183, 200);
                gen.params[QStringLiteral("count")] = 40;
                gen.params[QStringLiteral("size")] = 9.0;
                blend = BlendMode::Normal;
            } else if (particlePreset == QLatin1String("fireworks")) {
                gen.params[QStringLiteral("count")] = 240;
                gen.params[QStringLiteral("color")] = QColor(255, 190, 120);
            }
        }
        break;
    default:
        break;
    }
    doc.beginMacro(tr("New %1 Layer").arg(name));
    Layer *l = doc.addLayer(LayerType::Generator, name);
    const Uid uid = l ? l->uid : 0;
    if (uid)
        doc.modifyLayer(uid, tr("Set Generator"), [&](Layer &x) {
            x.generator = gen;
            x.blend = blend;
        });
    doc.endMacro();
    if (uid)
        doc.setCurrentLayer(uid);
    return doc.scene().findLayer(uid);
}

Uid applyEffectPreset(Document &doc, EffectPreset preset, Uid target)
{
    if (!target)
        target = doc.currentLayerUid();
    // A locked layer must not be edited; do not fall back to a new layer either.
    if (const Layer *t = doc.scene().findLayer(target); t && t->locked)
        return 0;
    doc.beginMacro(tr("Apply Preset: %1").arg(effectPresetName(preset)));
    if (!target || !doc.scene().findLayer(target)) {
        Layer *adj = doc.addLayer(LayerType::Adjustment);
        target = adj ? adj->uid : 0;
    }
    QVector<LayerEffect> effects = effectPresetEffects(preset);
    if (preset == EffectPreset::ZoneTexture)
        effects.first().params["zoneColor"] = doc.scene().palettes.colorOf(doc.currentColor());
    if (target) {
        doc.modifyLayer(target, tr("Add Effects"), [&](Layer &x) {
            for (const LayerEffect &e : effects)
                x.effects.push_back(e);
        });
    }
    if (preset == EffectPreset::Sunlight) {
        // A warm radial "para" from the upper left, screened over the picture.
        Layer *para = doc.addLayer(LayerType::Generator, tr("Sunlight para"));
        if (para) {
            GeneratorSettings g = GeneratorSettings::create(GeneratorSettings::Type::Gradient);
            g.params[QStringLiteral("radial")] = true;
            g.params[QStringLiteral("color1")] = QColor(255, 214, 150, 170);
            g.params[QStringLiteral("color2")] = QColor(255, 214, 150, 0);
            g.params[QStringLiteral("centerX")] = -0.35 * doc.scene().width;
            g.params[QStringLiteral("centerY")] = -0.35 * doc.scene().height;
            g.params[QStringLiteral("radius")] = 0.9 * std::max(doc.scene().width, doc.scene().height);
            doc.modifyLayer(para->uid, tr("Set Generator"), [&](Layer &x) {
                x.generator = g;
                x.blend = BlendMode::Screen;
            });
        }
    } else if (preset == EffectPreset::Impact) {
        CameraShake shake = doc.scene().cameraShake;
        shake.enabled = true;
        shake.amplitude = 18.0;
        shake.rotation = 0.8;
        shake.frequency = 16.0;
        shake.startFrame = doc.currentFrame();
        shake.endFrame = doc.currentFrame() + 11;
        shake.decay = 1.0;
        setCameraShake(doc, shake, tr("Camera Shake"));
    }
    doc.endMacro();
    return target;
}

void setCameraShake(
    Document &doc, const CameraShake &shake, const QString &text, const QString &mergeKey)
{
    doc.undoStack()->push(new ShakeCommand(&doc, doc.scene().cameraShake, shake, text, mergeKey));
}

} // namespace wp

namespace {
using GT = wp::GeneratorSettings::Type;
bool anyDoc(const wp::AppContext &c) { return c.doc != nullptr; }
} // namespace

WP_REGISTER_COMMAND({ "layer.newAdjustment",
    QT_TRANSLATE_NOOP("wp::Commands", "New &Adjustment Layer"), "Layer", 130, {},
    [](const wp::AppContext &c) { wp::addAdjustmentLayer(*c.doc); }, anyDoc })

#define WP_GEN_CMD(ID, TEXT, ORDER, TYPE, PRESET)                                                  \
    WP_REGISTER_COMMAND({ ID, QT_TRANSLATE_NOOP("wp::Commands", TEXT), "Layer/New Generator",      \
        ORDER, {},                                                                                 \
        [](const wp::AppContext &c) { wp::addGeneratorLayer(*c.doc, TYPE, QStringLiteral(PRESET)); }, \
        anyDoc })
WP_GEN_CMD("layer.newGenerator.gradient", "Para Gradient", 140, GT::Gradient, "")
WP_GEN_CMD("layer.newGenerator.solid", "Solid Colour", 141, GT::Solid, "")
WP_GEN_CMD("layer.newGenerator.noise", "Noise", 142, GT::Noise, "")
WP_GEN_CMD("layer.newGenerator.lightLeak", "Light Leak", 143, GT::LightLeak, "")
WP_GEN_CMD("layer.newGenerator.sparkles", "Particles: Sparkles", 144, GT::Particles, "sparkles")
WP_GEN_CMD("layer.newGenerator.fireworks", "Particles: Fireworks", 145, GT::Particles, "fireworks")
WP_GEN_CMD("layer.newGenerator.rain", "Particles: Rain", 146, GT::Particles, "rain")
WP_GEN_CMD("layer.newGenerator.speedLines", "Speed Lines", 147, GT::SpeedLines, "")
WP_GEN_CMD("layer.newGenerator.lensFlare", "Lens Flare", 148, GT::LensFlare, "")
