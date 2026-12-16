#pragma once

#include "core/Scene.h"

#include <QColor>
#include <QImage>
#include <QSize>

namespace wp {

// Version compare (G128): two takes drawn on paper and combined as an
// onion-style overlay, a difference image or side by side. Read-only: no
// Document or Scene is modified.

// One take: a whole frame of a scene (layer == 0) or one drawing of a layer.
struct CompareTake {
    const Scene *scene = nullptr;
    int frame = 0;
    Uid layer = 0;
    QString drawing; // Used with `layer`
};

struct CompareOptions {
    enum class Mode {
        Overlay, // A in red, B in green, blended by `opacity`
        Difference, // Inverted absolute difference: identical = white
        SideBySide,
    };
    Mode mode = Mode::Overlay;
    double opacity = 0.5; // Overlay: 0 = only A, 1 = only B
    QColor tintA { 230, 60, 60 };
    QColor tintB { 40, 170, 80 };
};

// Renders a take at `size` (camera frame fitted to it) over white paper.
QImage renderTake(const CompareTake &take, const QSize &size);

// Combines two equally sized takes.
QImage compareImages(const QImage &a, const QImage &b, const CompareOptions &options);

// Pixels whose channels differ by more than `threshold` (0..255) and the share
// of all pixels. Images of different size count as entirely different.
struct DifferenceStats {
    int differing = 0;
    int total = 0;
    double ratio() const { return total > 0 ? double(differing) / double(total) : 0.0; }
};
DifferenceStats imageDifference(const QImage &a, const QImage &b, int threshold = 8);

} // namespace wp
