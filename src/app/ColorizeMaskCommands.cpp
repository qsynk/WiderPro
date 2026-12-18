// Drawing > Colorize Mask commands (roadmap G165).

#include "app/CommandRegistry.h"
#include "tools/ToolManager.h"
#include "tools/inkpaint/ColorizeMaskOps.h"
#include "tools/inkpaint/ColorizeMaskTool.h"

#include <QMainWindow>
#include <QMessageBox>
#include <QStatusBar>

namespace {

using wp::AppContext;
namespace cm = wp::colorizemask;

bool hasEditableDrawingLayer(const AppContext &c)
{
    if (!c.doc || !c.doc->canEditCurrentLayer())
        return false;
    const wp::Layer *l = c.doc->currentLayer();
    return l && l->isDrawingLayer() && !l->selectionStore && l->fileSource.isEmpty();
}

bool hasMaskOnCurrentLayer(const AppContext &c)
{
    const wp::Layer *l = c.doc ? c.doc->currentLayer() : nullptr;
    return l && l->isDrawingLayer() && cm::findMaskSubLayer(*l) != 0;
}

bool keyStrokesShown(const AppContext &c)
{
    const wp::Layer *l = c.doc ? c.doc->currentLayer() : nullptr;
    if (!l)
        return false;
    const wp::Uid uid = cm::findMaskSubLayer(*l);
    const wp::SubLayerDef *sub = uid ? l->subLayer(uid) : nullptr;
    return sub && sub->visible;
}

void report(const AppContext &c, const cm::Result &r)
{
    if (!r.applied) {
        if (c.window && !r.error.isEmpty())
            QMessageBox::information(c.window, QObject::tr("Colorize Mask"), r.error);
        return;
    }
    if (c.window && c.window->statusBar())
        c.window->statusBar()->showMessage(r.message, 4000);
}

} // namespace

WP_REGISTER_COMMAND({ "drawing.colorizeMask.create",
    QT_TRANSLATE_NOOP("wp::Commands", "Add / Edit Colorize Mask"), "Drawing/Colorize Mask", 730, {},
    [](const AppContext &c) {
        if (!hasEditableDrawingLayer(c))
            return;
        const wp::Uid layerUid = c.doc->currentLayerUid();
        const wp::Uid maskUid = cm::ensureMaskSubLayer(*c.doc, layerUid);
        if (maskUid)
            cm::setKeyStrokesVisible(*c.doc, layerUid, true);
        if (c.tools)
            c.tools->setCurrentTool(QStringLiteral("colorize-mask"));
    },
    hasEditableDrawingLayer })

WP_REGISTER_COMMAND({ "drawing.colorizeMask.update",
    QT_TRANSLATE_NOOP("wp::Commands", "Update Colorize Mask"), "Drawing/Colorize Mask", 731, {},
    [](const AppContext &c) {
        if (!c.doc)
            return;
        const cm::Result r = cm::updateColorizeMask(*c.doc, wp::ColorizeMaskTool::settings().solver);
        report(c, r);
    },
    hasMaskOnCurrentLayer })

WP_REGISTER_COMMAND({ "drawing.colorizeMask.toggleStrokes",
    QT_TRANSLATE_NOOP("wp::Commands", "Show Colorize Key Strokes"), "Drawing/Colorize Mask", 732,
    {},
    [](const AppContext &c) {
        if (!c.doc)
            return;
        cm::setKeyStrokesVisible(*c.doc, c.doc->currentLayerUid(), !keyStrokesShown(c));
    },
    hasMaskOnCurrentLayer, keyStrokesShown })

WP_REGISTER_COMMAND({ "drawing.colorizeMask.bake",
    QT_TRANSLATE_NOOP("wp::Commands", "Convert Colorize Mask to Colour Art"),
    "Drawing/Colorize Mask", 733, {},
    [](const AppContext &c) {
        if (!c.doc)
            return;
        const cm::Result r = cm::bakeAndRemoveMask(*c.doc, wp::ColorizeMaskTool::settings().solver);
        report(c, r);
    },
    hasMaskOnCurrentLayer })
