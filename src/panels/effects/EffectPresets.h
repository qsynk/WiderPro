#pragma once

#include "core/Document.h"

#include <QString>
#include <QVector>

namespace wp {

// Tuned effect stacks, layer helpers and the undoable camera-shake edit used by
// the Effects panel and the Layer menu commands.
enum class EffectPreset {
    AnimeDiffusion,
    Sunlight, // Bloom on the layer plus a warm "para" gradient layer
    NightGlow,
    FilmLook,
    Dream,
    Impact, // Motion blur + aberration, and camera shake
    ZoneTexture,
};

QString effectPresetName(EffectPreset preset);
QVector<EffectPreset> allEffectPresets();

// The effects a preset appends to a layer.
QVector<LayerEffect> effectPresetEffects(EffectPreset preset);

// Appends the preset to `target` (the current layer when 0; a new Adjustment
// layer when there is none), plus any extra layer or camera shake the preset
// has. One undo step. Returns the layer that received the effects.
Uid applyEffectPreset(Document &doc, EffectPreset preset, Uid target = 0);

// New Adjustment layer above the current layer, made current. One undo step.
Layer *addAdjustmentLayer(Document &doc);
// New Generator layer above the current layer, made current. `particlePreset`
// ("sparkles", "fireworks", "rain", ...) applies to Particles. One undo step.
Layer *addGeneratorLayer(
    Document &doc, GeneratorSettings::Type type, const QString &particlePreset = {});

// Undoable change of Scene::cameraShake. Edits with the same non-empty mergeKey
// merge into one undo step.
void setCameraShake(
    Document &doc, const CameraShake &shake, const QString &text, const QString &mergeKey = {});

} // namespace wp
