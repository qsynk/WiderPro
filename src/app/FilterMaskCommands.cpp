// Editable per-effect filter mask commands (roadmap G166).

#include "app/CommandRegistry.h"
#include "app/FilterMaskOps.h"
#include "core/Document.h"

namespace {

wp::Layer *currentLayer(const wp::AppContext &c)
{
    return c.doc ? c.doc->currentLayer() : nullptr;
}

// Target effect for adding a new mask: topmost effect without a mask.
int targetUnmaskedEffect(const wp::AppContext &c)
{
    const wp::Layer *l = currentLayer(c);
    if (!l || l->isEffectivelyLocked())
        return -1;
    for (int i = int(l->effects.size()) - 1; i >= 0; --i) {
        if (!l->effects[i].mask)
            return i;
    }
    return -1;
}

// Target effect for editing/toggling/deleting an existing filter mask:
// currently edited filter mask if any, otherwise the topmost masked effect.
int targetMaskedEffect(const wp::AppContext &c)
{
    const wp::Layer *l = currentLayer(c);
    if (!l)
        return -1;
    const int editing = c.doc->editingEffectMask();
    if (editing >= 0 && editing < l->effects.size() && l->effects[editing].mask)
        return editing;
    for (int i = int(l->effects.size()) - 1; i >= 0; --i) {
        if (l->effects[i].mask)
            return i;
    }
    return -1;
}

bool canAddMask(const wp::AppContext &c)
{
    return targetUnmaskedEffect(c) >= 0;
}

bool canAddMaskFromSelection(const wp::AppContext &c)
{
    return c.doc && c.doc->hasSelection() && targetUnmaskedEffect(c) >= 0;
}

bool canEditMask(const wp::AppContext &c)
{
    const wp::Layer *l = currentLayer(c);
    return l && !l->isEffectivelyLocked() && targetMaskedEffect(c) >= 0;
}

} // namespace

WP_REGISTER_COMMAND({ "layer.filterMask.addHideAll",
    QT_TRANSLATE_NOOP("wp::Commands", "Add Filter Mask (Paint Area)"), "Layer/Filter Mask", 440,
    {},
    [](const wp::AppContext &c) {
        const wp::Layer *l = currentLayer(c);
        const int idx = targetUnmaskedEffect(c);
        if (l && idx >= 0)
            wp::addFilterMask(*c.doc, l->uid, idx, false, true);
    },
    canAddMask })

WP_REGISTER_COMMAND({ "layer.filterMask.addRevealAll",
    QT_TRANSLATE_NOOP("wp::Commands", "Add Filter Mask (Mask Out Area)"), "Layer/Filter Mask",
    441, {},
    [](const wp::AppContext &c) {
        const wp::Layer *l = currentLayer(c);
        const int idx = targetUnmaskedEffect(c);
        if (l && idx >= 0)
            wp::addFilterMask(*c.doc, l->uid, idx, true, true);
    },
    canAddMask })

WP_REGISTER_COMMAND({ "layer.filterMask.fromSelection",
    QT_TRANSLATE_NOOP("wp::Commands", "Add Filter Mask from Selection"), "Layer/Filter Mask", 442,
    {},
    [](const wp::AppContext &c) {
        const wp::Layer *l = currentLayer(c);
        const int idx = targetUnmaskedEffect(c);
        if (l && idx >= 0)
            wp::addFilterMaskFromSelection(*c.doc, l->uid, idx, true);
    },
    canAddMaskFromSelection })

WP_REGISTER_COMMAND({ "layer.filterMask.edit",
    QT_TRANSLATE_NOOP("wp::Commands", "Paint Filter Mask"), "Layer/Filter Mask", 443, {},
    [](const wp::AppContext &c) {
        const int idx = targetMaskedEffect(c);
        if (idx < 0)
            return;
        c.doc->setEditingEffectMask(c.doc->editingEffectMask() == idx ? -1 : idx);
    },
    canEditMask,
    [](const wp::AppContext &c) { return c.doc && c.doc->editingEffectMask() >= 0; } })

WP_REGISTER_COMMAND({ "layer.filterMask.enabled",
    QT_TRANSLATE_NOOP("wp::Commands", "Enable Filter Mask"), "Layer/Filter Mask", 444, {},
    [](const wp::AppContext &c) {
        const wp::Layer *l = currentLayer(c);
        const int idx = targetMaskedEffect(c);
        if (l && idx >= 0 && l->effects[idx].mask)
            wp::setFilterMaskEnabled(*c.doc, l->uid, idx, !l->effects[idx].mask->enabled);
    },
    canEditMask,
    [](const wp::AppContext &c) {
        const wp::Layer *l = currentLayer(c);
        const int idx = targetMaskedEffect(c);
        return l && idx >= 0 && l->effects[idx].hasActiveMask();
    } })

WP_REGISTER_COMMAND({ "layer.filterMask.linked",
    QT_TRANSLATE_NOOP("wp::Commands", "Link Filter Mask to Layer"), "Layer/Filter Mask", 445, {},
    [](const wp::AppContext &c) {
        const wp::Layer *l = currentLayer(c);
        const int idx = targetMaskedEffect(c);
        if (l && idx >= 0 && l->effects[idx].mask)
            wp::setFilterMaskLinked(*c.doc, l->uid, idx, !l->effects[idx].mask->linked);
    },
    canEditMask,
    [](const wp::AppContext &c) {
        const wp::Layer *l = currentLayer(c);
        const int idx = targetMaskedEffect(c);
        return l && idx >= 0 && l->effects[idx].mask && l->effects[idx].mask->linked;
    } })

WP_REGISTER_COMMAND({ "layer.filterMask.invert",
    QT_TRANSLATE_NOOP("wp::Commands", "Invert Filter Mask"), "Layer/Filter Mask", 446, {},
    [](const wp::AppContext &c) {
        const wp::Layer *l = currentLayer(c);
        const int idx = targetMaskedEffect(c);
        if (l && idx >= 0)
            wp::invertFilterMask(*c.doc, l->uid, idx);
    },
    canEditMask })

WP_REGISTER_COMMAND({ "layer.filterMask.delete",
    QT_TRANSLATE_NOOP("wp::Commands", "Delete Filter Mask"), "Layer/Filter Mask", 447, {},
    [](const wp::AppContext &c) {
        const wp::Layer *l = currentLayer(c);
        const int idx = targetMaskedEffect(c);
        if (l && idx >= 0)
            wp::deleteFilterMask(*c.doc, l->uid, idx);
    },
    canEditMask })
