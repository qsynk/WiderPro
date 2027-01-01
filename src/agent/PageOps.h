#pragma once

#include "agent/Wpl.h"

#include <optional>

namespace wp::agent {

// Pages for connected clients: pg N, pg+ [NAME], pg-, pg height PX,
// pg name TEXT, pg notes TEXT. Alone or inside a script.
bool isPageOperation(const QString &verb);
Reply pageOperation(const AppContext &ctx, const QString &line);
// `wp_get pages`: one short line a page, from `offset` on.
Reply listPages(Document &doc, int offset);

} // namespace wp::agent
