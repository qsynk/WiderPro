#pragma once

// Photoshop brush files (.abr): sampled brush tips of ABR v1/v2 and v6+
// (8BIM "samp" blocks, with names and spacing from the "desc" block when it
// can be read). The input is untrusted: every read is bounds-checked, sizes
// and counts are capped, and nothing here crashes on garbage.

#include <QByteArray>
#include <QImage>
#include <QString>
#include <QVector>

namespace wp {

struct AbrTip {
    QString name; // May be empty
    QImage image; // Format_Grayscale8, white = paint
    double spacing = 0.0; // Fraction of the tip size; 0 = not stored in the file
    // A computed (round) brush has no picture, only these.
    double diameter = 30.0;
    double hardness = 1.0, roundness = 1.0, angle = 0.0;
};

struct AbrFile {
    int version = 0; // The ABR major version (1, 2, 6, 7, 10...)
    QVector<AbrTip> tips;
    int skippedBrushes = 0; // Computed brushes, damaged or oversized tips
    QString error; // Set when no tip could be read
};

namespace abr {
    constexpr int kMaxTipSize = 4096; // Pixels per side
    constexpr int kMaxTips = 1000;
    constexpr qint64 kMaxTotalPixels = 128LL * 1024 * 1024;
    constexpr int kStoredTipSize = 1024; // Larger tips are scaled down to this
} // namespace abr

AbrFile readAbr(const QByteArray &data);
AbrFile readAbrFile(const QString &path);

} // namespace wp
