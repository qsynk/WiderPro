#pragma once

#include "core/Pages.h"

#include <QString>

class QMenu;

namespace wp::menufit {

// Whether a menu command belongs to a kind of project. What does not is left
// out of the menus; its shortcut and the command search still work.
bool fits(const QString &commandId, ProjectKind kind);

// Other words for a command in a kind of project, untranslated, or nullptr.
const char *words(const QString &commandId, ProjectKind kind);

// For a menu about to open: leaves out what does not fit, and submenus that
// would be empty. `everything` shows all (the Studio workspace).
void prune(QMenu *menu, ProjectKind kind, bool everything);
void restore(QMenu *menu); // When it closes

// Whether anything in the menu fits.
bool anyFits(const QMenu *menu, ProjectKind kind);

} // namespace wp::menufit
