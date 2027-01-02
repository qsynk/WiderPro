#include "agent/NodeOps.h"

#include "agent/Ids.h"
#include "core/Document.h"
#include "core/EffectCatalog.h"
#include "core/nodes/Looks.h"
#include "io/NodeJson.h"

#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace wp::agent {

namespace {

    Reply bad(const QString &why)
    {
        return { why, true };
    }

    // Words, with "quoted text" kept whole (also after key=).
    QStringList wordsOf(const QString &line)
    {
        static const QRegularExpression word(QStringLiteral("(?:[^\\s\"]|\"[^\"]*\"?)+"));
        QStringList out;
        for (auto it = word.globalMatch(line); it.hasNext();)
            out << it.next().captured().remove(QLatin1Char('"'));
        return out;
    }

    QString idOf(int node)
    {
        return QStringLiteral("n%1").arg(node);
    }

    int nodeId(const NodeGraph &g, const QString &word)
    {
        bool ok = false;
        const int id = word.mid(1).toInt(&ok);
        return ok && word.startsWith(QLatin1Char('n')) && g.node(id) ? id : 0;
    }

    QString modeName(int mode)
    {
        return mode < 0 ? QStringLiteral("layer")
                        : blendModeName(BlendMode(mode)).remove(QLatin1Char(' ')).toLower();
    }

    QString valueText(const QString &key, const QVariant &v)
    {
        if (key == QLatin1String("mode") && v.typeId() == QMetaType::Int && v.toInt() >= -1
            && v.toInt() < int(BlendMode::PassThrough))
            return modeName(v.toInt());
        if (v.typeId() == QMetaType::QColor) {
            const QColor c = v.value<QColor>();
            QString s = c.name();
            if (c.alpha() < 255)
                s += QStringLiteral("%1").arg(c.alpha(), 2, 16, QLatin1Char('0'));
            return s;
        }
        if (v.typeId() == QMetaType::Bool)
            return v.toBool() ? QStringLiteral("on") : QStringLiteral("off");
        if (v.typeId() == QMetaType::Double || v.typeId() == QMetaType::Int || v.typeId() == QMetaType::LongLong)
            return QString::number(std::round(v.toDouble() * 100) / 100);
        return v.toString().left(40);
    }

    // `text` as a value for this setting of the node; invalid when it is none.
    QVariant parse(const Node &n, const QString &key, const QString &text)
    {
        const QVariant now = n.fx.params.value(key);
        if (!now.isValid())
            return {};
        if (key == QLatin1String("mode") && n.kind == NodeKind::Blend) {
            for (int m = -1; m < int(BlendMode::PassThrough); ++m)
                if (modeName(m) == text.toLower())
                    return m;
            return {};
        }
        if (now.typeId() == QMetaType::QColor) {
            QString s = text;
            int alpha = 255;
            bool ok = true;
            if (s.size() == 9) {
                alpha = s.right(2).toInt(&ok, 16);
                s.chop(2);
            }
            QColor c = QColor::fromString(s);
            if (!ok || !c.isValid())
                return {};
            c.setAlpha(alpha);
            return c;
        }
        if (now.typeId() == QMetaType::QString && n.kind != NodeKind::Effect)
            return text;
        const auto named = [&](std::initializer_list<const char *> names) {
            int i = 0;
            for (const char *name : names) {
                if (text == QLatin1String(name) || text == QString::number(i))
                    return QVariant(i);
                ++i;
            }
            return QVariant();
        };
        if (n.kind == NodeKind::Pass && key == QLatin1String("pass"))
            return named({ "picture", "colour", "shade", "lines", "depth", "objects" });
        if (n.kind == NodeKind::Tones && key == QLatin1String("pattern"))
            return named({ "none", "dots", "hatch" });
        if (now.typeId() == QMetaType::Bool) {
            if (text == QLatin1String("on") || text == QLatin1String("1") || text == QLatin1String("true"))
                return true;
            if (text == QLatin1String("off") || text == QLatin1String("0") || text == QLatin1String("false"))
                return false;
            return {};
        }
        bool ok = false;
        const double number = text.toDouble(&ok);
        if (n.kind == NodeKind::Effect) {
            if (const EffectInfo *info = effectInfo(n.fx.type))
                for (const ParamSpec &spec : info->params) {
                    if (spec.key != key)
                        continue;
                    if (spec.kind == ParamSpec::Kind::Choice) {
                        const qsizetype at = ok ? qsizetype(number) : spec.choices.indexOf(text);
                        return at >= 0 && at < spec.choices.size() ? QVariant(int(at)) : QVariant();
                    }
                    if (spec.kind == ParamSpec::Kind::Layer)
                        return text; // Checked where it is set
                    if (spec.kind == ParamSpec::Kind::Number)
                        return ok && std::isfinite(number) ? QVariant(std::clamp(number, spec.min, spec.max))
                                                           : QVariant();
                    return {};
                }
        }
        return ok && std::isfinite(number) ? QVariant(std::clamp(number, -1e6, 1e6)) : QVariant();
    }

    // key=value words put into a node. `frame` >= 0 writes keys.
    QString apply(Document &doc, Node &n, const QStringList &words, int frame)
    {
        for (const QString &word : words) {
            const QString key = word.section(QLatin1Char('='), 0, 0);
            const QString text = word.section(QLatin1Char('='), 1);
            if (word == QLatin1String("off")) {
                n.off = true;
            } else if (word == QLatin1String("on")) {
                n.off = false;
            } else if (!word.contains(QLatin1Char('='))) {
                return QStringLiteral("\"%1\": key=value expected").arg(word.left(20));
            } else if (key == QLatin1String("name")) {
                n.name = text.left(80);
            } else if (key == QLatin1String("layer") || (key == QLatin1String("matte") && n.kind == NodeKind::Effect)) {
                const Uid uid = ids::find(doc, text);
                if (!uid || !doc.scene().findLayer(uid))
                    return QStringLiteral("no layer %1").arg(text.left(20));
                if (key == QLatin1String("layer")) {
                    n.layer = uid;
                } else {
                    n.fx.params[key] = QString::number(uid);
                }
            } else {
                const QVariant value = parse(n, key, text);
                if (!value.isValid())
                    return QStringLiteral("%1 has no %2=%3. It has: %4")
                        .arg(NodeGraph::kindId(n.kind), key.left(20), text.left(20),
                            QStringList(n.fx.params.keys()).join(QLatin1Char(' ')));
                if (frame >= 0)
                    n.fx.addKey(key, frame);
                n.fx.setParam(key, value, std::max(0, frame));
            }
        }
        return {};
    }

    int inputNamed(const Node &n, const QString &name)
    {
        const QStringList names = NodeGraph::inputNames(n.kind);
        if (name == QLatin1String("in") && !names.isEmpty())
            return 0;
        return int(names.indexOf(name));
    }

    void placeNear(const NodeGraph &g, Node &n)
    {
        const Node *out = g.mainOutput();
        const QPointF from = out ? out->pos + QPointF(0, NodeGraph::kHeight + 24) : QPointF();
        n.pos = from;
        for (int i = 0; i < 500; ++i) {
            const bool taken = std::any_of(g.nodes.begin(), g.nodes.end(), [&n](const Node &o) {
                return std::abs(o.pos.x() - n.pos.x()) < NodeGraph::kWidth
                    && std::abs(o.pos.y() - n.pos.y()) < NodeGraph::kHeight;
            });
            if (!taken)
                break;
            n.pos = from + QPointF(((i + 1) % 6) * 220.0, ((i + 1) / 6) * 152.0);
        }
    }

    // `work` on a copy of the graph; put back only when it went well.
    Reply change(Document &doc, const QString &text, const std::function<Reply(NodeGraph &)> &work)
    {
        NodeGraph g = doc.scene().nodes;
        if (g.isEmpty())
            g = NodeGraph::fromLayers(doc.scene());
        const Reply r = work(g);
        if (!r.error)
            doc.modifyNodes(text, [&g](NodeGraph &to) { to = g; });
        return r;
    }

    Reply add(Document &doc, QStringList words, int frame)
    {
        const QString usage = QStringLiteral(
            "node+ layer|blend|matte|colour|move|time|switch|output|rest|group|EFFECT [NAME] [key=value]");
        if (words.isEmpty())
            return bad(usage);
        const QString type = words.takeFirst();
        return change(doc, QObject::tr("Add Node"), [&](NodeGraph &g) -> Reply {
            Node n;
            const auto kind = NodeGraph::kindOf(type);
            if (kind && *kind != NodeKind::Effect) {
                n = NodeGraph::make(*kind);
            } else if (const EffectInfo *info = effectInfo(type)) {
                n = NodeGraph::make(NodeKind::Effect);
                n.fx = LayerEffect::create(info->type);
            } else {
                return bad(QStringLiteral("no node type \"%1\". %2").arg(type.left(30), usage));
            }
            QStringList of, rest, wires;
            const QStringList sockets = NodeGraph::inputNames(n.kind);
            for (const QString &w : std::as_const(words)) {
                // Lines can be said in the same breath: below=n3, into=n9.
                const QString key = w.section(QLatin1Char('='), 0, 0);
                if (w.contains(QLatin1Char('=')) && (sockets.contains(key) || key == QLatin1String("into"))) {
                    wires << w;
                    continue;
                }
                if (w.startsWith(QLatin1String("of=")))
                    of = w.mid(3).split(QLatin1Char(','), Qt::SkipEmptyParts);
                else if (!w.contains(QLatin1Char('=')) && w != QLatin1String("off") && n.name.isEmpty())
                    n.name = w.left(80);
                else
                    rest << w;
            }
            if (const QString why = apply(doc, n, rest, -1); !why.isEmpty())
                return bad(why);
            Q_UNUSED(frame);
            if ((n.kind == NodeKind::Layer || n.kind == NodeKind::Pass || n.kind == NodeKind::InFront) && !n.layer)
                return bad(QStringLiteral("node+ %1 layer=ID").arg(NodeGraph::kindId(n.kind)));
            if (n.kind == NodeKind::Output && n.name.isEmpty())
                return bad(QStringLiteral("node+ output NAME (the picture is there already)"));
            placeNear(g, n);
            const int id = g.add(n);
            for (const QString &member : std::as_const(of)) {
                const int m = nodeId(g, member);
                if (n.kind != NodeKind::Group || !m || m == id)
                    return bad(QStringLiteral("group: of=n1,n2"));
                g.node(m)->group = id;
            }
            for (const QString &w : std::as_const(wires)) {
                const QString key = w.section(QLatin1Char('='), 0, 0);
                const int other = nodeId(g, w.section(QLatin1Char('='), 1));
                if (!other)
                    return bad(QStringLiteral("%1: no such node").arg(w.left(30)));
                if (key == QLatin1String("into")) {
                    // Into the line that feeds that node's first input.
                    const int before = g.source(other, 0);
                    if (NodeGraph::inputCount(n.kind) && before)
                        g.link(before, id, 0);
                    else if (before && n.kind != NodeKind::Layer && n.kind != NodeKind::Colour)
                        return bad(QStringLiteral("into: %1 takes nothing").arg(type));
                    if (!g.link(id, other, 0))
                        return bad(QStringLiteral("into=%1 would make a loop, or it takes nothing").arg(idOf(other)));
                    g.node(id)->pos = g.node(other)->pos + QPointF(0, NodeGraph::kHeight + 24);
                } else if (!g.link(other, id, int(sockets.indexOf(key)))) {
                    return bad(QStringLiteral("%1 would make a loop, or gives nothing").arg(w.left(30)));
                }
            }
            return { QStringLiteral("ok %1").arg(idOf(id)) };
        });
    }

    Reply set(Document &doc, QStringList words, int frame)
    {
        if (words.isEmpty() || !nodeId(doc.scene().nodes, words.first()))
            return bad(QStringLiteral("node ID key=value|off|on|delete [@frame]. wp_get nodes lists them"));
        const int id = nodeId(doc.scene().nodes, words.takeFirst());
        int key = -1;
        for (qsizetype i = words.size(); i-- > 0;)
            if (words[i].startsWith(QLatin1Char('@'))) {
                bool ok = false;
                key = words[i].mid(1).toInt(&ok) - 1;
                if (!ok || key < 0 || key >= doc.scene().frameCount)
                    return bad(QStringLiteral("@frame: 1-%1").arg(doc.scene().frameCount));
                words.removeAt(i);
            }
        Q_UNUSED(frame);
        return change(doc, QObject::tr("Change Node"), [&](NodeGraph &g) -> Reply {
            if (words.removeAll(QStringLiteral("delete"))) {
                g.remove({ id });
                return { QStringLiteral("ok") };
            }
            Node *n = g.node(id);
            // A setting that is animated takes a key where the playhead is.
            for (const QString &w : std::as_const(words)) {
                const QString name = w.section(QLatin1Char('='), 0, 0);
                if (key < 0 && w.contains(QLatin1Char('=')) && n->fx.isAnimated(name)) {
                    const QVariant value = parse(*n, name, w.section(QLatin1Char('='), 1));
                    if (value.isValid())
                        n->fx.setParam(name, value, doc.currentFrame());
                }
            }
            const QString why = apply(doc, *n, words, key);
            return why.isEmpty() ? Reply { QStringLiteral("ok") } : bad(why);
        });
    }

    Reply join(Document &doc, const QStringList &words)
    {
        return change(doc, QObject::tr("Connect"), [&](NodeGraph &g) -> Reply {
            const int from = words.size() >= 2 ? nodeId(g, words[0]) : 0;
            const int to = words.size() >= 2 ? nodeId(g, words[1]) : 0;
            if (!from || !to)
                return bad(QStringLiteral("link FROM TO [input]: two node ids, see wp_get nodes"));
            const Node *n = g.node(to);
            int input = words.size() > 2 ? inputNamed(*n, words[2]) : -1;
            if (words.size() <= 2) {
                // The first free input, never a mask unasked; a node with one
                // picture input takes the new line in its place.
                QStringList names = NodeGraph::inputNames(n->kind);
                names.removeAll(QStringLiteral("mask"));
                for (qsizetype i = 0; i < names.size() && input < 0; ++i)
                    if (!g.source(to, inputNamed(*n, names[i])))
                        input = inputNamed(*n, names[i]);
                if (input < 0 && names.size() == 1)
                    input = inputNamed(*n, names.first());
            }
            if (input < 0)
                return bad(QStringLiteral("%1 has the inputs: %2")
                               .arg(idOf(to), NodeGraph::inputNames(n->kind).join(QLatin1Char(' '))));
            if (!g.link(from, to, input))
                return bad(QStringLiteral("that would make a loop, or %1 gives nothing").arg(idOf(from)));
            return { QStringLiteral("ok") };
        });
    }

    Reply part(Document &doc, const QStringList &words)
    {
        return change(doc, QObject::tr("Disconnect"), [&](NodeGraph &g) -> Reply {
            const int to = words.isEmpty() ? 0 : nodeId(g, words[0]);
            if (!to)
                return bad(QStringLiteral("unlink TO [input]"));
            const Node *n = g.node(to);
            const int input = words.size() > 1 ? inputNamed(*n, words[1]) : -1;
            if (words.size() > 1 && input < 0)
                return bad(QStringLiteral("no input %1").arg(words[1].left(20)));
            for (int i = 0; i < NodeGraph::inputCount(n->kind); ++i)
                if (input < 0 || i == input)
                    g.unlink(to, i);
            return { QStringLiteral("ok") };
        });
    }

    Reply whole(Document &doc, const QStringList &words)
    {
        const QString what = words.value(0);
        if (what == QLatin1String("make")) {
            const NodeGraph made = NodeGraph::fromLayers(doc.scene());
            doc.modifyNodes(QObject::tr("Make Nodes from the Layers"), [&made](NodeGraph &g) { g = made; });
            return { QStringLiteral("ok %1 nodes").arg(made.nodes.size()) };
        }
        if (what == QLatin1String("remove")) {
            doc.modifyNodes(QObject::tr("Remove All Nodes"), [](NodeGraph &g) { g = NodeGraph(); });
            return { QStringLiteral("ok") };
        }
        if (what == QLatin1String("tidy"))
            return change(doc, QObject::tr("Tidy Up Nodes"), [](NodeGraph &g) {
                g.tidy();
                return Reply { QStringLiteral("ok") };
            });
        if (what == QLatin1String("look")) {
            const QString name = words.mid(1).join(QLatin1Char(' '));
            Look look;
            for (const QString &id : looks::builtinIds())
                if (id.compare(name, Qt::CaseInsensitive) == 0
                    || looks::builtinName(id).compare(name, Qt::CaseInsensitive) == 0)
                    look = looks::builtin(id, doc.scene().frameCount);
            if (look.isEmpty())
                for (const QString &saved : io::savedLooks())
                    if (saved.compare(name, Qt::CaseInsensitive) == 0)
                        look = io::loadLook(saved);
            if (look.isEmpty())
                return bad(QStringLiteral("no look \"%1\". Looks: %2")
                               .arg(name.left(40), (looks::builtinIds() + io::savedLooks()).join(QLatin1Char(' '))));
            return change(doc, QObject::tr("Add Look"), [&look](NodeGraph &g) -> Reply {
                const int group = looks::apply(g, look);
                return group ? Reply { QStringLiteral("ok %1").arg(idOf(group)) } : bad(QStringLiteral("no output"));
            });
        }
        return bad(QStringLiteral("nodes make|remove|tidy|look NAME"));
    }

} // namespace

bool isNodeOperation(const QString &verb)
{
    return verb == QLatin1String("node") || verb == QLatin1String("node+") || verb == QLatin1String("nodes")
        || verb == QLatin1String("link") || verb == QLatin1String("unlink");
}

Reply nodeOperation(const AppContext &ctx, const QString &line, int frame)
{
    Document &doc = *ctx.doc;
    if (doc.scene().symbol)
        return bad(QStringLiteral("nodes belong to a shot, not to a symbol"));
    QStringList words = wordsOf(line);
    const QString verb = words.isEmpty() ? QString() : words.takeFirst();
    if (verb == QLatin1String("node+"))
        return add(doc, words, frame);
    if (verb == QLatin1String("node"))
        return set(doc, words, frame);
    if (verb == QLatin1String("link"))
        return join(doc, words);
    if (verb == QLatin1String("unlink"))
        return part(doc, words);
    return whole(doc, words);
}

Reply listNodes(Document &doc, int offset)
{
    const NodeGraph &g = doc.scene().nodes;
    if (g.isEmpty())
        return { QStringLiteral("no nodes: the picture is the layers. nodes make, node+ or nodes look NAME") };
    if (offset < 0 || offset > g.nodes.size())
        return { QStringLiteral("offset 0..%1").arg(g.nodes.size()), true };
    QStringList rows { QStringLiteral("%1 nodes").arg(g.nodes.size()) };
    for (int i = offset; i < g.nodes.size() && i < offset + 60; ++i) {
        const Node &n = g.nodes[i];
        QStringList row { idOf(n.id),
            n.kind == NodeKind::Effect && effectInfo(n.fx.type) ? effectInfo(n.fx.type)->id
                                                                : NodeGraph::kindId(n.kind) };
        if (n.layer)
            row << (doc.scene().findLayer(n.layer) ? ids::layer(doc, n.layer) : QStringLiteral("deleted"));
        if (!n.name.isEmpty())
            row << QLatin1Char('"') + n.name.left(48) + QLatin1Char('"');
        const QStringList inputs = NodeGraph::inputNames(n.kind);
        for (int k = 0; k < inputs.size(); ++k)
            if (const int from = g.source(n.id, k))
                row << inputs[k] + QLatin1Char('=') + idOf(from);
        // Only what is not as it starts.
        const Node fresh = n.kind == NodeKind::Effect ? [&n]() {
            Node f = NodeGraph::make(NodeKind::Effect);
            f.fx = LayerEffect::create(n.fx.type);
            return f;
        }() : NodeGraph::make(n.kind);
        const QVariantMap params = n.fx.paramsAt(doc.currentFrame());
        for (auto it = params.begin(); it != params.end(); ++it)
            if (it.value() != fresh.fx.params.value(it.key()) || n.fx.isAnimated(it.key()))
                row << it.key() + QLatin1Char('=') + valueText(it.key(), it.value())
                        + (n.fx.isAnimated(it.key()) ? QStringLiteral("~") : QString());
        if (n.off)
            row << QStringLiteral("off");
        if (n.group)
            row << QStringLiteral("in=") + idOf(n.group);
        rows << row.join(QLatin1Char(' '));
    }
    if (offset + 60 < g.nodes.size())
        rows << QStringLiteral("more @%1").arg(offset + 60);
    return { rows.join(QLatin1Char('\n')) };
}

} // namespace wp::agent
