// Cel editing by name, for the search, custom shortcuts and remote control.
// The keys themselves work while the timeline has the focus.

#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "panels/timeline/CelClipboard.h"
#include "panels/timeline/MultiFrame.h"
#include "panels/timeline/TimelinePanel.h"
#include "widgets/kit/Kit.h"

#include <QMainWindow>

namespace {

using wp::AppContext;

bool hasCels(const AppContext &c)
{
    const wp::Layer *l = c.doc ? c.doc->currentLayer() : nullptr;
    return l && l->isDrawingLayer();
}

WP_REGISTER_COMMAND({ "timeline.copyCels", QT_TRANSLATE_NOOP("wp::Commands", "Copy Cels"), "Timeline",
    610, {}, [](const AppContext &c) {
        wp::cels::setClipboard(wp::cels::copy(*c.doc, c.doc->effectiveCellSelection()));
    }, hasCels, {}, "actions/copy" })
WP_REGISTER_COMMAND({ "timeline.cutCels", QT_TRANSLATE_NOOP("wp::Commands", "Cut Cels"), "Timeline",
    611, {}, [](const AppContext &c) { wp::cels::cut(*c.doc, c.doc->effectiveCellSelection()); },
    hasCels, {}, "actions/cut" })
WP_REGISTER_COMMAND({ "timeline.pasteCels", QT_TRANSLATE_NOOP("wp::Commands", "Paste Cels"),
    "Timeline", 612, {}, [](const AppContext &c) { wp::cels::pasteClipboard(*c.doc); },
    [](const AppContext &c) { return hasCels(c) && !wp::cels::clipboard().isEmpty(); }, {},
    "actions/paste" })
WP_REGISTER_COMMAND({ "timeline.duplicateCels",
    QT_TRANSLATE_NOOP("wp::Commands", "Duplicate Cels"), "Timeline", 613, {},
    [](const AppContext &c) { wp::cels::duplicate(*c.doc, c.doc->effectiveCellSelection()); },
    hasCels, {}, "actions/duplicate" })
WP_REGISTER_COMMAND({ "timeline.deleteCels", QT_TRANSLATE_NOOP("wp::Commands", "Delete Cels"),
    "Timeline", 614, {},
    [](const AppContext &c) { wp::cels::remove(*c.doc, c.doc->effectiveCellSelection()); }, hasCels,
    {}, "actions/delete" })

void jumpToFlag(const AppContext &c, int direction)
{
    const int frame = wp::flags::next(c.doc->scene(), c.doc->currentFrame(), direction);
    if (frame >= 0)
        c.doc->setCurrentFrame(frame);
}

// The next cel (direction 1) or the one before (-1) on the current layer whose
// drawing passes `filter`.
void stepTo(const AppContext &c, wp::MarkFilter filter, int direction)
{
    const wp::Layer *l = c.doc->currentLayer();
    if (!l || !l->isDrawingLayer())
        return;
    const QList<int> starts = l->drawingChangeFrames();
    const int now = l->exposureStart(c.doc->currentFrame());
    int found = -1;
    for (int f : starts) {
        const wp::Drawing *d = l->drawingAt(f);
        const bool wanted = d
            && (filter == wp::MarkFilter::All ? d->mark != wp::DrawingMark::None
                                              : wp::drawingPassesMarkFilter(*d, filter));
        if (!wanted)
            continue;
        if (direction < 0 && f < now)
            found = f;
        if (direction > 0 && f > c.doc->currentFrame()) {
            found = f;
            break;
        }
    }
    if (found >= 0)
        c.doc->setCurrentFrame(found);
}

WP_REGISTER_COMMAND({ "anim.nextMarked", QT_TRANSLATE_NOOP("wp::Commands", "Next Marked Drawing"),
    "Animation", 172, "Alt+.",
    [](const AppContext &c) { stepTo(c, wp::MarkFilter::All, 1); }, hasCels })
WP_REGISTER_COMMAND({ "anim.prevMarked",
    QT_TRANSLATE_NOOP("wp::Commands", "Previous Marked Drawing"), "Animation", 173, "Alt+,",
    [](const AppContext &c) { stepTo(c, wp::MarkFilter::All, -1); }, hasCels })
WP_REGISTER_COMMAND({ "anim.nextKeyDrawing",
    QT_TRANSLATE_NOOP("wp::Commands", "Next Key Drawing"), "Animation", 174, "Alt+G",
    [](const AppContext &c) { stepTo(c, wp::MarkFilter::Keys, 1); }, hasCels })
WP_REGISTER_COMMAND({ "anim.prevKeyDrawing",
    QT_TRANSLATE_NOOP("wp::Commands", "Previous Key Drawing"), "Animation", 175, "Alt+F",
    [](const AppContext &c) { stepTo(c, wp::MarkFilter::Keys, -1); }, hasCels })

bool hasFlags(const AppContext &c)
{
    return c.doc && !c.doc->scene().marks.flags.isEmpty();
}

WP_REGISTER_COMMAND({ "timeline.addFlag", QT_TRANSLATE_NOOP("wp::Commands", "Add Flag at Playhead"),
    "Timeline", 620, "M",
    [](const AppContext &c) { wp::flags::add(*c.doc, c.doc->currentFrame()); }, {} })
WP_REGISTER_COMMAND({ "timeline.nextFlag", QT_TRANSLATE_NOOP("wp::Commands", "Next Flag"),
    "Timeline", 621, "Ctrl+Alt+.", [](const AppContext &c) { jumpToFlag(c, 1); }, hasFlags })
WP_REGISTER_COMMAND({ "timeline.prevFlag", QT_TRANSLATE_NOOP("wp::Commands", "Previous Flag"),
    "Timeline", 622, "Ctrl+Alt+,", [](const AppContext &c) { jumpToFlag(c, -1); }, hasFlags })
WP_REGISTER_COMMAND({ "timeline.flagList", QT_TRANSLATE_NOOP("wp::Commands", "All Flags…"),
    "Timeline", 623, {}, [](const AppContext &c) {
        if (auto *view = c.window ? c.window->findChild<wp::TimelineView *>() : nullptr)
            view->openFlagList();
    }, {} })

WP_REGISTER_COMMAND({ "timeline.multiFrame",
    QT_TRANSLATE_NOOP("wp::Commands", "Multi-Frame Editing"), "Timeline", 630, {},
    [](const AppContext &c) { wp::multiframe::setOn(*c.doc, !wp::multiframe::isOn(*c.doc)); }, {},
    [](const AppContext &c) { return c.doc && wp::multiframe::isOn(*c.doc); },
    "actions/multi-frame" })

} // namespace
