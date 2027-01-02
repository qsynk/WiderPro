#pragma once

#include "agent/Wpl.h"

namespace wp::agent {

// What is set for a whole cut or a layer in dialogs: cut information, flags,
// eases, background, correction layers, cel playback, layer sets, tidying up.
bool isProjectOperation(const QString &verb);
Reply projectOperation(const AppContext &ctx, const QString &line, int frame);

} // namespace wp::agent
