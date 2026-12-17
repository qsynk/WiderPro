// Flip / roll preview (G113), flip filters and number-key jumps (G114),
// retake marks (G115), xsheet cell operations (G126), and the "insert new
// drawings" switch of the ripple timeline (G187).

#include "app/CommandRegistry.h"
#include "app/Preferences.h"
#include "app/PlaybackController.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/FlipSequence.h"

#include <QRandomGenerator>

namespace {

using wp::AppContext;
using wp::CellOp;

bool hasDrawingLayer(const AppContext &c)
{
    const wp::Layer *l = c.doc ? c.doc->currentLayer() : nullptr;
    return l && l->isDrawingLayer();
}

bool hasDrawing(const AppContext &c)
{
    return c.doc && c.doc->currentDrawing();
}

wp::FlipSettings flipSettingsFor(const AppContext &c)
{
    wp::FlipSettings s;
    s.fps = c.doc->scene().fps;
    s.filter = c.playback ? c.playback->markFilter() : wp::MarkFilter::All;
    const wp::CellSelection &sel = c.doc->cellSelection();
    if (!sel.isEmpty() && sel.to > sel.from && sel.layers.contains(c.doc->currentLayerUid())) {
        s.source = wp::FlipSettings::Source::Range;
        s.rangeFrom = sel.from;
        s.rangeTo = sel.to;
    }
    return s;
}

void cellOp(const AppContext &c, CellOp op, int n = 2)
{
    const wp::CellSelection sel = c.doc->effectiveCellSelection();
    if (sel.isEmpty())
        return;
    wp::CellOpParams params;
    params.n = n;
    params.seed = QRandomGenerator::global()->generate();
    c.doc->applyCellOp(sel.layers, sel.from, sel.to, op, params);
}

bool hasCells(const AppContext &c)
{
    return c.doc && !c.doc->effectiveCellSelection().isEmpty() && hasDrawingLayer(c);
}

struct Entry {
    const char *id;
    const char *text;
    const char *menu;
    int order;
    const char *shortcut;
    std::function<void(const AppContext &)> run;
    std::function<bool(const AppContext &)> enabled;
    std::function<bool(const AppContext &)> checked;
};

bool registerAll()
{
    static const struct {
        wp::MarkFilter filter;
        const char *id;
        const char *text;
    } filters[] = {
        { wp::MarkFilter::All, "anim.filterAll", QT_TRANSLATE_NOOP("wp::Commands", "All Drawings") },
        { wp::MarkFilter::Keys, "anim.filterKeys", QT_TRANSLATE_NOOP("wp::Commands", "Keys Only") },
        { wp::MarkFilter::KeysAndBreakdowns, "anim.filterKeysBreakdowns",
            QT_TRANSLATE_NOOP("wp::Commands", "Keys and Breakdowns") },
        { wp::MarkFilter::Breakdowns, "anim.filterBreakdowns",
            QT_TRANSLATE_NOOP("wp::Commands", "Breakdowns Only") },
        { wp::MarkFilter::InBetweens, "anim.filterInBetweens",
            QT_TRANSLATE_NOOP("wp::Commands", "In-Betweens Only") },
        { wp::MarkFilter::Retakes, "anim.filterRetakes",
            QT_TRANSLATE_NOOP("wp::Commands", "Retakes Only") },
    };
    int order = 300;
    for (const auto &f : filters) {
        const wp::MarkFilter filter = f.filter;
        wp::CommandRegistry::add({ QString::fromLatin1(f.id), f.text, QStringLiteral("Animation/Flip Filter"),
            order++, {},
            [filter](const AppContext &c) { c.playback->setMarkFilter(filter); }, {},
            [filter](const AppContext &c) { return c.playback->markFilter() == filter; } });
    }
    for (int n = 1; n <= 9; ++n) {
        static const char *const texts[] = { QT_TRANSLATE_NOOP("wp::Commands", "Jump to Key 1"),
            QT_TRANSLATE_NOOP("wp::Commands", "Jump to Key 2"),
            QT_TRANSLATE_NOOP("wp::Commands", "Jump to Key 3"),
            QT_TRANSLATE_NOOP("wp::Commands", "Jump to Key 4"),
            QT_TRANSLATE_NOOP("wp::Commands", "Jump to Key 5"),
            QT_TRANSLATE_NOOP("wp::Commands", "Jump to Key 6"),
            QT_TRANSLATE_NOOP("wp::Commands", "Jump to Key 7"),
            QT_TRANSLATE_NOOP("wp::Commands", "Jump to Key 8"),
            QT_TRANSLATE_NOOP("wp::Commands", "Jump to Key 9") };
        static const char *const shortcuts[]
            = { "Ctrl+Alt+1", "Ctrl+Alt+2", "Ctrl+Alt+3", "Ctrl+Alt+4", "Ctrl+Alt+5", "Ctrl+Alt+6",
                  "Ctrl+Alt+7", "Ctrl+Alt+8", "Ctrl+Alt+9" };
        wp::CommandRegistry::add({ QStringLiteral("anim.jumpKey%1").arg(n), texts[n - 1],
            QStringLiteral("Animation/Keys"), 400 + n, wp::ShortcutSpec(shortcuts[n - 1]),
            [n](const AppContext &c) {
                if (const wp::Layer *l = c.doc->currentLayer(); l && l->isDrawingLayer()) {
                    const int f = wp::keyDrawingFrame(*l, n);
                    if (f >= 0)
                        c.doc->setCurrentFrame(f);
                }
            },
            hasDrawingLayer });
    }
    const Entry entries[] = {
        { "anim.flip", QT_TRANSLATE_NOOP("wp::Commands", "Flip Drawings"), "Animation", 200,
            "Ctrl+Alt+F",
            [](const AppContext &c) {
                if (c.canvas->isFlipping())
                    c.canvas->stopFlip();
                else
                    c.canvas->startFlip(flipSettingsFor(c));
            },
            hasDrawingLayer, [](const AppContext &c) { return c.canvas->isFlipping() && !c.canvas->isRolling(); } },
        { "anim.roll", QT_TRANSLATE_NOOP("wp::Commands", "Roll Drawings"), "Animation", 210,
            "Ctrl+Alt+Shift+R",
            [](const AppContext &c) {
                if (c.canvas->isFlipping())
                    c.canvas->stopFlip();
                else
                    c.canvas->startRoll(c.playback->markFilter());
            },
            hasDrawingLayer, [](const AppContext &c) { return c.canvas->isRolling(); } },
        { "drawing.markRetake", QT_TRANSLATE_NOOP("wp::Commands", "Mark as Retake"),
            "Drawing/Mark Drawing", 310, "Ctrl+Alt+T",
            [](const AppContext &c) {
                if (const wp::Drawing *d = c.doc->currentDrawing())
                    c.doc->setDrawingRetake(c.doc->currentLayerUid(), d->name, true,
                        d->retake ? d->retakeRound + 1 : 1);
            },
            hasDrawing, {} },
        { "drawing.clearRetake", QT_TRANSLATE_NOOP("wp::Commands", "Clear Retake"),
            "Drawing/Mark Drawing", 311, nullptr,
            [](const AppContext &c) {
                if (const wp::Drawing *d = c.doc->currentDrawing())
                    c.doc->setDrawingRetake(c.doc->currentLayerUid(), d->name, false);
            },
            hasDrawing, {} },
        { "timeline.cellReverse", QT_TRANSLATE_NOOP("wp::Commands", "Reverse Cells"),
            "Timeline/Cell Operations", 10, nullptr,
            [](const AppContext &c) { cellOp(c, CellOp::Reverse); }, hasCells, {} },
        { "timeline.cellRandom", QT_TRANSLATE_NOOP("wp::Commands", "Randomize Cells"),
            "Timeline/Cell Operations", 11, nullptr,
            [](const AppContext &c) { cellOp(c, CellOp::Random); }, hasCells, {} },
        { "timeline.cellAutoexpose", QT_TRANSLATE_NOOP("wp::Commands", "Autoexpose"),
            "Timeline/Cell Operations", 12, nullptr,
            [](const AppContext &c) { cellOp(c, CellOp::Autoexpose); }, hasCells, {} },
        { "timeline.cellRollUp", QT_TRANSLATE_NOOP("wp::Commands", "Roll Up"),
            "Timeline/Cell Operations", 13, nullptr,
            [](const AppContext &c) { cellOp(c, CellOp::RollUp); }, hasCells, {} },
        { "timeline.cellRollDown", QT_TRANSLATE_NOOP("wp::Commands", "Roll Down"),
            "Timeline/Cell Operations", 14, nullptr,
            [](const AppContext &c) { cellOp(c, CellOp::RollDown); }, hasCells, {} },
        { "timeline.cellEach2", QT_TRANSLATE_NOOP("wp::Commands", "Each 2"),
            "Timeline/Cell Operations", 20, nullptr,
            [](const AppContext &c) { cellOp(c, CellOp::Each, 2); }, hasCells, {} },
        { "timeline.cellEach3", QT_TRANSLATE_NOOP("wp::Commands", "Each 3"),
            "Timeline/Cell Operations", 21, nullptr,
            [](const AppContext &c) { cellOp(c, CellOp::Each, 3); }, hasCells, {} },
        { "timeline.cellEach4", QT_TRANSLATE_NOOP("wp::Commands", "Each 4"),
            "Timeline/Cell Operations", 22, nullptr,
            [](const AppContext &c) { cellOp(c, CellOp::Each, 4); }, hasCells, {} },
        { "timeline.cellResetStep", QT_TRANSLATE_NOOP("wp::Commands", "Reset Step"),
            "Timeline/Cell Operations", 30, nullptr,
            [](const AppContext &c) { cellOp(c, CellOp::ResetStep); }, hasCells, {} },
        { "timeline.overwriteCells",
            QT_TRANSLATE_NOOP("wp::Commands", "New Drawings Overwrite Following Cells"), "Timeline",
            600, nullptr,
            [](const AppContext &c) {
                wp::ViewOptions v = c.doc->viewOptions();
                v.overwriteCells = !v.overwriteCells;
                c.doc->setViewOptions(v);
                wp::Preferences::instance()->setOverwriteCells(v.overwriteCells);
            },
            {}, [](const AppContext &c) { return c.doc->viewOptions().overwriteCells; } },
    };
    for (const Entry &e : entries) {
        wp::CommandInfo info { QString::fromLatin1(e.id), e.text, QString::fromLatin1(e.menu), e.order,
            e.shortcut ? wp::ShortcutSpec(e.shortcut) : wp::ShortcutSpec(), e.run, e.enabled,
            e.checked };
        wp::CommandRegistry::add(info);
    }
    return true;
}

[[maybe_unused]] const bool registered = registerAll();

} // namespace
