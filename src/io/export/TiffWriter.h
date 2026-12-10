#pragma once

// Minimal baseline TIFF writer for 16-bit RGB / RGBA images (little endian,
// strips, uncompressed or LZW with horizontal predictor). Qt's own TIFF
// support needs an optional plugin, so we write the file ourselves.

#include <QByteArray>
#include <QImage>
#include <QString>

namespace wp::io {

QByteArray encodeTiff16(const QImage &image, bool withAlpha, bool lzw);
bool writeTiff16(const QImage &image, const QString &path, bool withAlpha, bool lzw,
    QString *error = nullptr);

// TIFF flavour of LZW (MSB first, early change), exposed for tests.
QByteArray tiffLzwEncode(const QByteArray &data);
QByteArray tiffLzwDecode(const QByteArray &data, int expectedSize);

} // namespace wp::io
