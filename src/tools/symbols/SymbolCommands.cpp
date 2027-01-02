#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "core/Document.h"
#include "core/Symbols.h"
#include "tools/symbols/SymbolEditing.h"
#include "tools/symbols/SymbolOps.h"

#include <QCoreApplication>

namespace wp {

namespace {

    void say(const AppContext &ctx, const QString &text)
    {
        if (auto *window = qobject_cast<MainWindow *>(ctx.window); window && !text.isEmpty())
            window->showStatus(text, 4000);
    }

    bool onInstance(const AppContext &ctx)
    {
        const Layer *l = ctx.doc ? ctx.doc->currentLayer() : nullptr;
        return l && l->type == LayerType::Instance;
    }

    bool inSymbol(const AppContext &ctx)
    {
        return ctx.doc && ctx.doc->scene().symbol;
    }

} // namespace

WP_REGISTER_COMMAND({ "symbol.make", QT_TRANSLATE_NOOP("wp::Commands", "Make a Symbol"), "Layer/Symbol", 860,
    "Ctrl+Shift+Y",
    [](const AppContext &ctx) {
        QString why;
        if (symbolops::makeFromChoice(*ctx.doc, QString(), &why))
            say(ctx, QCoreApplication::translate("wp::Symbols",
                    "Made a symbol. Double click it to change it; all its copies follow."));
        else
            say(ctx, why);
    },
    [](const AppContext &ctx) { return ctx.doc && symbolops::canMake(*ctx.doc); }, {}, "symbols/symbol" })
WP_REGISTER_COMMAND({ "symbol.edit", QT_TRANSLATE_NOOP("wp::Commands", "Edit Symbol"), "Layer/Symbol", 861, {},
    [](const AppContext &ctx) { SymbolEditing::of(*ctx.doc).enter(ctx.doc->currentLayerUid()); },
    onInstance })
WP_REGISTER_COMMAND({ "symbol.leave", QT_TRANSLATE_NOOP("wp::Commands", "Leave Symbol"), "Layer/Symbol", 862, {},
    [](const AppContext &ctx) { SymbolEditing::of(*ctx.doc).leave(); }, inSymbol })
WP_REGISTER_COMMAND({ "symbol.unique", QT_TRANSLATE_NOOP("wp::Commands", "Make Unique"), "Layer/Symbol", 863, {},
    [](const AppContext &ctx) { symbols::makeUnique(*ctx.doc, ctx.doc->currentLayerUid()); },
    onInstance })
WP_REGISTER_COMMAND({ "symbol.unpack", QT_TRANSLATE_NOOP("wp::Commands", "Turn into Layers"), "Layer/Symbol", 864,
    {}, [](const AppContext &ctx) { symbols::unpack(*ctx.doc, ctx.doc->currentLayerUid()); },
    onInstance })

} // namespace wp
