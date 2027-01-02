#pragma once

#include "core/Scene.h"

#include <QJsonObject>

#include <functional>
#include <memory>

namespace wp::io {

// Project files (.wpro) are written by ProjectContainer: compressed chunks
// around the JSON made here. Older files are that JSON with bitmaps embedded as
// PNGs, and still open. Ids are stored as hex strings because JSON numbers
// can't hold 64-bit integers exactly.
constexpr int kFormatVersion = 2; // Multiple independent timelines
inline constexpr const char *kProjectExtension = "wpro";
inline constexpr const char *kTemplateExtension = "wptl";
inline constexpr const char *kPaletteExtension = "wppl";

// Called from the working thread with 0..1. Return false to cancel.
using Progress = std::function<bool(double)>;

// Both may run on a worker thread (save from Scene::snapshot()). Images are
// coded in parallel, and an image that did not change since it was loaded or
// last saved is not encoded again.
bool saveScene(const Scene &scene, const QString &path, QString *error = nullptr,
    const Progress &progress = {});
std::unique_ptr<Scene> loadScene(
    const QString &path, QString *error = nullptr, const Progress &progress = {});
// The older, all-text form of a project file.
bool saveSceneText(const Scene &scene, const QString &path, QString *error = nullptr,
    const Progress &progress = {});

// Artwork taken out of a piece of project JSON. In the text, image i is the
// string token(i); expand() puts the encoded pictures back.
struct EmbeddedImages {
    EmbeddedImages();
    QVector<QImage> images;
    QByteArray nonce; // Random, so no text in a project can look like a token
    QByteArray token(qsizetype i) const;
};
// The PNG file of an image, from the cache when its pixels did not change.
// Empty when the image is too large for the reader.
QByteArray encodedPng(const QImage &image);
QImage decodedPng(const QByteArray &png); // Null when damaged or too large
// Project pieces for the training recorder, at full coordinate precision. The
// skeleton is the whole project with every layer's "drawings" left empty.
QByteArray sceneSkeleton(const Scene &scene, EmbeddedImages *images);
QByteArray drawingFragment(const Drawing &drawing, EmbeddedImages *images);
std::unique_ptr<Scene> sceneFromSkeleton(const QByteArray &text, const EmbeddedImages &images);
Drawing drawingFromFragment(const QByteArray &text, const EmbeddedImages &images);

QJsonObject replayCheckpoint(const Scene &scene); // Full coordinate precision
QJsonObject sceneToJson(const Scene &scene);
std::unique_ptr<Scene> sceneFromJson(const QJsonObject &obj, QString *error = nullptr);

// One effect with its keys, as the project file keeps it.
QJsonObject effectJson(const LayerEffect &effect);
LayerEffect effectFromJsonObject(const QJsonObject &obj);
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
