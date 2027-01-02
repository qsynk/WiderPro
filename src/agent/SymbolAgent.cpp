#include "agent/SymbolAgent.h"

#include "agent/Ids.h"
#include "core/Document.h"
#include "core/Symbols.h"
#include "panels/library/BuiltinSymbols.h"
#include "panels/library/LibraryStore.h"

#include <cmath>

namespace wp::agent {

namespace {

    const Scene *named(const Document &doc, const QString &name)
    {
        for (const Scene *s : symbols::all(doc.scene()))
            if (s->timelineName.compare(name, Qt::CaseInsensitive) == 0)
                return s;
        return nullptr;
    }

    QString builtinNamed(const QString &name)
    {
        for (const QString &id : builtinsymbols::ids())
            if (id.compare(name, Qt::CaseInsensitive) == 0
                || builtinsymbols::title(id).compare(name, Qt::CaseInsensitive) == 0)
                return id;
        return {};
    }

    Reply bad(const QString &why)
    {
        return { why, true };
    }

    Reply make(Document &doc, QString rest)
    {
        QVector<Uid> chosen;
        const qsizetype at = rest.indexOf(QLatin1String(" of="));
        if (at >= 0) {
            const QStringList given = rest.mid(at + 4).split(QLatin1Char(','), Qt::SkipEmptyParts);
            for (const QString &g : given) {
                const Uid uid = ids::find(doc, g.trimmed());
                if (!uid || !doc.scene().findLayer(uid))
                    return bad(QStringLiteral("no layer %1").arg(g.left(20)));
                chosen << uid;
            }
            rest = rest.left(at);
        } else {
            chosen << doc.currentLayerUid();
        }
        rest = rest.trimmed();
        if (rest.isEmpty() || rest.size() > 80)
            return bad(QStringLiteral("sym+ NAME [of=ID,ID]"));
        QString why;
        Layer *made = symbols::make(doc, chosen, rest, &why);
        if (!made)
            return bad(why);
        const Scene *sym = symbols::find(doc.scene(), made->instance.symbol);
        return { QStringLiteral("ok %1 \"%2\" %3f")
                     .arg(ids::layer(doc, made->uid), sym->timelineName)
                     .arg(sym->frameCount) };
    }

    Reply place(Document &doc, const QString &rest, int frame, double grid)
    {
        const QString usage = QStringLiteral(
            "sym NAME at X Y [scale=1 turn=0 flip loop|once|swing|hold=F speed=1 from=1]");
        const qsizetype at = rest.lastIndexOf(QLatin1String(" at "));
        if (at <= 0)
            return bad(usage);
        const QString name = rest.left(at).trimmed();
        QStringList words = rest.mid(at + 4).split(QLatin1Char(' '), Qt::SkipEmptyParts);
        bool okX = false, okY = false;
        if (words.size() < 2)
            return bad(usage);
        const double x = words.takeFirst().toDouble(&okX), y = words.takeFirst().toDouble(&okY);
        if (!okX || !okY || std::abs(x) > 1e6 || std::abs(y) > 1e6)
            return bad(usage);
        double scale = 1, turn = 0;
        bool flip = false;
        SymbolInstance how;
        for (const QString &word : std::as_const(words)) {
            const QString key = word.section(QLatin1Char('='), 0, 0);
            bool ok = false;
            const double v = word.section(QLatin1Char('='), 1).toDouble(&ok);
            if (word == QLatin1String("loop"))
                how.play = SymbolInstance::Play::Loop;
            else if (word == QLatin1String("once"))
                how.play = SymbolInstance::Play::Once;
            else if (word == QLatin1String("swing"))
                how.play = SymbolInstance::Play::PingPong;
            else if (word == QLatin1String("flip"))
                flip = true;
            else if (key == QLatin1String("hold") && ok && v >= 1 && v <= 100000)
                how.play = SymbolInstance::Play::Single, how.frame = int(v) - 1;
            else if (key == QLatin1String("from") && ok && v >= 1 && v <= 100000)
                how.first = int(v) - 1;
            else if (key == QLatin1String("speed") && ok && v >= 0.05 && v <= 20)
                how.speed = v;
            else if (key == QLatin1String("scale") && ok && v > 0.001 && v <= 100)
                scale = v;
            else if (key == QLatin1String("turn") && ok && std::abs(v) <= 36000)
                turn = v;
            else
                return bad(usage);
        }
        const Scene &scene = doc.scene();
        const QPointF stage = scene.cameraToOutput(frame).inverted().map(
            QPointF(x * scene.width / grid, y * scene.height / grid));
        Layer *made = nullptr;
        QString why;
        if (const Scene *sym = named(doc, name)) {
            made = symbols::place(doc, sym->symbolId, &stage, &why);
        } else if (const QString id = builtinNamed(name); !id.isEmpty()) {
            library::Entry entry;
            entry.kind = library::Entry::Kind::Builtin;
            entry.builtin = id;
            made = library::put(doc, entry, &stage, &why);
        } else {
            return bad(QStringLiteral("no symbol \"%1\". wp_get symbols lists them").arg(name.left(40)));
        }
        if (!made)
            return bad(why);
        how.symbol = made->instance.symbol;
        doc.modifyLayer(made->uid, QObject::tr("Place Symbol"), [&](Layer &l) {
            l.instance = how;
            l.transform.channel(Channel::ScaleX).setBaseValue(flip ? -scale : scale);
            l.transform.channel(Channel::ScaleY).setBaseValue(scale);
            l.transform.channel(Channel::Rotation).setBaseValue(turn);
        });
        return { QStringLiteral("ok %1").arg(ids::layer(doc, made->uid)) };
    }

} // namespace

bool isSymbolOperation(const QString &verb)
{
    return verb == QLatin1String("sym") || verb == QLatin1String("sym+");
}

Reply symbolOperation(const AppContext &ctx, const QString &line, int frame, double grid)
{
    const QString text = line.simplified();
    const QString rest = text.section(QLatin1Char(' '), 1);
    return text.section(QLatin1Char(' '), 0, 0) == QLatin1String("sym+") ? make(*ctx.doc, rest)
                                                                          : place(*ctx.doc, rest, frame, grid);
}

Reply listSymbols(Document &doc, int offset)
{
    const QVector<const Scene *> all = symbols::all(doc.scene());
    if (offset < 0 || offset > all.size())
        return { QStringLiteral("offset 0..%1").arg(all.size()), true };
    QStringList rows { QStringLiteral("%1 symbols").arg(all.size()) };
    for (int i = offset; i < all.size() && i < offset + 40; ++i) {
        const Scene *s = all[i];
        QString row = QStringLiteral("\"%1\" %2f uses=%3")
                          .arg(s->timelineName)
                          .arg(s->frameCount)
                          .arg(symbols::uses(doc.scene(), s->symbolId));
        if (!s->symbolFolder.isEmpty())
            row += QStringLiteral(" folder=") + s->symbolFolder;
        rows << row;
    }
    if (offset + 40 < all.size())
        rows << QStringLiteral("more @%1").arg(offset + 40);
    rows << QStringLiteral("built in: ") + builtinsymbols::ids().join(QLatin1Char(' '));
    return { rows.join(QLatin1Char('\n')) };
}

} // namespace wp::agent
