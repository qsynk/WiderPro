#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "core/Layer.h"
#include "panels/colour/ArtColours.h"
#include "panels/colour/ReplaceColourCard.h"
#include "widgets/kit/Kit.h"

#include <QCoreApplication>
#include <QMainWindow>
#include <QStatusBar>

namespace wp {

namespace {

    QString tr(const char *s)
    {
        return QCoreApplication::translate("wp::ColourCommands", s);
    }

    void say(const AppContext &c, const QString &text)
    {
        if (c.window && c.window->statusBar())
            c.window->statusBar()->showMessage(text, 4000);
    }

    bool hasDocument(const AppContext &c)
    {
        return c.doc != nullptr;
    }

    bool locked(const AppContext &c)
    {
        const Layer *l = c.doc->currentLayer();
        return l && l->isEffectivelyLocked();
    }

    void collect(const AppContext &c, colourops::Scope scope)
    {
        const Uid uid = colourops::collectIntoPalette(c.doc, scope);
        const Palette *p = c.doc->scene().palettes.findPalette(uid);
        say(c, p ? tr("Made the palette \"%1\" with %2 colours.").arg(p->name).arg(p->swatches.size())
                 : tr("No colours here that are not in a palette already."));
    }

} // namespace

WP_REGISTER_COMMAND({ "colour.replace", QT_TRANSLATE_NOOP("wp::Commands", "Replace Colour..."), "Drawing", 700,
    {},
    [](const AppContext &c) {
        const QRect r = c.window->rect();
        openReplaceColourCard(
            c.doc, c.window, QRect(r.right() - kit::px(300), r.top() + kit::px(80), 1, 1), c.doc->currentColor());
    },
    [](const AppContext &c) { return c.doc && c.window; } })

WP_REGISTER_COMMAND({ "colour.link", QT_TRANSLATE_NOOP("wp::Commands", "Link Colours to the Palette"),
    "Drawing", 710, {},
    [](const AppContext &c) {
        const int n = colourops::linkColours(c.doc);
        say(c, n ? tr("Linked %1 lines and fills to palette colours.").arg(n)
                : locked(c) ? tr("The layer is locked.")
                            : tr("No free colour here equals a palette colour."));
    },
    hasDocument })

WP_REGISTER_COMMAND({ "colour.unlink", QT_TRANSLATE_NOOP("wp::Commands", "Unlink Colours from the Palette"),
    "Drawing", 711, {},
    [](const AppContext &c) {
        const int n = colourops::unlinkColours(c.doc);
        say(c, n ? tr("Unlinked %1 lines and fills. They keep their colour.").arg(n)
                : locked(c) ? tr("The layer is locked.")
                            : tr("Nothing here is linked to a palette."));
    },
    hasDocument })

WP_REGISTER_COMMAND({ "colour.collectLayer",
    QT_TRANSLATE_NOOP("wp::Commands", "Collect Colours of This Layer into a Palette"), "Drawing", 720, {},
    [](const AppContext &c) { collect(c, colourops::Scope::Layer); }, hasDocument })

WP_REGISTER_COMMAND({ "colour.collectScene",
    QT_TRANSLATE_NOOP("wp::Commands", "Collect Colours of the Scene into a Palette"), "Drawing", 721, {},
    [](const AppContext &c) { collect(c, colourops::Scope::Scene); }, hasDocument })

} // namespace wp
