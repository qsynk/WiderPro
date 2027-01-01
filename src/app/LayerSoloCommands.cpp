// Solo: work on one layer or a few while the others are hidden or dimmed.

#include "app/CommandRegistry.h"
#include "app/LayerOps.h"

#include <QObject>

WP_REGISTER_COMMAND({ "layer.solo", QT_TRANSLATE_NOOP("wp::Commands", "Solo Layer"), "Layer", 405,
    "Ctrl+Alt+O",
    [](const wp::AppContext &c) {
        if (wp::layerops::soloed(*c.doc).isEmpty())
            wp::layerops::toggleSolo(*c.doc, c.doc->currentLayerUid());
        else
            wp::layerops::setSolo(*c.doc, {});
    },
    [](const wp::AppContext &c) { return c.doc && c.doc->currentLayer(); },
    [](const wp::AppContext &c) { return c.doc && !wp::layerops::soloed(*c.doc).isEmpty(); },
    "layers/solo" })
