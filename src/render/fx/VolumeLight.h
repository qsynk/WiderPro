#pragma once
#include "core/Layer.h"
namespace wp::fx {
bool movingLight(const LayerEffect &);
void volumeLight(
    QImage &, const LayerEffect &, double pixelsPerUnit, int frame, const QTransform *stageToPixel);
}
