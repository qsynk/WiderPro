#pragma once

// Truevision TGA writer and reader (32-bit BGRA with straight alpha, or 24-bit BGR),
// uncompressed (type 2) or run-length encoded (type 10). Qt's own TGA support needs an
// optional image-format plugin, so the files are written and read here.

#include <QByteArray>
#include <QImage>
#include <QString>

namespace wp::io {

constexpr int kTgaHeaderSize = 18;
constexpr int kTgaFooterSize = 26; // TGA 2.0 footer ("TRUEVISION-XFILE.")

// `withAlpha`: 32-bit BGRA (alpha descriptor bits 8); otherwise 24-bit BGR (alpha dropped).
// Rows are stored top to bottom (descriptor bit 5). RLE packets never cross a scanline.
QByteArray encodeTga(const QImage &image, bool rle, bool withAlpha = true);
bool writeTga(const QImage &image, const QString &path, bool rle, bool withAlpha = true,
    QString *error = nullptr);

// Reads types 2 and 10 with 24 or 32 bits per pixel (either origin). Null on malformed or
// oversized input (width and height are limited to 16384, and data is bounds-checked).
QImage decodeTga(const QByteArray &data, QString *error = nullptr);

} // namespace wp::io
