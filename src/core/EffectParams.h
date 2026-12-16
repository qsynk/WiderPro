#pragma once

#include "core/BrushPreset.h"
#include "core/Layer.h"
#include "core/Palette.h"

#include <QVariantList>

namespace wp {

// Helpers for the structured effect parameters (ParamSpec::Kind::Curve,
// Layer and ColorMap). Everything is stored as plain QVariant lists, maps and
// strings so that it survives the project file's JSON params untouched.

// --- Curve: [[x, y], ...] with x, y in 0..1 ----------------------------------
QVariantList curveToVariant(const ResponseCurve &curve);
// Linear when the value is missing or malformed.
ResponseCurve curveFromVariant(const QVariant &value);

// --- Layer reference: the layer's uid as a string ("" = none) ----------------
QString layerRefToString(Uid uid);
Uid layerRefFromString(const QVariant &value);

// --- Colour override pairs ---------------------------------------------------
// One remap: palette colour `from` shows as swatch `toId`, or as the fixed
// colour `toColor` when toId is 0.
struct ColorOverridePair {
    ColorId from = 0;
    ColorId toId = 0;
    QColor toColor;
};
QVariantList colorOverridesToVariant(const QVector<ColorOverridePair> &pairs);
QVector<ColorOverridePair> colorOverridesFromVariant(const QVariant &value);

// --- Dependencies between layers ----------------------------------------------
// The layer an enabled MatteTone effect of `layer` reads (0 = none).
Uid matteLayerOf(const LayerEffect &effect);
// True when the look of `layer` depends on another layer (a matte effect).
bool layerReadsOtherLayers(const Layer &layer);
// True when any layer under `root` (itself included) does.
bool treeReadsOtherLayers(const Layer &root);

// Choice parameter by index; accepts a stored index or one of the choice names.
int choiceParam(const QVariantMap &params, const QString &key, const QStringList &choices, int def);

} // namespace wp
