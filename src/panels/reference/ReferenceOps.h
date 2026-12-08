#pragma once

#include "core/Types.h"

#include <QColor>

namespace wp {
class Document;
}

namespace wp::reference {

// Selects the solid swatch matching `color` (opaque), or adds a swatch
// "Ref #rrggbb" to the first palette (creating one when none exists), and makes
// it the current colour. Returns the colour id (0 on failure).
ColorId pickColor(Document *doc, const QColor &color);

} // namespace wp::reference
