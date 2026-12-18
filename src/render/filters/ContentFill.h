#pragma once

#include "core/Selection.h"
#include "render/filters/BitmapFilters.h"

#include <QTransform>

namespace wp::filters {
// The caller applies fractional selection coverage once when committing.
Result contentFill(const QImage &input, const SelectionMask &selection,
    const QTransform &pixelToStage, const std::atomic_bool *cancel = nullptr);
}
