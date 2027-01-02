#pragma once

#include "agent/Wpl.h"

#include <QStringList>

namespace wp::agent {

bool isComicOperation(const QString &verb); // panel, tone, lines
// Whether the words after the verb make a new layer and choose it.
bool makesLayers(const QStringList &words);
// One of them, on the current layer and frame. Places are grid units.
Reply comicOperation(const AppContext &ctx, const QString &line, double grid, const QColor &ink);

} // namespace wp::agent
