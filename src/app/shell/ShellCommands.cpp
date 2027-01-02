// Commands of the universal shell: command palette, pages, welcome screen, cut
// information, colour swap and the gesture reference in the Help menu.

#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/shell/PageManager.h"

#include <QMessageBox>

namespace {

wp::MainWindow *mw(const wp::AppContext &c)
{
    return static_cast<wp::MainWindow *>(c.window);
}

void showGestureHelp(const wp::AppContext &c)
{
    const QString html = QObject::tr(
        "<h3>Canvas gestures</h3>"
        "<table cellspacing=\"6\">"
        "<tr><td><b>Hold Tab</b></td><td>Radial tool menu: move over a slot and release. "
        "Right-click a slot to assign the current tool.</td></tr>"
        "<tr><td><b>Hold the pen button</b></td><td>The same radial menu (press and hold the "
        "side button, or the right mouse button, for a quarter of a second).</td></tr>"
        "<tr><td><b>Ctrl+Alt + drag</b></td><td>Resize the brush, pencil or eraser: drag "
        "sideways.</td></tr>"
        "<tr><td><b>Ctrl+Alt+Shift + drag</b></td><td>Change the brush opacity.</td></tr>"
        "<tr><td><b>R + drag</b></td><td>Rotate the view (this replaced Ctrl+Alt + drag). "
        "Shift+X resets the rotation.</td></tr>"
        "<tr><td><b>Space + drag</b></td><td>Pan. Space+Ctrl + drag zooms.</td></tr>"
        "<tr><td><b>Ctrl+Shift+P</b></td><td>Command palette: run any command, switch a tool, "
        "show a panel or go to a page.</td></tr>"
        "<tr><td><b>Ctrl+1 ... Ctrl+6</b></td><td>Draw, Animate, Timesheet, Paint, Composite, "
        "Export pages.</td></tr>"
        "<tr><td><b>X</b></td><td>Swap the foreground and background colour.</td></tr>"
        "</table>");
    QMessageBox::information(c.window, QObject::tr("Canvas Gestures"), html);
}

} // namespace

WP_REGISTER_COMMAND({ "shell.palette", QT_TRANSLATE_NOOP("wp::Commands", "Command Palette..."),
    "Window", 50, "Ctrl+Shift+P",
    [](const wp::AppContext &c) { mw(c)->showCommandPalette(); }, {}, {}, "actions/search" })

WP_REGISTER_COMMAND({ "shell.page.draw", QT_TRANSLATE_NOOP("wp::Commands", "Draw Page"),
    "Window/Pages", 100, "Ctrl+1", [](const wp::AppContext &c) { mw(c)->switchPage("draw"); } })
WP_REGISTER_COMMAND({ "shell.page.animate", QT_TRANSLATE_NOOP("wp::Commands", "Animate Page"),
    "Window/Pages", 101, "Ctrl+2", [](const wp::AppContext &c) { mw(c)->switchPage("animate"); } })
WP_REGISTER_COMMAND({ "shell.page.timesheet", QT_TRANSLATE_NOOP("wp::Commands", "Timesheet Page"),
    "Window/Pages", 102, "Ctrl+3",
    [](const wp::AppContext &c) { mw(c)->switchPage("timesheet"); } })
WP_REGISTER_COMMAND({ "shell.page.paint", QT_TRANSLATE_NOOP("wp::Commands", "Paint Page"),
    "Window/Pages", 103, "Ctrl+4", [](const wp::AppContext &c) { mw(c)->switchPage("paint"); } })
WP_REGISTER_COMMAND({ "shell.page.composite", QT_TRANSLATE_NOOP("wp::Commands", "Compositing Page"),
    "Window/Pages", 104, "Ctrl+5",
    [](const wp::AppContext &c) { mw(c)->switchPage("composite"); } })
WP_REGISTER_COMMAND({ "shell.page.export", QT_TRANSLATE_NOOP("wp::Commands", "Export Page"),
    "Window/Pages", 105, "Ctrl+6", [](const wp::AppContext &c) { mw(c)->switchPage("export"); } })
WP_REGISTER_COMMAND({ "shell.page.space", QT_TRANSLATE_NOOP("wp::Commands", "3D Page"),
    "Window/Pages", 105, {}, [](const wp::AppContext &c) { mw(c)->switchPage("space"); } })
WP_REGISTER_COMMAND({ "shell.page.webtoon", QT_TRANSLATE_NOOP("wp::Commands", "Webtoon Page"),
    "Window/Pages", 106, {}, [](const wp::AppContext &c) { mw(c)->switchPage("webtoon"); } })
WP_REGISTER_COMMAND({ "shell.page.slides", QT_TRANSLATE_NOOP("wp::Commands", "Slides Page"),
    "Window/Pages", 107, {}, [](const wp::AppContext &c) { mw(c)->switchPage("slides"); } })
WP_REGISTER_COMMAND({ "shell.page.storyboard", QT_TRANSLATE_NOOP("wp::Commands", "Storyboard Page"),
    "Window/Pages", 109, {}, [](const wp::AppContext &c) { mw(c)->switchPage("storyboard"); } })
WP_REGISTER_COMMAND({ "shell.page.studio", QT_TRANSLATE_NOOP("wp::Commands", "Studio Page"),
    "Window/Pages", 108, {}, [](const wp::AppContext &c) { mw(c)->switchPage("studio"); } })
WP_REGISTER_COMMAND({ "shell.savePage", QT_TRANSLATE_NOOP("wp::Commands", "Save Page Layout"),
    "Window/Pages", 200, {}, [](const wp::AppContext &c) { mw(c)->savePageLayout(); } })
WP_REGISTER_COMMAND({ "shell.resetPage", QT_TRANSLATE_NOOP("wp::Commands", "Reset Page"),
    "Window/Pages", 210, {}, [](const wp::AppContext &c) { mw(c)->resetPage(); } })

WP_REGISTER_COMMAND({ "file.welcome", QT_TRANSLATE_NOOP("wp::Commands", "Home"),
    "File", 190, {}, [](const wp::AppContext &c) { mw(c)->showStart(); }, {}, {}, "actions/home" })
WP_REGISTER_COMMAND({ "shell.cutInfo", QT_TRANSLATE_NOOP("wp::Commands", "Cut Information..."),
    "Scene", 50, {}, [](const wp::AppContext &c) { mw(c)->showCutInfo(); } })
WP_REGISTER_COMMAND({ "shell.swapColours",
    QT_TRANSLATE_NOOP("wp::Commands", "Swap Foreground and Background Colours"), "Drawing", 620,
    "X", [](const wp::AppContext &c) { mw(c)->swapColours(); } })
WP_REGISTER_COMMAND({ "help.canvasGestures", QT_TRANSLATE_NOOP("wp::Commands", "Canvas Gestures..."),
    "Help", 120, {}, [](const wp::AppContext &c) { showGestureHelp(c); } })
