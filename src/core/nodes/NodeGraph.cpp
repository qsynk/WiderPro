#include "core/nodes/NodeGraph.h"

#include "core/Scene.h"

#include <QCoreApplication>
#include <QHash>

#include <algorithm>
#include <functional>

namespace wp {

namespace {

    constexpr double kColumn = 220;
    constexpr double kRow = 152;

    struct KindInfo {
        const char *id;
        const char *name;
    };
    constexpr KindInfo kKinds[] = {
        { "layer", QT_TRANSLATE_NOOP("wp::Nodes", "Layer") },
        { "rest", QT_TRANSLATE_NOOP("wp::Nodes", "Other layers") },
        { "effect", QT_TRANSLATE_NOOP("wp::Nodes", "Effect") },
        { "blend", QT_TRANSLATE_NOOP("wp::Nodes", "Blend") },
        { "matte", QT_TRANSLATE_NOOP("wp::Nodes", "Matte") },
        { "move", QT_TRANSLATE_NOOP("wp::Nodes", "Move") },
        { "colour", QT_TRANSLATE_NOOP("wp::Nodes", "Colour") },
        { "time", QT_TRANSLATE_NOOP("wp::Nodes", "Time") },
        { "switch", QT_TRANSLATE_NOOP("wp::Nodes", "Switch") },
        { "group", QT_TRANSLATE_NOOP("wp::Nodes", "Group") },
        { "output", QT_TRANSLATE_NOOP("wp::Nodes", "Output") },
        { "pass", QT_TRANSLATE_NOOP("wp::Nodes", "3D pass") },
        { "tones", QT_TRANSLATE_NOOP("wp::Nodes", "Tones") },
        { "infront", QT_TRANSLATE_NOOP("wp::Nodes", "In front") },
    };

} // namespace

const Node *NodeGraph::node(int id) const
{
    for (const Node &n : nodes)
        if (n.id == id)
            return &n;
    return nullptr;
}

Node *NodeGraph::node(int id)
{
    for (Node &n : nodes)
        if (n.id == id)
            return &n;
    return nullptr;
}

int NodeGraph::source(int id, int input) const
{
    for (const NodeLink &l : links)
        if (l.to == id && l.input == input)
            return l.from;
    return 0;
}

const Node *NodeGraph::mainOutput() const
{
    for (const Node &n : nodes)
        if (n.kind == NodeKind::Output && n.name.isEmpty())
            return &n;
    return nullptr;
}

QVector<const Node *> NodeGraph::namedOutputs() const
{
    QVector<const Node *> out;
    for (const Node &n : nodes)
        if (n.kind == NodeKind::Output && !n.name.isEmpty())
            out.push_back(&n);
    return out;
}

QStringList NodeGraph::inputNames(NodeKind kind)
{
    switch (kind) {
    case NodeKind::Effect:
        return { QStringLiteral("picture"), QStringLiteral("mask") };
    case NodeKind::Blend:
        return { QStringLiteral("below"), QStringLiteral("above"), QStringLiteral("mask") };
    case NodeKind::Matte:
    case NodeKind::Move:
    case NodeKind::Time:
    case NodeKind::Output:
    case NodeKind::InFront:
        return { QStringLiteral("picture") };
    case NodeKind::Tones:
        return { QStringLiteral("shade"), QStringLiteral("colour") };
    case NodeKind::Switch:
        return { QStringLiteral("1"), QStringLiteral("2"), QStringLiteral("3"), QStringLiteral("4") };
    default:
        return {};
    }
}

bool NodeGraph::hasOutput(NodeKind kind)
{
    return kind != NodeKind::Output && kind != NodeKind::Group;
}

QString NodeGraph::kindId(NodeKind kind)
{
    return QLatin1String(kKinds[int(kind)].id);
}

std::optional<NodeKind> NodeGraph::kindOf(const QString &id)
{
    for (int i = 0; i < int(std::size(kKinds)); ++i)
        if (id == QLatin1String(kKinds[i].id))
            return NodeKind(i);
    return std::nullopt;
}

QString NodeGraph::kindName(NodeKind kind)
{
    return QCoreApplication::translate("wp::Nodes", kKinds[int(kind)].name);
}

Node NodeGraph::make(NodeKind kind)
{
    Node n;
    n.kind = kind;
    QVariantMap &p = n.fx.params;
    switch (kind) {
    case NodeKind::Effect:
        n.fx = LayerEffect::create(LayerEffect::Type::Glow);
        break;
    case NodeKind::Blend:
        p = { { "mode", -1 }, { "strength", 100.0 } };
        break;
    case NodeKind::Matte:
        p = { { "from", 0 }, { "colour", QColor(Qt::white) }, { "tolerance", 20.0 },
            { "invert", false }, { "grow", 0.0 }, { "soften", 0.0 } };
        break;
    case NodeKind::Move:
        p = { { "x", 0.0 }, { "y", 0.0 }, { "turn", 0.0 }, { "size", 100.0 } };
        break;
    case NodeKind::Colour:
        p = { { "fill", 0 }, { "colour", QColor(255, 196, 120) }, { "colour2", QColor(60, 80, 160) },
            { "angle", 90.0 }, { "strength", 100.0 } };
        break;
    case NodeKind::Time:
        p = { { "mode", 0 }, { "shift", 0.0 }, { "hold", 1.0 } };
        break;
    case NodeKind::Switch:
        p = { { "which", 1.0 } };
        break;
    case NodeKind::Pass:
        // pass: picture, colour, shade, lines, depth (white far off), objects
        p = { { "pass", 0 }, { "near", 6.0 }, { "far", 40.0 }, { "objects", QString() } };
        break;
    case NodeKind::Tones:
        p = { { "steps", 3 }, { "dark", QColor(150, 150, 190) }, { "mid", QColor(214, 208, 222) },
            { "light", QColor(255, 255, 255) }, { "soft", 10.0 }, { "pattern", 0 }, { "dot", 9.0 } };
        break;
    case NodeKind::InFront:
        p = { { "distance", 5.0 }, { "object", QString() } };
        break;
    case NodeKind::Group:
        p = { { "shift", 0.0 } }; // Room made while it is open
        break;
    default:
        break;
    }
    return n;
}

int NodeGraph::add(Node n)
{
    n.id = nextId++;
    if (n.layer)
        known.insert(n.layer);
    nodes.push_back(std::move(n));
    return nodes.back().id;
}

bool NodeGraph::reaches(int from, int to) const
{
    QHash<int, QVector<int>> next;
    for (const NodeLink &l : links)
        next[l.from].push_back(l.to);
    QVector<int> open { from };
    QSet<int> seen;
    while (!open.isEmpty()) {
        const int id = open.takeLast();
        if (id == to)
            return true;
        if (seen.contains(id))
            continue;
        seen.insert(id);
        open += next.value(id);
    }
    return false;
}

bool NodeGraph::canLink(int from, int to, int input) const
{
    const Node *a = node(from), *b = node(to);
    return a && b && from != to && hasOutput(a->kind) && input >= 0 && input < inputCount(b->kind)
        && !reaches(to, from);
}

bool NodeGraph::link(int from, int to, int input)
{
    if (!canLink(from, to, input))
        return false;
    unlink(to, input);
    links.push_back({ from, to, input });
    return true;
}

void NodeGraph::unlink(int to, int input)
{
    links.removeIf([&](const NodeLink &l) { return l.to == to && l.input == input; });
}

void NodeGraph::remove(const QSet<int> &wanted)
{
    QSet<int> ids = wanted;
    for (int id : wanted)
        if (const Node *n = node(id)) {
            if (n->kind == NodeKind::Output && n->name.isEmpty())
                ids.remove(id); // There is always a picture
            else if (n->kind == NodeKind::Group)
                ids += members(id);
        }
    // What a removed node passed on: its first input, through others removed.
    std::function<int(int)> through = [&](int id) {
        if (!ids.contains(id))
            return id;
        const int s = source(id, 0);
        return s ? through(s) : 0;
    };
    QVector<NodeLink> kept;
    for (const NodeLink &l : links) {
        if (ids.contains(l.to))
            continue;
        const int from = through(l.from);
        if (from)
            kept.push_back({ from, l.to, l.input });
    }
    links = kept;
    nodes.removeIf([&](const Node &n) { return ids.contains(n.id); });
}

bool NodeGraph::insert(int id, const NodeLink &line)
{
    const Node *n = node(id);
    if (!n || !hasOutput(n->kind) || inputCount(n->kind) == 0 || !links.contains(line)
        || line.from == id || line.to == id)
        return false;
    for (const NodeLink &l : links)
        if (l.from == id || l.to == id)
            return false;
    unlink(line.to, line.input);
    link(line.from, id, 0);
    return link(id, line.to, line.input);
}

QVector<int> NodeGraph::copy(const NodeGraph &from, const QSet<int> &wanted, const QPointF &offset)
{
    QSet<int> ids = wanted;
    for (int id : wanted)
        if (const Node *n = from.node(id); n && n->kind == NodeKind::Group)
            ids += from.members(id);
    QHash<int, int> now;
    QVector<int> made;
    const QVector<Node> originals = from.nodes; // `from` may be this graph
    const QVector<NodeLink> lines = from.links;
    for (const Node &n : originals) {
        if (!ids.contains(n.id) || (n.kind == NodeKind::Output && n.name.isEmpty()))
            continue;
        Node c = n;
        c.pos += offset;
        now.insert(n.id, add(c));
        made.push_back(now.value(n.id));
    }
    for (int id : std::as_const(made)) {
        Node *n = node(id);
        if (n->group)
            n->group = now.value(n->group, node(n->group) ? n->group : 0);
    }
    for (const NodeLink &l : lines)
        if (now.contains(l.from) && now.contains(l.to))
            link(now.value(l.from), now.value(l.to), l.input);
    return made;
}

void NodeGraph::setOpen(int group, bool open)
{
    Node *g = node(group);
    if (!g || g->kind != NodeKind::Group || g->open == open)
        return;
    const QSet<int> inside = members(group);
    const QSizeF size(kWidth, kHeight);
    double shift = g->fx.params.value(QStringLiteral("shift")).toDouble();
    const double from = g->pos.x() + 1;
    if (open) {
        QRectF all;
        for (int id : inside)
            all |= QRectF(node(id)->pos, size);
        const bool covers = std::any_of(nodes.begin(), nodes.end(), [&](const Node &n) {
            return n.id != group && !inside.contains(n.id) && n.pos.x() >= from
                && QRectF(n.pos, size).intersects(all);
        });
        shift = covers ? std::max(0.0, all.right() - g->pos.x() - kWidth) + 40 : 0;
    }
    if (shift != 0)
        for (Node &n : nodes)
            if (n.id != group && !inside.contains(n.id) && n.pos.x() >= from)
                n.pos.rx() += open ? shift : -shift;
    g->fx.params[QStringLiteral("shift")] = open ? shift : 0.0;
    g->open = open;
}

QSet<int> NodeGraph::members(int group) const
{
    QSet<int> out;
    QVector<int> open { group };
    while (!open.isEmpty()) {
        const int g = open.takeLast();
        for (const Node &n : nodes)
            if (n.group == g && !out.contains(n.id) && n.id != group) {
                out.insert(n.id);
                open.push_back(n.id);
            }
    }
    return out;
}

void NodeGraph::tidy()
{
    QHash<int, QVector<NodeLink>> into;
    QSet<int> feeds;
    for (const NodeLink &l : links) {
        into[l.to].push_back(l);
        feeds.insert(l.from);
    }
    for (auto &list : into)
        std::sort(list.begin(), list.end(),
            [](const NodeLink &a, const NodeLink &b) { return a.input < b.input; });
    // The ends of the graph, the picture first.
    QVector<int> ends;
    if (const Node *o = mainOutput())
        ends.push_back(o->id);
    for (const Node &n : nodes)
        if (!feeds.contains(n.id) && n.kind != NodeKind::Group && !ends.contains(n.id))
            ends.push_back(n.id);
    // How far left of an end each node has to stand.
    QHash<int, int> depth;
    QVector<int> open = ends;
    for (int e : std::as_const(ends))
        depth.insert(e, 0);
    while (!open.isEmpty()) {
        const int id = open.takeLast();
        for (const NodeLink &l : into.value(id))
            if (!depth.contains(l.from) || depth.value(l.from) < depth.value(id) + 1) {
                depth.insert(l.from, depth.value(id) + 1);
                open.push_back(l.from);
            }
    }
    // Rows: the first input goes on straight, the others drop below.
    QSet<int> placed;
    QHash<int, int> lowest; // Per column, the first free row
    int nextStart = 0;
    for (int end : std::as_const(ends)) {
        struct Wait {
            int id;
            int row;
        };
        QVector<Wait> stack { { end, nextStart } };
        int deepest = nextStart;
        while (!stack.isEmpty()) {
            const Wait w = stack.takeLast();
            if (placed.contains(w.id))
                continue;
            placed.insert(w.id);
            const int column = depth.value(w.id);
            const int row = std::max(w.row, lowest.value(column, 0));
            lowest.insert(column, row + 1);
            deepest = std::max(deepest, row);
            if (Node *n = node(w.id))
                n->pos = QPointF(-column * kColumn, row * kRow);
            const QVector<NodeLink> in = into.value(w.id);
            for (qsizetype i = in.size(); i-- > 0;)
                stack.push_back({ in[i].from, row + (in[i].input == 0 ? 0 : 1) });
        }
        nextStart = deepest + 2;
    }
}

NodeGraph NodeGraph::fromLayers(const Scene &scene)
{
    NodeGraph g;
    scene.forEachLayer([&g](Layer *l) { g.known.insert(l->uid); });
    int chain = 0;
    const auto &layers = scene.root->children;
    for (size_t i = layers.size(); i-- > 0;) {
        const Layer &l = *layers[i];
        if (l.selectionStore || (l.clipToBelow && l.clipBase()))
            continue; // Drawn with its base
        Node n = make(NodeKind::Layer);
        n.layer = l.uid;
        const int source = g.add(n);
        if (!chain) {
            chain = source;
            continue;
        }
        const int blend = g.add(make(NodeKind::Blend));
        g.link(chain, blend, 0);
        g.link(source, blend, 1);
        chain = blend;
    }
    const int out = g.add(make(NodeKind::Output));
    if (chain)
        g.link(chain, out, 0);
    g.tidy();
    return g;
}

} // namespace wp
