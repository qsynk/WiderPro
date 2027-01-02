#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/tabs/ProjectTabs.h"

namespace {

wp::ProjectTabs *tabs(const wp::AppContext &c)
{
    auto *window = qobject_cast<wp::MainWindow *>(c.window);
    return window ? window->tabs() : nullptr;
}

bool several(const wp::AppContext &c)
{
    return tabs(c) && tabs(c)->count() > 1;
}

} // namespace

WP_REGISTER_COMMAND({ "file.close", QT_TRANSLATE_NOOP("wp::Commands", "Close Project"), "File", 192,
    "Ctrl+W", [](const wp::AppContext &c) {
        if (tabs(c))
            tabs(c)->close(tabs(c)->current());
    } })
WP_REGISTER_COMMAND({ "file.reopenClosed", QT_TRANSLATE_NOOP("wp::Commands", "Reopen Closed Project"), "File", 193,
    "Ctrl+Shift+T", [](const wp::AppContext &c) { tabs(c)->reopenClosed(); },
    [](const wp::AppContext &c) { return tabs(c) && tabs(c)->hasClosed(); } })
WP_REGISTER_COMMAND({ "file.reopenLast", QT_TRANSLATE_NOOP("wp::Commands", "Reopen Last Projects"), "File", 194, {},
    [](const wp::AppContext &c) { tabs(c)->restoreLast(); },
    [](const wp::AppContext &c) { return tabs(c) && tabs(c)->hasLast(); } })
WP_REGISTER_COMMAND({ "window.nextProject", QT_TRANSLATE_NOOP("wp::Commands", "Next Project"), "Window", 60,
    "Ctrl+Tab", [](const wp::AppContext &c) { tabs(c)->step(1); }, several })
WP_REGISTER_COMMAND({ "window.previousProject", QT_TRANSLATE_NOOP("wp::Commands", "Previous Project"), "Window", 61,
    "Ctrl+Shift+Tab", [](const wp::AppContext &c) { tabs(c)->step(-1); }, several })
