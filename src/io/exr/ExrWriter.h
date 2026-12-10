#pragma once

// OpenEXR scanline writer (single part, half float RGBA, no compression or
// ZIP) written from the OpenEXR file layout specification, plus a small
// reader for the same subset (used to verify files and in the tests).

#include <QByteArray>
#include <QImage>
#include <QString>

#include <vector>

namespace wp::io {

enum class ExrCompression {
    None = 0,
    Zip = 3, // 16 scanlines per block, zlib deflate with byte reordering and delta predictor
};

struct ExrOptions {
    ExrCompression compression = ExrCompression::Zip;
    // Treat the image as sRGB and store linear light (what compositing
    // applications expect from EXR). Alpha is never transformed. Colour is
    // stored premultiplied, as is the EXR convention.
    bool linear = true;
};

quint16 floatToHalf(float f);
float halfToFloat(quint16 h);

QByteArray encodeExr(const QImage &image, const ExrOptions &options = {});
bool writeExr(const QImage &image, const QString &path, const ExrOptions &options = {},
    QString *error = nullptr);

struct ExrImage {
    int width = 0;
    int height = 0;
    int compression = 0;
    std::vector<float> rgba; // width*height*4, straight from the file (premultiplied, linear)
};
// Reads files written by encodeExr (half float RGBA scanline images).
bool decodeExr(const QByteArray &data, ExrImage *out, QString *error = nullptr);

} // namespace wp::io
