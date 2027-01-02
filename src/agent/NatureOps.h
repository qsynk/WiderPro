#pragma once

// `nature NAME [key=value ...]` and `nature draw A-B` for connected apps.

#include <QString>

namespace wp {
struct AppContext;
}

namespace wp::agent {

struct Reply;

bool isNatureOperation(const QString &verb);
Reply natureOperation(const AppContext &ctx, const QString &line);
QString natureHelp();

} // namespace wp::agent
