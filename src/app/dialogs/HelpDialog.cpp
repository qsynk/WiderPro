#include "app/dialogs/HelpDialog.h"

#include "app/CommandRegistry.h"
#include "app/Theme.h"
#include "app/prefs/PreferencesDialog.h"

#include <QCoreApplication>
#include <QMainWindow>
#include <QDialogButtonBox>
#include <QTextBrowser>
#include <QVBoxLayout>

namespace wp {

namespace {

QString section(const QString &title, const QString &body)
{
    return QStringLiteral("<h2>%1</h2>%2").arg(title.toHtmlEscaped(), body);
}

} // namespace

QString HelpDialog::buildHtml()
{
    const ThemeColors &c = Theme::colors();
    QString html = QStringLiteral(
        "<html><head><style>"
        "body{color:%1;font-size:13px;}"
        "h1{color:%1;font-size:22px;margin-bottom:2px;}"
        "h2{color:%2;font-size:15px;margin-top:20px;margin-bottom:4px;}"
        "p,li{color:%1;line-height:140%;}"
        "li{margin-bottom:3px;}"
        "b{color:%1;}"
        ".dim{color:%3;}"
        "</style></head><body>")
                         .arg(c.text.name(), c.accent.name(), c.textDim.name());
    html += QStringLiteral("<h1>%1</h1><p class='dim'>%2</p>")
                .arg(tr("Getting Started"),
                    tr("A quick tour of the WiderPro workspace. Press F1 any time to reopen this "
                       "guide."));

    html += section(tr("The workspace"),
        QStringLiteral("<p>%1</p><ul><li>%2</li><li>%3</li><li>%4</li><li>%5</li></ul>")
            .arg(tr("The window is built from dockable panels, arranged by <b>pages</b>. Drag a "
                    "panel's title to move it, drop it on another panel to tab them, and use the "
                    "Window menu to show or hide panels."),
                tr("<b>Camera View</b> in the centre is where you draw. Scroll or pinch to zoom, "
                   "hold Space and drag to pan."),
                tr("<b>Tools</b> sit in the toolbar on the left; the bar above the canvas shows "
                   "the options of the active tool."),
                tr("The <b>Timeline</b> at the bottom holds the layers and the timing; the "
                   "<b>Timesheet</b> page shows the same timing as a printable exposure sheet."),
                tr("<b>Colour</b>, <b>Layers</b>, <b>Library</b>, <b>Reference</b> and "
                   "<b>Onion Skin</b> panels are on the right.")));

    html += section(tr("Pages and the top bar"),
        QStringLiteral("<p>%1</p><ul><li>%2</li><li>%3</li><li>%4</li></ul>")
            .arg(tr("The top bar holds the menus, the page tabs and quick actions."),
                tr("<b>Pages</b> (Draw, Animate, Timesheet, Paint, Composite, Export) are saved "
                   "panel layouts for each stage of production. Click a tab or press "
                   "<b>Ctrl+1</b> to <b>Ctrl+6</b> to switch."),
                tr("The <b>cut chip</b> shows the scene name and cut information; click it to "
                   "edit. <b>Undo</b> and <b>Redo</b> buttons sit next to it."),
                tr("The <b>Commands</b> button opens the command palette.")));

    html += section(tr("Command palette and radial menu"),
        QStringLiteral("<p>%1</p><ul><li>%2</li><li>%3</li></ul>")
            .arg(tr("Two shortcuts keep the tools within reach without menu hunting."),
                tr("<b>Ctrl+Shift+P</b> opens the <b>command palette</b>: type to run any "
                   "command, switch a tool, show a panel or go to a page."),
                tr("<b>Hold Tab</b> (or the pen side button) over the canvas for the "
                   "<b>radial menu</b>: move over a slot and release to pick that tool. "
                   "Right-click a slot to assign the current tool to it.")));

    html += section(tr("Layers panel"),
        QStringLiteral("<p>%1</p>")
            .arg(tr("The <b>Layers</b> panel lists the scene as a tree. Toggle visibility and "
                    "lock from the row, drag to reorder or parent, search and filter at the top, "
                    "and right-click a layer for rename, duplicate, delete and colour labels. "
                    "Layer Properties shows blend mode, opacity, transform and effects of the "
                    "selected layer.")));

    html += section(tr("Layers and art layers"),
        QStringLiteral("<p>%1</p><ul><li>%2</li><li>%3</li></ul>")
            .arg(tr("A scene is a stack of layers: drawing layers, pegs (pure transforms) and "
                    "groups. Add them from the Layer menu."),
                tr("Every drawing has four <b>art layers</b>: Underlay, Colour, Line and Overlay. "
                   "Each one can be vector or bitmap. Draw rough work on the Underlay, clean "
                   "line on Line, flat colour on Colour."),
                tr("Lock or hide a layer from the timeline; locked and hidden layers cannot be "
                   "drawn on.")));

    html += section(tr("Drawing tools"),
        QStringLiteral("<p>%1</p><ul><li>%2</li><li>%3</li><li>%4</li></ul>")
            .arg(tr("Pick a tool in the toolbar or with its shortcut (hold the key for a "
                    "temporary switch)."),
                tr("<b>Brush</b> and <b>Pencil</b> respond to pen pressure. Tune the pressure "
                   "curve and stabilizer in Edit > Preferences > Pen &amp; Tablet."),
                tr("<b>Eraser</b>, <b>Select</b>, <b>Transform</b> and the contour editors fix "
                   "drawings after the fact."),
                tr("Shape tools (line, rectangle, ellipse, polyline) draw clean geometry.")));

    html += section(tr("Brushes panel"),
        QStringLiteral("<p>%1</p>")
            .arg(tr("The <b>Brushes</b> panel (left of the canvas) lists the presets of the "
                    "current tool as a row of group buttons and a list with a stroke preview. "
                    "Click a preset to use it; double-click to edit its tip, spacing, pressure "
                    "and texture settings.")));

    html += section(tr("Navigator"),
        QStringLiteral("<p>%1</p>")
            .arg(tr("The <b>Navigator</b> shows the whole canvas with a frame for the visible "
                    "part. Click or drag in it to move the view, and use its sliders and "
                    "buttons to zoom, rotate, reset the rotation and flip the view.")));

    html += section(tr("Selection"),
        QStringLiteral("<p>%1</p>")
            .arg(tr("The <b>Selection</b> menu works on the selection area: select all, deselect, "
                    "invert, grow, shrink and feather it, or build it from a layer's pixels "
                    "(replace, add, subtract or intersect). Bitmap tools only paint inside the "
                    "selection. <b>Convert Selection to Layer Mask</b> turns it into a mask.")));

    html += section(tr("Layer masks and clipping"),
        QStringLiteral("<p>%1</p>")
            .arg(tr("<b>Layer > Mask > Add Layer Mask (Reveal All)</b> or <b>(Hide All)</b> hides parts of a "
                    "layer without erasing it. While the mask is being edited, the brush "
                    "reveals and the eraser hides. A mask can be disabled, inverted, unlinked "
                    "from the layer's movement or deleted. <b>Clip to Layer Below</b> limits a "
                    "layer to the pixels of the layer under it.")));

    html += section(tr("Ink and paint"),
        QStringLiteral("<p>%1</p>")
            .arg(tr("Strokes and fills store palette colour ids, not RGB. Change a swatch and "
                    "every drawing that uses it updates. Use the <b>Paint</b> bucket on the "
                    "Colour art layer, <b>Close Gap</b> to seal small openings, and protect "
                    "swatches you do not want painted over. Clone a palette to make day and "
                    "night versions of the same scene.")));

    html += section(tr("Timeline and timesheet"),
        QStringLiteral("<p>%1</p><ul><li>%2</li><li>%3</li><li>%4</li><li>%5</li></ul>")
            .arg(tr("Each row is a layer; each cell is a frame."),
                tr("<b>F5</b> holds the previous drawing, <b>+</b>/<b>-</b> change the exposure "
                   "of a drawing and ripple the rest."),
                tr("Cycles and ping-pong cycles repeat a range of cells."),
                tr("The <b>Timesheet</b> page edits the exposure sheet cell by cell, with "
                   "dialogue and camera columns, and exports it as a PDF."),
                tr("Press <b>Enter</b> or use the play controls to preview; the frame rate is set "
                   "in Scene > Scene Settings.")));

    html += section(tr("Effects panel"),
        QStringLiteral("<p>%1</p>")
            .arg(tr("The <b>Effects</b> panel (Composite page) adds blur, glow, colour and other "
                    "effects to the selected layer, with presets. Effects are non-destructive: "
                    "reorder, disable or remove them at any time.")));

    html += section(tr("Onion skin and light table"),
        QStringLiteral("<p>%1</p>")
            .arg(tr("Onion skin shows neighbouring drawings tinted before and after the current "
                    "one, so you can judge spacing and arcs. The light table lets you trace over "
                    "other layers at reduced opacity. Toggle both from the View menu and set "
                    "colours and counts in the Onion Skin panel.")));

    html += section(tr("Keyframes and pegs"),
        QStringLiteral("<p>%1</p><ul><li>%2</li><li>%3</li></ul>")
            .arg(tr("Any layer can move, rotate, scale, skew and fade over time."),
                tr("Switch on <b>Animate mode</b> or press <b>F6</b> to key a layer; <b>F7</b> "
                   "removes the key. Choose smooth (motion), linear or constant (stop-motion) "
                   "interpolation."),
                tr("Parent drawings to a <b>peg</b> to move a whole character or camera rig at "
                   "once. The scene camera has its own keys: Scene > Insert Camera Keyframe.")));

    html += section(tr("Exporting"),
        QStringLiteral("<p>%1</p>")
            .arg(tr("Use the File > Export menu to render frames, image sequences or movies. "
                    "Movie export needs FFmpeg: set its path in Preferences > Export or press "
                    "Detect to find it automatically.")));

    html += section(tr("Shortcuts"),
        QStringLiteral("<p>%1</p>")
            .arg(tr("Every command can be remapped in Edit > Preferences > Keyboard Shortcuts "
                    "(Help > Keyboard Shortcuts opens it directly).")));
    html += QStringLiteral("</body></html>");
    return html;
}

HelpDialog::HelpDialog(QWidget *parent)
    : QDialog(parent)
    , m_browser(new QTextBrowser(this))
{
    setWindowTitle(tr("Getting Started"));
    resize(640, 640);
    m_browser->setOpenExternalLinks(true);
    m_browser->setFrameShape(QFrame::NoFrame);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 10);
    root->addWidget(m_browser, 1);
    root->addWidget(buttons);
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, &HelpDialog::refresh);
    refresh();
}

void HelpDialog::refresh()
{
    m_browser->setHtml(buildHtml());
}

QString HelpDialog::plainText() const
{
    return m_browser->toPlainText();
}

} // namespace wp

WP_REGISTER_COMMAND({ "help.gettingStarted", QT_TRANSLATE_NOOP("wp::Commands", "&Getting Started"),
    "Help", 100, "F1",
    [](const wp::AppContext &ctx) {
        wp::HelpDialog dlg(ctx.window);
        dlg.exec();
    } })

WP_REGISTER_COMMAND({ "help.shortcuts", QT_TRANSLATE_NOOP("wp::Commands", "&Keyboard Shortcuts..."),
    "Help", 110, {},
    [](const wp::AppContext &ctx) {
        wp::PreferencesDialog dlg(ctx.window);
        dlg.showPage(wp::PreferencesDialog::Shortcuts);
        dlg.exec();
    } })
