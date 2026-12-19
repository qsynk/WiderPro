// Clip Studio-style layer settings: masks, clipping, lock transparent
// pixels, reference and draft layers (roadmap G1-G5).

#include "app/CommandRegistry.h"
#include "core/Document.h"

#include <QObject>

namespace {

wp::Layer *current(const wp::AppContext &c)
{
    return c.doc ? c.doc->currentLayer() : nullptr;
}

bool hasLayer(const wp::AppContext &c)
{
    return current(c) != nullptr;
}

bool hasMask(const wp::AppContext &c)
{
    const wp::Layer *l = current(c);
    return l && l->mask;
}

bool isDrawing(const wp::AppContext &c)
{
    const wp::Layer *l = current(c);
    return l && l->isDrawingLayer();
}

void toggle(const wp::AppContext &c, const QString &text, bool wp::Layer::*flag)
{
    // Flags are layer metadata, not content: allowed on locked layers.
    if (wp::Layer *l = current(c))
        c.doc->modifyLayer(l->uid, text, [flag](wp::Layer &x) { x.*flag = !(x.*flag); });
}

void addMask(const wp::AppContext &c, bool visible)
{
    wp::Layer *l = current(c);
    if (!l || l->mask || l->isEffectivelyLocked())
        return;
    c.doc->modifyLayer(l->uid, QObject::tr("Add Layer Mask"), [visible](wp::Layer &x) {
        wp::LayerMask m;
        m.fill(visible);
        x.mask = m;
    });
    c.doc->setEditingMask(true);
}

void editMask(const wp::AppContext &c, const QString &text, const std::function<void(wp::LayerMask &)> &fn)
{
    wp::Layer *l = current(c);
    if (!l || !l->mask || l->isEffectivelyLocked())
        return;
    c.doc->modifyLayer(l->uid, text, [&fn](wp::Layer &x) {
        if (x.mask)
            fn(*x.mask);
    });
}

} // namespace

WP_REGISTER_COMMAND({ "layer.clipToBelow", QT_TRANSLATE_NOOP("wp::Commands", "Clip to Layer Below"),
    "Layer", 420, "Ctrl+Alt+G",
    [](const wp::AppContext &c) { toggle(c, QObject::tr("Clip to Layer Below"), &wp::Layer::clipToBelow); },
    hasLayer, [](const wp::AppContext &c) { const wp::Layer *l = current(c); return l && l->clipToBelow; } })

WP_REGISTER_COMMAND({ "layer.lockAlpha", QT_TRANSLATE_NOOP("wp::Commands", "Lock Transparent Pixels"),
    "Layer", 421, {},
    [](const wp::AppContext &c) { toggle(c, QObject::tr("Lock Transparent Pixels"), &wp::Layer::lockAlpha); },
    isDrawing, [](const wp::AppContext &c) { const wp::Layer *l = current(c); return l && l->lockAlpha; } })

WP_REGISTER_COMMAND({ "layer.monochrome", QT_TRANSLATE_NOOP("wp::Commands", "Monochrome"),
    "Layer", 424, {},
    [](const wp::AppContext &c) { if (isDrawing(c)) toggle(c, QObject::tr("Monochrome"), &wp::Layer::monochrome); },
    isDrawing, [](const wp::AppContext &c) { const wp::Layer *l = current(c); return l && l->monochrome; } })

WP_REGISTER_COMMAND({ "layer.wrapAround", QT_TRANSLATE_NOOP("wp::Commands", "Wrap-Around Canvas"),
    "Layer", 423, {},
    [](const wp::AppContext &c) { toggle(c, QObject::tr("Wrap-Around Canvas"), &wp::Layer::wrapAround); },
    isDrawing, [](const wp::AppContext &c) { const wp::Layer *l = current(c); return l && l->wrapAround; } })

WP_REGISTER_COMMAND({ "layer.reference", QT_TRANSLATE_NOOP("wp::Commands", "Set as Reference Layer"),
    "Layer", 422, {},
    [](const wp::AppContext &c) { toggle(c, QObject::tr("Reference Layer"), &wp::Layer::reference); },
    hasLayer, [](const wp::AppContext &c) { const wp::Layer *l = current(c); return l && l->reference; } })

WP_REGISTER_COMMAND({ "layer.draft", QT_TRANSLATE_NOOP("wp::Commands", "Set as Draft Layer"),
    "Layer", 423, {},
    [](const wp::AppContext &c) { toggle(c, QObject::tr("Draft Layer"), &wp::Layer::draft); },
    hasLayer, [](const wp::AppContext &c) { const wp::Layer *l = current(c); return l && l->draft; } })

WP_REGISTER_COMMAND({ "layer.addMask", QT_TRANSLATE_NOOP("wp::Commands", "Add Layer Mask (Reveal All)"),
    "Layer/Mask", 430, {}, [](const wp::AppContext &c) { addMask(c, true); },
    [](const wp::AppContext &c) { return hasLayer(c) && !hasMask(c); } })

WP_REGISTER_COMMAND({ "layer.addMaskHideAll", QT_TRANSLATE_NOOP("wp::Commands", "Add Layer Mask (Hide All)"),
    "Layer/Mask", 431, {}, [](const wp::AppContext &c) { addMask(c, false); },
    [](const wp::AppContext &c) { return hasLayer(c) && !hasMask(c); } })

WP_REGISTER_COMMAND({ "layer.editMask", QT_TRANSLATE_NOOP("wp::Commands", "Edit Layer Mask"),
    "Layer/Mask", 432, {},
    [](const wp::AppContext &c) { c.doc->setEditingMask(!c.doc->editingLayerMask()); }, hasMask,
    [](const wp::AppContext &c) { return c.doc && c.doc->editingLayerMask(); } })

WP_REGISTER_COMMAND({ "layer.maskEnabled", QT_TRANSLATE_NOOP("wp::Commands", "Enable Layer Mask"),
    "Layer/Mask", 433, {},
    [](const wp::AppContext &c) {
        editMask(c, QObject::tr("Enable Layer Mask"), [](wp::LayerMask &m) { m.enabled = !m.enabled; });
    },
    hasMask, [](const wp::AppContext &c) { const wp::Layer *l = current(c); return l && l->hasActiveMask(); } })

WP_REGISTER_COMMAND({ "layer.maskLinked", QT_TRANSLATE_NOOP("wp::Commands", "Link Mask to Layer"),
    "Layer/Mask", 434, {},
    [](const wp::AppContext &c) {
        editMask(c, QObject::tr("Link Mask to Layer"), [](wp::LayerMask &m) { m.linked = !m.linked; });
    },
    hasMask, [](const wp::AppContext &c) { const wp::Layer *l = current(c); return l && l->mask && l->mask->linked; } })

WP_REGISTER_COMMAND({ "layer.invertMask", QT_TRANSLATE_NOOP("wp::Commands", "Invert Layer Mask"),
    "Layer/Mask", 435, {},
    [](const wp::AppContext &c) { editMask(c, QObject::tr("Invert Layer Mask"), [](wp::LayerMask &m) { m.invert(); }); },
    hasMask })

WP_REGISTER_COMMAND({ "layer.deleteMask", QT_TRANSLATE_NOOP("wp::Commands", "Delete Layer Mask"),
    "Layer/Mask", 436, {},
    [](const wp::AppContext &c) {
        if (wp::Layer *l = current(c); l && !l->isEffectivelyLocked()) {
            c.doc->setEditingMask(false);
            c.doc->modifyLayer(l->uid, QObject::tr("Delete Layer Mask"), [](wp::Layer &x) { x.mask.reset(); });
        }
    },
    hasMask })
