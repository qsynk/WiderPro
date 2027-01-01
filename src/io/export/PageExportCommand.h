#pragma once

#include "panels/PanelRegistry.h"

#include <QVector>

namespace wp {

// Opens the card to export these parts (all when empty) as a strip.
void exportStripOf(const AppContext &ctx, const QVector<int> &which);

} // namespace wp
