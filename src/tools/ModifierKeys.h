#pragma once

// What Shift, Ctrl, Alt and Space do while one of them is held and the pen goes
// down, set for each tool (G77). "Its own" leaves the key to the tool.

#include <QString>
#include <QStringList>
#include <Qt>

class QWidget;

namespace wp {
class Tool;
class ToolManager;
}

namespace wp::modkeys {

enum class Key { Shift, Ctrl, Alt, Space };
inline constexpr int kKeys = 4;

// "own", "nothing", "pan", "rotate", "zoom", "size", or "use:<tool id>".
QStringList actions(const Tool *tool);
QString actionName(const QString &action, const ToolManager *tools);
QString keyName(Key key);
QString keyId(Key key); // "shift"...

QString defaultAction(const QString &toolId, Key key);
QString action(const QString &toolId, Key key);
// An empty action: back to the default.
void setAction(const QString &toolId, Key key, const QString &action);

// The single key in `modifiers`, when exactly one of the three is held.
int singleKey(Qt::KeyboardModifiers modifiers);

// A folded section "Modifier keys" at the end of a tool's options.
void addOptions(const Tool *tool, QWidget *options);

} // namespace wp::modkeys
