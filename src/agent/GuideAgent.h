#pragma once

#include "agent/Wpl.h"

namespace wp::agent {

// Rulers for connected clients (places are on the page, as marks are; they hold
// for gestures made with `pen` while view.alignWithGuides is on):
//   ruler X Y DEG [step=15] [marks=PX|golden=PX] [layer=ID]
//   ruler list            ruler rm N|all
bool isGuideOperation(const QString &verb);
Reply guideOperation(const AppContext &ctx, const QString &line, int frame, double grid);

} // namespace wp::agent
