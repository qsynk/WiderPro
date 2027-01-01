#pragma once

// Brush files of any kind, read into presets. Everything read is untrusted:
// sizes and counts are capped, broken files give a message instead of a crash,
// and locked (encrypted) files are refused, never opened.

#include "core/BrushPreset.h"

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

namespace wp {

struct BrushImport {
    QVector<BrushPreset> brushes; // Without ids; groups set
    QStringList notes; // What had no counterpart, and what was left out
    QString error; // Set when nothing could be read

    void note(const QString &text)
    {
        if (!notes.contains(text) && notes.size() < 40)
            notes.push_back(text);
    }
    void take(BrushImport &&other);
};

namespace brushimport {
    constexpr qint64 kMaxFile = 256LL * 1024 * 1024;
    constexpr qint64 kMaxEntry = 32LL * 1024 * 1024; // One file in an archive
    constexpr qint64 kMaxUnpacked = 512LL * 1024 * 1024; // All files read from one archive
    constexpr int kMaxBrushes = 1000;
    constexpr int kMaxSide = 4096; // Of a picture
    constexpr qint64 kMaxPixels = 128LL * 1024 * 1024;
} // namespace brushimport

// The suffixes importBrushes() knows, without pictures.
QStringList brushFileSuffixes();
bool isBrushFile(const QString &path);

BrushImport importBrushes(const QString &path);
// The same for data in memory; `name` is a file name and decides the kind.
BrushImport readBrushData(const QByteArray &data, const QString &name);

// Several brushes in one file of our own, to share.
QByteArray writeBrushSet(const QVector<BrushPreset> &brushes, const QString &name);

// ---- Readers of single kinds ------------------------------------------------

// Files by lower-case name, for brushes that refer to pictures beside them.
using BrushFiles = QHash<QString, QByteArray>;

// A single archived brush: its settings, shape and grain.
BrushImport readArchiveBrush(const QByteArray &settings, const QByteArray &shape, const QByteArray &grain,
    const QString &fallbackName);
BrushImport readGbr(const QByteArray &data, const QString &fallbackName);
BrushImport readGih(const QByteArray &data, const QString &fallbackName);
BrushImport readKpp(const QByteArray &data, const QString &fallbackName, const BrushFiles &beside = {});

// A grey picture of bounded size from picture data; null when unreadable.
QImage decodeBrushPicture(const QByteArray &data);

} // namespace wp
