// Commands that keep the layer list in order.

#include "app/CommandRegistry.h"
#include "app/LayerOps.h"
#include "app/MainWindow.h"
#include "panels/layers/LayerTreeModel.h"
#include "panels/layers/LayersPanel.h"
#include "render/MergeLayers.h"

#include <QInputDialog>
#include <QLineEdit>
#include <QMainWindow>
#include <QMessageBox>
#include <QObject>

namespace {

using wp::AppContext;

bool hasLayer(const AppContext &c)
{
    return c.doc && c.doc->currentLayer();
}

// As a toast on the canvas, like the program's other messages.
void report(const AppContext &c, int deleted)
{
    if (auto *window = qobject_cast<wp::MainWindow *>(c.window))
        window->showStatus(deleted == 0 ? QObject::tr("Nothing to delete.")
                : deleted == 1          ? QObject::tr("1 layer deleted.")
                               : QObject::tr("%n layers deleted.", nullptr, deleted),
            4000);
}

// In place in the Layers panel when it is open, else in a small dialog.
void rename(const AppContext &c)
{
    const wp::Layer *l = c.doc->currentLayer();
    auto *panel = c.window ? c.window->findChild<wp::LayersPanel *>() : nullptr;
    if (panel && panel->isVisible()) {
        const QModelIndex i = panel->model()->indexForUid(l->uid);
        if (i.isValid()) {
            panel->view()->setFocus();
            panel->view()->edit(i);
            return;
        }
    }
    const wp::Uid uid = l->uid;
    bool ok = false;
    const QString name = QInputDialog::getText(c.window, QObject::tr("Rename Layer"),
        QObject::tr("Name"), QLineEdit::Normal, l->name, &ok)
                             .trimmed();
    if (ok && !name.isEmpty())
        c.doc->modifyLayer(uid, QObject::tr("Rename Layer"), [name](wp::Layer &x) { x.name = name; });
}

// The drawing layers inside the current folder (or the current layer's folder).
const wp::Layer *folderOf(const AppContext &c)
{
    const wp::Layer *l = c.doc ? c.doc->currentLayer() : nullptr;
    while (l && !l->isContainer())
        l = l->parent;
    return l && l != c.doc->rootLayer() ? l : nullptr;
}

void drawingsIn(const wp::Layer &folder, QVector<wp::Uid> &out)
{
    for (const auto &child : folder.children) {
        if (child->isDrawingLayer())
            out.push_back(child->uid);
        else
            drawingsIn(*child, out);
    }
}

void mergeFolder(const AppContext &c)
{
    const wp::Layer *folder = folderOf(c);
    if (!folder)
        return;
    const wp::Uid folderUid = folder->uid;
    QVector<wp::Uid> drawings;
    drawingsIn(*folder, drawings);
    c.doc->beginMacro(QObject::tr("Merge Folder"));
    const QString error = wp::merge::mergeSelected(*c.doc, drawings);
    folder = c.doc->layer(folderUid);
    // A folder that does nothing by itself has no reason to stay around one layer.
    if (error.isEmpty() && folder && folder->children.size() == 1 && folder->effects.isEmpty()
        && !folder->mask && !folder->tint.isValid() && !folder->clipToBelow && folder->visible
        && (folder->blend == wp::BlendMode::Normal || folder->blend == wp::BlendMode::PassThrough)
        && !folder->transform.isAnimated() && folder->transform.opacityAt(0) >= 1.0
        && folder->worldTransform(0) == folder->parent->worldTransform(0)) {
        const wp::Uid merged = folder->children.front()->uid;
        const wp::Uid parent = folder->parent->uid;
        const int index = folder->indexInParent();
        c.doc->moveLayer(merged, parent, index);
        c.doc->removeLayer(folderUid);
        c.doc->setCurrentLayer(merged);
    }
    c.doc->endMacro();
    if (!error.isEmpty() && c.window)
        QMessageBox::information(c.window, QObject::tr("Merge Layers"), error);
}

bool canMergeFolder(const AppContext &c)
{
    const wp::Layer *folder = folderOf(c);
    if (!folder || folder->isEffectivelyLocked())
        return false;
    QVector<wp::Uid> drawings;
    drawingsIn(*folder, drawings);
    return drawings.size() >= 2;
}

} // namespace

WP_REGISTER_COMMAND({ "layer.rename", QT_TRANSLATE_NOOP("wp::Commands", "Rename Layer"), "Layer",
    205, {}, rename, hasLayer })

WP_REGISTER_COMMAND({ "layer.duplicateEmpty",
    QT_TRANSLATE_NOOP("wp::Commands", "Duplicate Layer Without Drawings"), "Layer", 201, {},
    [](const AppContext &c) {
        wp::layerops::duplicateWithoutDrawings(*c.doc, wp::layerops::selected(*c.doc));
    },
    hasLayer })

WP_REGISTER_COMMAND({ "layer.group", QT_TRANSLATE_NOOP("wp::Commands", "Group Selected Layers"),
    "Layer", 121, "Ctrl+Alt+Shift+G",
    [](const AppContext &c) { wp::layerops::group(*c.doc, wp::layerops::selected(*c.doc)); },
    hasLayer })

WP_REGISTER_COMMAND({ "layer.mergeFolder", QT_TRANSLATE_NOOP("wp::Commands", "Merge Folder"),
    "Layer/Merge", 604, {}, mergeFolder, canMergeFolder })

WP_REGISTER_COMMAND({ "layer.deleteEmpty", QT_TRANSLATE_NOOP("wp::Commands", "Delete Empty Layers"),
    "Layer", 220, {},
    [](const AppContext &c) {
        report(c, wp::layerops::removeKeepingOne(*c.doc, wp::layerops::emptyLayers(*c.doc)));
    },
    hasLayer })

WP_REGISTER_COMMAND({ "layer.deleteHidden",
    QT_TRANSLATE_NOOP("wp::Commands", "Delete Hidden Layers"), "Layer", 221, {},
    [](const AppContext &c) {
        report(c, wp::layerops::removeKeepingOne(*c.doc, wp::layerops::hiddenLayers(*c.doc)));
    },
    hasLayer })
