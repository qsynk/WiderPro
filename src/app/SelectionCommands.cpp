// Selection menu: the raster selection area (roadmap G11, G12, G89, G1 "mask
// from selection"). The Select tool's own Ctrl+A / Ctrl+Shift+A (lift art
// items) are left alone; these commands act on Document::selection().

#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "tools/SelectionOps.h"

#include <QApplication>
#include <QInputDialog>
#include <QMainWindow>
#include <QObject>

namespace {

using Op = wp::SelectionMask::Op;

bool hasSelection(const wp::AppContext &c)
{
    return c.doc && c.doc->hasSelection();
}

bool hasLayer(const wp::AppContext &c)
{
    return c.doc && c.doc->currentLayer() && c.doc->currentLayer() != c.doc->rootLayer();
}

void fromLayer(const wp::AppContext &c, Op op)
{
    if (const wp::Layer *l = c.doc->currentLayer())
        wp::selops::selectFromLayer(*c.doc, l->uid, op);
}

void askInt(const wp::AppContext &c, const QString &title, const QString &label, int value,
    int max, const std::function<void(int)> &apply)
{
    bool ok = false;
    const int v = QInputDialog::getInt(c.window ? static_cast<QWidget *>(c.window) : QApplication::activeWindow(), title,
        label, value, 1, max, 1, &ok);
    if (ok)
        apply(v);
}

} // namespace

WP_REGISTER_COMMAND({ "selection.all", QT_TRANSLATE_NOOP("wp::Commands", "Select All (Selection Area)"),
    "Selection", 100, {}, [](const wp::AppContext &c) { wp::selops::selectAll(*c.doc); } })

WP_REGISTER_COMMAND({ "selection.deselect", QT_TRANSLATE_NOOP("wp::Commands", "Deselect"), "Selection",
    101, "Ctrl+D", [](const wp::AppContext &c) { c.doc->clearSelection(); }, hasSelection })

WP_REGISTER_COMMAND({ "selection.invert", QT_TRANSLATE_NOOP("wp::Commands", "Invert Selection"),
    "Selection", 102, {}, [](const wp::AppContext &c) { wp::selops::invertSelection(*c.doc); } })

WP_REGISTER_COMMAND({ "selection.grow", QT_TRANSLATE_NOOP("wp::Commands", "Grow Selection..."),
    "Selection", 200, {},
    [](const wp::AppContext &c) {
        askInt(c, QObject::tr("Grow Selection"), QObject::tr("Grow by (px):"), 2, 500,
            [&c](int px) { wp::selops::growSelection(*c.doc, px); });
    },
    hasSelection })

WP_REGISTER_COMMAND({ "selection.shrink", QT_TRANSLATE_NOOP("wp::Commands", "Shrink Selection..."),
    "Selection", 201, {},
    [](const wp::AppContext &c) {
        askInt(c, QObject::tr("Shrink Selection"), QObject::tr("Shrink by (px):"), 2, 500,
            [&c](int px) { wp::selops::shrinkSelection(*c.doc, px); });
    },
    hasSelection })

WP_REGISTER_COMMAND({ "selection.feather", QT_TRANSLATE_NOOP("wp::Commands", "Feather Selection..."),
    "Selection", 202, {},
    [](const wp::AppContext &c) {
        askInt(c, QObject::tr("Feather Selection"), QObject::tr("Feather radius (px):"), 4, 200,
            [&c](int px) { wp::selops::featherSelection(*c.doc, px); });
    },
    hasSelection })

WP_REGISTER_COMMAND({ "selection.fromLayer", QT_TRANSLATE_NOOP("wp::Commands", "Selection from Layer"),
    "Selection/From Layer", 300, {}, [](const wp::AppContext &c) { fromLayer(c, Op::Replace); },
    hasLayer })

WP_REGISTER_COMMAND({ "selection.fromLayerAdd",
    QT_TRANSLATE_NOOP("wp::Commands", "Add Layer to Selection"), "Selection/From Layer", 301, {},
    [](const wp::AppContext &c) { fromLayer(c, Op::Add); }, hasLayer })

WP_REGISTER_COMMAND({ "selection.fromLayerSubtract",
    QT_TRANSLATE_NOOP("wp::Commands", "Subtract Layer from Selection"), "Selection/From Layer", 302,
    {}, [](const wp::AppContext &c) { fromLayer(c, Op::Subtract); }, hasLayer })

WP_REGISTER_COMMAND({ "selection.fromLayerIntersect",
    QT_TRANSLATE_NOOP("wp::Commands", "Intersect Selection with Layer"), "Selection/From Layer", 303,
    {}, [](const wp::AppContext &c) { fromLayer(c, Op::Intersect); }, hasLayer })

WP_REGISTER_COMMAND({ "selection.toMask",
    QT_TRANSLATE_NOOP("wp::Commands", "Convert Selection to Layer Mask"), "Selection", 400, {},
    [](const wp::AppContext &c) { wp::selops::maskFromSelection(*c.doc); },
    [](const wp::AppContext &c) { return hasSelection(c) && hasLayer(c); } })
