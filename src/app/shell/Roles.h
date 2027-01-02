#pragma once

// Work views for the steps of an animation production (G200): key animation,
// in-between, painting and effects. Each is a workspace of its own that shows
// only the tools of that step in the tool strip. The other tools keep their
// keys and can be put back with the strip's menu.

#include "app/shell/PageManager.h"

#include <QStringList>

namespace wp::roles {

bool isRole(const QString &pageId);
// The slots of the tool strip (ToolStrip::defaultSlots) a role uses.
QStringList toolSlots(const QString &pageId);
QVector<PageDef> pages();

} // namespace wp::roles
