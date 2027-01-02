#include "agent/NatureOps.h"

#include "agent/HybridOps.h"
#include "agent/Ids.h"
#include "agent/Mcp.h"
#include "app/NatureCommands.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "panels/PanelRegistry.h"
#include "render/Nature.h"

#include <QColor>
#include <QHash>
#include <QRegularExpression>

namespace wp::agent {

bool isNatureOperation(const QString &verb) { return verb == QLatin1String("nature"); }

QString natureHelp()
{
    QStringList names;
    for (const NatureKind &k : natureKinds())
        names << QLatin1String(k.id);
    return QStringLiteral("Drawn rain, fire, smoke and water. A layer of its own, moved and keyed by its transform.\n"
                          "nature NAME [amount=1 size=1 speed=1 wind=-1..1 height=0..1 tones=2..4 col=#rrggbb col2= col3= "
                          "outline=0|1 step=1..3 seed=1] [behind]\n"
                          "NAME: %1\n"
                          "height: where the base, ground or water lies, from the top. step: frames a drawing is held.\n"
                          "Change one later: ly ID, then set gen.amount 2. nature draw A-B: those frames of the current "
                          "nature layer become drawings.")
        .arg(names.join(QLatin1Char(' ')));
}

Reply natureOperation(const AppContext &ctx, const QString &line)
{
    Document &doc = *ctx.doc;
    const QStringList words = line.simplified().split(QLatin1Char(' '));
    const QString what = words.value(1);
    if (what == QLatin1String("draw")) {
        static const QRegularExpression range(QStringLiteral("^(\\d+)-(\\d+)$"));
        const auto m = range.match(words.value(2));
        const int from = words.size() > 2 ? m.captured(1).toInt() : 1;
        const int to = words.size() > 2 ? m.captured(2).toInt() : doc.scene().frameCount;
        if (words.size() > 2 && !m.hasMatch())
            return { QStringLiteral("nature draw A-B"), true };
        Uid made = 0;
        // The current layer when it is one, else the nature layer on top.
        const auto nature = [](const Layer *l) {
            return l && l->visible && l->type == LayerType::Generator && l->generator.type == GeneratorSettings::Type::Nature;
        };
        const Layer *source = doc.scene().findLayer(doc.currentLayerUid());
        std::function<void(const Layer *)> look = [&](const Layer *at) {
            for (const auto &child : at->children) {
                if (!nature(source) && nature(child.get()))
                    source = child.get();
                look(child.get());
            }
        };
        if (!nature(source))
            look(doc.rootLayer());
        natureToDrawings(ctx, source ? source->uid : 0, from - 1, to - 1, true, [&made](Uid uid) { made = uid; });
        if (!made)
            return { QStringLiteral("nature draw: choose a nature layer (ly ID) and frames inside the scene"), true };
        return { QStringLiteral("ok ") + ids::layer(doc, made) + QStringLiteral(" vec"), false };
    }
    if (natureKind(what) < 0)
        return { QStringLiteral("no nature \"%1\". wp_help nature").arg(what.left(20)), true };
    // Read everything first: a wrong word changes nothing.
    static const QHash<QString, QString> keys { { "amount", "amount" }, { "size", "size" }, { "speed", "speed" },
        { "wind", "wind" }, { "height", "height" }, { "tones", "tones" }, { "col", "color1" }, { "col2", "color2" },
        { "col3", "color3" }, { "outline", "outline" }, { "step", "step" }, { "seed", "seed" } };
    QVariantMap set;
    bool behind = false;
    for (const QString &w : words.mid(2)) {
        if (w == QLatin1String("behind")) {
            behind = true; // Behind the character of a hybrid scene
            continue;
        }
        const QString key = keys.value(w.section(QLatin1Char('='), 0, 0)), value = w.section(QLatin1Char('='), 1);
        bool ok = false;
        if (key.startsWith(QLatin1String("color"))) {
            const QColor c(value);
            ok = c.isValid();
            set.insert(key, c);
        } else {
            const double v = value.toDouble(&ok);
            if (key == QLatin1String("outline"))
                set.insert(key, v != 0);
            else
                set.insert(key, v);
        }
        if (key.isEmpty() || !ok)
            return { QStringLiteral("\"%1\": wp_help nature").arg(w.left(30)), true };
    }
    const Uid uid = addNature(doc, what);
    if (!uid)
        return { QStringLiteral("the layer could not be made"), true };
    if (!set.isEmpty())
        doc.modifyLayer(uid, QStringLiteral("Nature"), [&](Layer &l) {
            for (auto it = set.cbegin(); it != set.cend(); ++it)
                l.generator.params.insert(it.key(), it.value());
        });
    hybridTake(ctx, uid, behind);
    return { QStringLiteral("ok ") + ids::layer(doc, uid), false };
}

} // namespace wp::agent
