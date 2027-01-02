#pragma once

#include "agent/Wpl.h"

namespace wp::agent {

// What a person does with a card or a dialog on the art of a drawing or on the
// whole canvas, one line each: filter, colours, trace, inbetween, align,
// distribute, canvas, resolution, cel, repeat. All work alone and in scripts.
bool isArtOperation(const QString &verb);
Reply artOperation(const AppContext &ctx, const QString &line);
QString artHelp(); // wp_help art

} // namespace wp::agent
