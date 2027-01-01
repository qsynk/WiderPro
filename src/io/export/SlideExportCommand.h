#pragma once

#include "panels/PanelRegistry.h"

#include <QVector>

namespace wp {

// Opens the card to export these slides (all when empty).
void exportSlidesOf(const AppContext &ctx, const QVector<int> &which);

} // namespace wp
