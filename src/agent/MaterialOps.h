#pragma once

// The materials of the library folder (G79, G81) for connected apps. A
// material is named by its path inside that folder.

#include "agent/Wpl.h"

#include <optional>

namespace wp::agent {

// material list [FOLDER] [find=TEXT] | use NAME [X Y] | tag NAME [WORD...] |
// favourite NAME on|off | keep palette|brush|tone|look [FOLDER] |
// import FOLDER | export FILE.wpmat [FOLDER]. Nothing when `line` is none.
std::optional<Reply> materialOperation(const AppContext &ctx, const QString &line, double grid);

} // namespace wp::agent
