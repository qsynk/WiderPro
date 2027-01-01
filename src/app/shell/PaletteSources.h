#pragma once

#include "app/shell/CommandPalette.h"

#include <QVector>

namespace wp {

class Scene;

// What the search offers besides commands: settings, brushes, the layers of the
// scene and the recent files.
void addPaletteExtras(QVector<PaletteEntry> &entries, const Scene *scene);

} // namespace wp
