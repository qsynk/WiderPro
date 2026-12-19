#pragma once

#include "core/Scene.h"

#include <QJsonObject>

#include <memory>

namespace wp::io {

// Project files (.wpro) are UTF-8 JSON. Ids are stored as hex strings because
// JSON numbers can't hold 64-bit integers exactly. Bitmaps are embedded PNGs.
constexpr int kFormatVersion = 2; // Multiple independent timelines
inline constexpr const char *kProjectExtension = "wpro";
inline constexpr const char *kTemplateExtension = "wptl";
inline constexpr const char *kPaletteExtension = "wppl";

bool saveScene(const Scene &scene, const QString &path, QString *error = nullptr);
std::unique_ptr<Scene> loadScene(const QString &path, QString *error = nullptr);

QJsonObject replayCheckpoint(const Scene &scene); // Full coordinate precision
QJsonObject sceneToJson(const Scene &scene);
std::unique_ptr<Scene> sceneFromJson(const QJsonObject &obj, QString *error = nullptr);

QJsonObject layerToJson(const Layer &layer);
std::unique_ptr<Layer> layerFromJson(const QJsonObject &obj);
QJsonObject drawingToJson(const Drawing &drawing);
Drawing drawingFromJson(const QJsonObject &obj);
QJsonObject paletteToJson(const Palette &palette);
Palette paletteFromJson(const QJsonObject &obj);
QJsonObject transformToJson(const LayerTransform &t);
LayerTransform transformFromJson(const QJsonObject &obj);
QJsonObject guideToJson(const Guide &g);
Guide guideFromJson(const QJsonObject &obj);

// Templates: a layer subtree plus the palettes its colours come from.
bool saveTemplate(
    const Layer &layer, const PaletteList &palettes, const QString &path, QString *error = nullptr);
std::unique_ptr<Layer> loadTemplate(
    const QString &path, PaletteList *palettesOut, QString *error = nullptr);

bool savePalette(const Palette &palette, const QString &path, QString *error = nullptr);
bool loadPalette(const QString &path, Palette *out, QString *error = nullptr);

QString idToString(quint64 id);
quint64 idFromString(const QString &s);

} // namespace wp::io
