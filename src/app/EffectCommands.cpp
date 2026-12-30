// One command for every layer effect, so that the menu, the search, shortcuts
// and MCP offer all of them without a list of their own.

#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "core/Document.h"
#include "widerpro_rs.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace wp {

namespace {

    void addEffect(const AppContext &ctx, LayerEffect::Type type)
    {
        const Layer *l = ctx.doc->currentLayer();
        if (!l)
            return;
        ctx.doc->modifyLayer(l->uid, QObject::tr("Add %1").arg(LayerEffect::typeName(type)),
            [type](Layer &layer) { layer.effects.push_back(LayerEffect::create(type)); });
        if (auto *w = qobject_cast<MainWindow *>(ctx.window))
            w->showPanel(QStringLiteral("effects"));
    }

    // Runs before the application exists. The names are translated when they
    // are shown, like those of all commands.
    bool registerAll()
    {
        const QJsonObject catalog = QJsonDocument::fromJson(QByteArray(wp_fx_catalog())).object();
        static QVector<QByteArray> names; // Commands keep pointers to their names
        const QJsonArray effects = catalog.value("effects").toArray();
        names.reserve(effects.size());
        int order = 1000;
        for (const QJsonValue &v : effects) {
            const QJsonObject e = v.toObject();
            names << e.value("name").toString().toUtf8();
            const auto type = LayerEffect::Type(e.value("kind").toInt());
            CommandInfo c;
            c.id = QStringLiteral("layer.effect.") + e.value("id").toString();
            c.text = names.last().constData();
            c.menu = QStringLiteral("Layer/Add Effect/") + e.value("group").toString();
            c.order = order++;
            c.run = [type](const AppContext &ctx) { addEffect(ctx, type); };
            c.enabled = [](const AppContext &ctx) { return ctx.doc && ctx.doc->currentLayer(); };
            CommandRegistry::add(c);
        }
        return true;
    }
    [[maybe_unused]] const bool registered = registerAll();

} // namespace

} // namespace wp
