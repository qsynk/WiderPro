#pragma once

// Fills the pen fields of a ToolEvent from a tablet event. Header only so the
// tests can use it without a CanvasView.

#include "tools/Tool.h"

#include <QPointingDevice>
#include <QTabletEvent>

#include <algorithm>
#include <cmath>

namespace wp {

// `mappedPressure` is the raw pressure already sent through the user's
// pressure curve (done once, by the caller). Tilt is 0 for pens without tilt.
inline void applyTabletToToolEvent(ToolEvent &e, const QTabletEvent &event, double mappedPressure)
{
    auto finite = [](double v) { return std::isfinite(v) ? v : 0.0; };
    e.isTablet = true;
    e.rawPressure = float(std::clamp(finite(event.pressure()), 0.0, 1.0));
    e.pressure = float(std::clamp(finite(mappedPressure), 0.0, 1.0));
    e.tiltX = float(finite(event.xTilt()));
    e.tiltY = float(finite(event.yTilt()));
    e.rotation = float(finite(event.rotation()));
    e.isEraserTip = event.pointerType() == QPointingDevice::PointerType::Eraser;
    if (event.timestamp() != 0)
        e.timestampMs = qint64(event.timestamp());
}

} // namespace wp
