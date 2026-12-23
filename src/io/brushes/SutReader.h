#pragma once

// Clip Studio Paint brush files (.sut single sub-tool, .sutg sub-tool group).
//
// A .sut / .sutg file is a SQLite 3 database (or a CSFCHUNK container wrapping
// a CHNKSQLi database) with Node, Variant and MaterialFile tables. Embedded
// brush tips and paper textures may be standard raster images (PNG/BMP/JPEG/
// TIFF/WebP), C2F material containers, or mini CSFCHUNK/.layer documents.
//
// Input is treated as untrusted: file size, row counts, material payload sizes,
// decoded pixel counts and numeric parameters are all bounded and validated.

#include "core/BrushPreset.h"

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

namespace wp {

class BrushLibrary;

namespace sut {
    constexpr qint64 kMaxFileSize = Q_INT64_C(256) * 1024 * 1024;
    constexpr int kMaxNodes = 2000;
    constexpr int kMaxBrushes = 500;
    constexpr int kMaxVariants = 4000;
    constexpr int kMaxMaterials = 2000;
    constexpr int kMaxMaterialBytes = 32 * 1024 * 1024;
    constexpr int kMaxTipSide = 4096;
    constexpr qint64 kMaxTotalPixels = Q_INT64_C(128) * 1024 * 1024;
    constexpr int kStoredTipSize = 1024;
} // namespace sut

struct SutBrush {
    BrushPreset preset;
    QString folder; // Parent group/folder name inside a .sutg hierarchy, if any
};

struct SutFile {
    QVector<SutBrush> brushes;
    int skippedBrushes = 0;
    QStringList warnings;
    QString error; // Set when the file could not be read or held no brushes
};

SutFile readSut(const QByteArray &data, const QString &fallbackName = {});
SutFile readSutFile(const QString &path);

// Imports all brushes from a .sut / .sutg file into `library` (defaults to
// BrushLibrary::instance()). Returns the imported preset ids. `unsaved` counts
// the brushes that are in the library but could not be written to disk.
QStringList importSutFile(const QString &path, BrushLibrary *library = nullptr,
    QStringList *warnings = nullptr, QString *error = nullptr, int *unsaved = nullptr);

} // namespace wp
