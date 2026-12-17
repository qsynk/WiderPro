#pragma once

#include "core/Document.h"

#include <functional>

namespace wp::paint {

enum class Mode { Linear, Radial, Freeform, Map, Threshold, Invert };
struct Gradient {
    Mode mode = Mode::Linear;
    QPointF from, to;
    QGradientStops stops;
    QVector<QPair<QPointF, QColor>> pins;
    bool dither = false;
    bool perceptual = false;
    int threshold = 128;
};
bool isFill(Mode mode);
QGradientStops stopsFor(const Document &doc, QColor end);
using Continue = std::function<bool(int)>;
QString apply(Document &doc, const Gradient &gradient, const Continue &progress = { });
} // namespace wp::paint
