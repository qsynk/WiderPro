#pragma once

// The clean-up check (G139) for connected apps.

#include "agent/Wpl.h"

#include <optional>

namespace wp::agent {

// cleanup [layer] [gap=px] [speck=px] [hole=px] lists what is found;
// cleanup fix [N] repairs the safe ones, or that one. Nothing when `line` is
// no cleanup verb. Places are on the 0..1000 page.
std::optional<Reply> cleanOperation(Document &doc, const QString &line, double grid);

} // namespace wp::agent
