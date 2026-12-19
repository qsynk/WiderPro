#pragma once
#include "agent/Wpl.h"
#include "panels/PanelRegistry.h"

#include <optional>

namespace wp::agent {
Reply reference(AppContext ctx, const QString &topic);
Reply inspect(AppContext ctx, const QString &what);
std::optional<Reply> control(AppContext ctx, const QString &script);
}
