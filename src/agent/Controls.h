#pragma once
#include "agent/Wpl.h"
#include "panels/PanelRegistry.h"

#include <optional>

namespace wp::agent {
Reply reference(AppContext ctx, const QString &topic);
Reply inspect(AppContext ctx, const QString &what);
std::optional<Reply> control(AppContext ctx, const QString &script);
// The value of a parameter from its text; nothing when it does not fit.
std::optional<QVariant> effectValue(
    LayerEffect::Type type, const QString &key, const QString &text, Document &doc);
}
