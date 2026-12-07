#pragma once

#include "panels/PanelRegistry.h"

#include <QKeySequence>
#include <QString>
#include <QVector>

#include <functional>

namespace wp {

// A menu command. Modules register commands in their .cpp files and the main
// window places them in its menus, so features never need to edit MainWindow:
//
//   WP_REGISTER_COMMAND({"file.exportFrames", QT_TRANSLATE_NOOP("wp::Commands", "Export..."),
//                        "File", 520, "Ctrl+E",
//                        [](const wp::AppContext &ctx) { ... }})
//
// `menu` is a top-level menu name (File, Edit, View, Drawing, Animation,
// Timeline, Layer, Scene, Window, Help) optionally followed by "/Submenu".
// Commands are sorted by `order`; a separator goes between hundreds
// (e.g. 410 and 520 are in different groups).
// Shortcut given as portable text ("Ctrl+Shift+S") or a standard key. It is
// turned into a QKeySequence only once the application exists (QKeySequence
// must not be built during static initialisation).
struct ShortcutSpec {
    ShortcutSpec() = default;
    ShortcutSpec(const char *portableText)
        : text(QString::fromLatin1(portableText))
    {
    }
    ShortcutSpec(QKeySequence::StandardKey key)
        : standard(key)
    {
    }
    QKeySequence resolve() const
    {
        if (standard != QKeySequence::UnknownKey)
            return QKeySequence(standard);
        return QKeySequence(text, QKeySequence::PortableText);
    }
    QString text;
    QKeySequence::StandardKey standard = QKeySequence::UnknownKey;
};

struct CommandInfo {
    QString id;
    const char *text; // Untranslated (QT_TRANSLATE_NOOP("wp::Commands", ...))
    QString menu;
    int order = 500;
    ShortcutSpec shortcut; // "Ctrl+E", QKeySequence::Save, or {} for none
    std::function<void(const AppContext &)> run;
    std::function<bool(const AppContext &)> enabled; // Optional
    std::function<bool(const AppContext &)> checked; // Optional: makes the action checkable
    QString icon; // Optional icon name
};

class CommandRegistry {
public:
    static bool add(const CommandInfo &info);
    static QVector<CommandInfo> commands(); // Sorted by menu, then order
};

} // namespace wp

#define WP_CMD_CONCAT_INNER(a, b) a##b
#define WP_CMD_CONCAT(a, b) WP_CMD_CONCAT_INNER(a, b)
#define WP_REGISTER_COMMAND(...)                                                                   \
    namespace {                                                                                    \
        [[maybe_unused]] const bool WP_CMD_CONCAT(wpCommandRegistered_, __LINE__)                  \
            = ::wp::CommandRegistry::add(::wp::CommandInfo __VA_ARGS__);                           \
    }
