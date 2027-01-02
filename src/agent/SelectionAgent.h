#pragma once

#include "agent/Wpl.h"

namespace wp::agent {

// The selection area for connected clients (places are on the page, as marks):
//   sel rect X Y W H            sel poly X Y X Y X Y ...
//   sel lasso X Y X Y ...       the magnetic lasso, traced through these points
//   ... each with add|sub|and at the end to combine with what is selected
//   sel fill|clear|copy|invert|none    sel grow N    sel shrink N (page pixels)
bool isSelectionOperation(const QString &verb);
Reply selectionOperation(const AppContext &ctx, const QString &line, int frame, double grid);

} // namespace wp::agent
