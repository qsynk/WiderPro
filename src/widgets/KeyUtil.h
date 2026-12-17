#pragma once

#include <QKeyEvent>

namespace wp {

// True when a key event carries no Ctrl/Alt/Meta (Shift and keypad are fine). A null event is
// not a plain key.
// ShortcutOverride handlers use it so a widget only claims plain keys and
// leaves chords such as Ctrl+Left to the global shortcuts.
inline bool isPlainKey(const QKeyEvent *e)
{
    return e && !(e->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
}

} // namespace wp
