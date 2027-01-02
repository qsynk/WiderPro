#include "io/NodeJson.h"

#include "io/ProjectIO.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>
#include <cmath>

namespace wp::io {

namespace {

    double finite(const QJsonValue &v)
    {
        const double d = v.toDouble();
        return std::isfinite(d) ? std::clamp(d, -1e7, 1e7) : 0.0;
    }

} // namespace

QJsonObject nodesToJson(const NodeGraph &graph)
{
    QJsonArray nodes, links, frames, known;
    for (const Node &n : graph.nodes) {
        QJsonObject o { { "id", n.id }, { "kind", NodeGraph::kindId(n.kind) }, { "x", n.pos.x() },
            { "y", n.pos.y() } };
        if (!n.name.isEmpty())
            o["name"] = n.name;
        if (n.off)
            o["off"] = true;
        if (n.layer)
            o["layer"] = QString::number(n.layer, 16);
        if (!n.fx.params.isEmpty())
            o["fx"] = effectJson(n.fx);
        if (n.group)
            o["group"] = n.group;
        if (n.open)
            o["open"] = true;
        nodes.append(o);
    }
    for (const NodeLink &l : graph.links)
        links.append(QJsonArray { l.from, l.to, l.input });
    for (const NodeFrame &f : graph.frames)
        frames.append(QJsonObject { { "id", f.id },
            { "rect", QJsonArray { f.rect.x(), f.rect.y(), f.rect.width(), f.rect.height() } },
            { "text", f.text }, { "colour", f.colour.name(QColor::HexArgb) }, { "note", f.note } });
    QList<Uid> uids = graph.known.values();
    std::sort(uids.begin(), uids.end());
    for (Uid u : std::as_const(uids))
        known.append(QString::number(u, 16));
    return { { "nodes", nodes }, { "links", links }, { "frames", frames }, { "known", known },
        { "next", graph.nextId } };
}

NodeGraph nodesFromJson(const QJsonObject &obj)
{
    NodeGraph g;
    constexpr int kMost = 20000;
    for (const QJsonValue &v : obj.value("nodes").toArray()) {
        const QJsonObject o = v.toObject();
        const auto kind = NodeGraph::kindOf(o.value("kind").toString());
        const int id = o.value("id").toInt();
        if (!kind || id <= 0 || id > 1000000 || g.node(id) || g.nodes.size() >= kMost)
            continue;
        Node n = NodeGraph::make(*kind);
        n.id = id;
        n.pos = QPointF(finite(o.value("x")), finite(o.value("y")));
        n.name = o.value("name").toString().left(200);
        n.off = o.value("off").toBool();
        n.layer = o.value("layer").toString().toULongLong(nullptr, 16);
        if (o.contains("fx")) {
            const LayerEffect read = effectFromJsonObject(o.value("fx").toObject());
            if (*kind == NodeKind::Effect) {
                n.fx = read;
            } else {
                // The bag of a node of another kind: only what was written.
                for (auto it = read.params.cbegin(); it != read.params.cend(); ++it)
                    if (n.fx.params.contains(it.key()))
                        n.fx.params[it.key()] = it.value();
                n.fx.tracks = read.tracks;
            }
        }
        n.group = o.value("group").toInt();
        n.open = o.value("open").toBool();
        g.nodes.push_back(n);
        g.nextId = std::max(g.nextId, id + 1);
    }
    for (Node &n : g.nodes) {
        const Node *group = g.node(n.group);
        if (n.group && (!group || group->kind != NodeKind::Group || n.group == n.id))
            n.group = 0;
    }
    for (const QJsonValue &v : obj.value("links").toArray()) {
        const QJsonArray a = v.toArray();
        g.link(a.at(0).toInt(), a.at(1).toInt(), a.at(2).toInt(-1));
    }
    for (const QJsonValue &v : obj.value("frames").toArray()) {
        const QJsonObject o = v.toObject();
        const QJsonArray r = o.value("rect").toArray();
        NodeFrame f;
        f.id = o.value("id").toInt();
        f.rect = QRectF(finite(r.at(0)), finite(r.at(1)), finite(r.at(2)), finite(r.at(3)));
        f.text = o.value("text").toString().left(2000);
        f.colour = QColor::fromString(o.value("colour").toString());
        f.note = o.value("note").toBool();
        g.frames.push_back(f);
        g.nextId = std::max(g.nextId, f.id + 1);
    }
    for (const QJsonValue &v : obj.value("known").toArray())
        g.known.insert(v.toString().toULongLong(nullptr, 16));
    g.nextId = std::max(g.nextId, obj.value("next").toInt());
    return g;
}

QJsonObject lookToJson(const Look &look)
{
    QJsonArray inputs;
    for (const auto &[node, input] : look.inputs)
        inputs.append(QJsonArray { node, input });
    return { { "look", look.name }, { "graph", nodesToJson(look.graph) }, { "inputs", inputs },
        { "result", look.result } };
}

Look lookFromJson(const QJsonObject &obj)
{
    Look look;
    look.name = obj.value("look").toString().left(100);
    look.graph = nodesFromJson(obj.value("graph").toObject());
    for (const QJsonValue &v : obj.value("inputs").toArray()) {
        const int node = v.toArray().at(0).toInt(), input = v.toArray().at(1).toInt(-1);
        const Node *n = look.graph.node(node);
        if (n && input >= 0 && input < NodeGraph::inputCount(n->kind))
            look.inputs.push_back({ node, input });
    }
    const int result = obj.value("result").toInt();
    const Node *n = look.graph.node(result);
    look.result = n && NodeGraph::hasOutput(n->kind) ? result : 0;
    return look;
}

QString looksFolder()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/looks");
}

namespace {

    // A file name that any system takes, and that gives the name back.
    QString lookFile(const QString &folder, const QString &name)
    {
        return folder + QLatin1Char('/')
            + QString::fromLatin1(name.trimmed().left(80).toUtf8().toPercentEncoding(" ", "."))
            + QStringLiteral(".json");
    }

} // namespace

QStringList savedLooks(const QString &folder)
{
    QStringList out;
    for (const QString &file : QDir(folder).entryList({ QStringLiteral("*.json") }, QDir::Files, QDir::Name))
        out << QString::fromUtf8(QByteArray::fromPercentEncoding(file.chopped(5).toLatin1()));
    return out;
}

Look loadLook(const QString &name, const QString &folder)
{
    QFile file(lookFile(folder, name));
    if (!file.open(QIODevice::ReadOnly) || file.size() > 16 * 1024 * 1024)
        return {};
    return lookFromJson(QJsonDocument::fromJson(file.readAll()).object());
}

bool saveLook(const Look &look, const QString &folder)
{
    if (look.isEmpty() || look.name.trimmed().isEmpty() || !QDir().mkpath(folder))
        return false;
    QSaveFile file(lookFile(folder, look.name));
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QJsonDocument(lookToJson(look)).toJson(QJsonDocument::Compact));
    return file.commit();
}

bool removeLook(const QString &name, const QString &folder)
{
    return QFile::remove(lookFile(folder, name));
}

} // namespace wp::io
