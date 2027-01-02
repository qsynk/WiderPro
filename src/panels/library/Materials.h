#pragma once

// The materials kept in the library folder besides symbols and layer templates
// (G79, G81): pictures and textures, palettes, brushes, tones, looks and 3D
// objects; their tags, bringing in folders, and one file to share them.

#include "panels/library/LibraryStore.h"

#include <QImage>
#include <QMap>
#include <QSize>

#include <optional>

namespace wp::library {

inline constexpr const char *kToneExtension = "wptone";
inline constexpr const char *kLookExtension = "wplook";
inline constexpr const char *kPackExtension = "wpmat";

// What kind of material a file is; nothing for other files.
std::optional<Entry::Kind> kindOfFile(const QString &path);
// The chips of the panel: "symbols", "pictures", "tones", "brushes",
// "palettes", "models", "looks"; empty for a folder.
QString groupOf(Entry::Kind kind);
QStringList groups();
QString groupName(const QString &group);

// All materials below `dir`, folders left out.
QVector<Entry> allEntries(const QString &root, const QString &dir);
// `path` is the file of a material inside `root`.
QStringList tags(const QString &root, const QString &path);
void setTags(const QString &root, const QString &path, const QStringList &tags);
// The tags and favourite of a file or folder that moved or went ("" = went).
void moved(const QString &root, const QString &from, const QString &to);
bool matches(const QString &root, const Entry &entry, const QString &text);

// A picture of a palette, tone or picture file; null for the others.
QImage materialPicture(const Entry &entry, const QSize &size);

// Puts a palette, tone, look, brush or picture to use; one undo step where the
// project changes. `stage`: where a picture goes.
bool use(Document &doc, const Entry &entry, const QPointF *stage = nullptr, QString *error = nullptr,
    Layer **made = nullptr);

// Keeps something of the project as a material in `dir`; returns the file.
// "palette" (the one in hand), "tone" (of the current layer), "look" (the
// shot's nodes), "brush" (the one in use).
QString keepMaterial(const Document &doc, const QString &what, const QString &dir, QString *error = nullptr);

// Copies the materials of a folder (and its folders) into `dir`. Returns how
// many came.
int importFolder(const QString &from, const QString &dir);
// One file with everything below `dir`, its tags included.
int exportPack(const QString &root, const QString &dir, const QString &file, QString *error = nullptr);
// Unpacks it into a folder of its own in `dir`. Returns how many came.
int importPack(const QString &root, const QString &file, const QString &dir, QString *error = nullptr);

} // namespace wp::library
