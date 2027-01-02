#pragma once

// Verbs that change how the window shows the project: nothing in the project
// itself.

#include "agent/Wpl.h"

#include <optional>

namespace wp::agent {

// Nothing when `line` is none of them.
std::optional<Reply> viewOperation(const AppContext &ctx, const QString &line);

} // namespace wp::agent
