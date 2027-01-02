#include "core/nodes/Looks.h"

#include "core/EffectCatalog.h"

#include <QCoreApplication>
#include <QHash>

#include <algorithm>

namespace wp::looks {

namespace {

    const char *const kNames[][2] = {
        { "softGlow", QT_TRANSLATE_NOOP("wp::Looks", "Soft glow") },
        { "window", QT_TRANSLATE_NOOP("wp::Looks", "Light from the window") },
        { "dusk", QT_TRANSLATE_NOOP("wp::Looks", "Dusk") },
        { "rain", QT_TRANSLATE_NOOP("wp::Looks", "Rain mood") },
        { "memory", QT_TRANSLATE_NOOP("wp::Looks", "Memory") },
        { "neon", QT_TRANSLATE_NOOP("wp::Looks", "Neon") },
        { "oldFilm", QT_TRANSLATE_NOOP("wp::Looks", "Old film") },
        { "focus", QT_TRANSLATE_NOOP("wp::Looks", "Focus change") },
    };

    // Writes a look as a line of nodes, each taking what the one before gives.
    class Builder {
    public:
        explicit Builder(const QString &name) { m_look.name = name; }

        // 0 stands for the incoming picture.
        int effect(const QString &id, int from, const QVariantMap &params = {})
        {
            Node n = NodeGraph::make(NodeKind::Effect);
            const EffectInfo *info = effectInfo(id);
            if (!info)
                return from;
            n.fx = LayerEffect::create(info->type);
            for (auto it = params.begin(); it != params.end(); ++it)
                n.fx.params[it.key()] = it.value();
            const int made = add(n);
            feed(from, made, 0);
            return made;
        }
        int effect(LayerEffect::Type type, int from, const QVariantMap &params = {})
        {
            const EffectInfo *info = effectInfo(type);
            return info ? effect(info->id, from, params) : from;
        }
        int colour(const QVariantMap &params)
        {
            Node n = NodeGraph::make(NodeKind::Colour);
            for (auto it = params.begin(); it != params.end(); ++it)
                n.fx.params[it.key()] = it.value();
            return add(n);
        }
        int blend(int below, int above, BlendMode mode, double strength = 100)
        {
            Node n = NodeGraph::make(NodeKind::Blend);
            n.fx.params[QStringLiteral("mode")] = int(mode);
            n.fx.params[QStringLiteral("strength")] = strength;
            const int made = add(n);
            feed(below, made, 0);
            feed(above, made, 1);
            return made;
        }
        Node *node(int id) { return m_look.graph.node(id); }
        Look done(int result)
        {
            m_look.result = result;
            m_look.graph.tidy();
            return m_look;
        }

    private:
        int add(const Node &n) { return m_look.graph.add(n); }
        void feed(int from, int to, int input)
        {
            if (from)
                m_look.graph.link(from, to, input);
            else
                m_look.inputs.push_back({ to, input });
        }
        Look m_look;
    };

} // namespace

QStringList builtinIds()
{
    QStringList out;
    for (const auto &n : kNames)
        out << QLatin1String(n[0]);
    return out;
}

QString builtinName(const QString &id)
{
    for (const auto &n : kNames)
        if (id == QLatin1String(n[0]))
            return QCoreApplication::translate("wp::Looks", n[1]);
    return {};
}

Look builtin(const QString &id, int frames)
{
    using Type = LayerEffect::Type;
    const QString name = builtinName(id);
    if (name.isEmpty())
        return {};
    Builder b(name);
    if (id == QLatin1String("softGlow")) {
        const int soft = b.effect(Type::Blur, 0, { { "radius", 18.0 } });
        return b.done(b.blend(0, soft, BlendMode::Screen, 45));
    }
    if (id == QLatin1String("window")) {
        // Warm from the upper left, cool shade to the lower right.
        const int light = b.colour({ { "fill", 1 }, { "colour", QColor(255, 180, 80, 255) },
            { "colour2", QColor(255, 180, 80, 0) }, { "angle", 35.0 } });
        const int lit = b.blend(0, light, BlendMode::Overlay, 80);
        const int glare = b.colour({ { "fill", 2 }, { "colour", QColor(255, 235, 200, 0) },
            { "colour2", QColor(60, 60, 120, 210) } });
        return b.done(b.blend(lit, glare, BlendMode::Multiply, 55));
    }
    if (id == QLatin1String("dusk")) {
        const int darker = b.effect(Type::ColorAdjust, 0, { { "brightness", -8.0 }, { "saturation", 10.0 } });
        const int sky = b.colour({ { "fill", 1 }, { "colour", QColor(70, 60, 150) },
            { "colour2", QColor(255, 140, 70) }, { "angle", 90.0 } });
        return b.done(b.blend(darker, sky, BlendMode::SoftLight, 90));
    }
    if (id == QLatin1String("rain")) {
        const int grey = b.effect(Type::ColorAdjust, 0, { { "saturation", -45.0 }, { "contrast", -12.0 }, { "brightness", -6.0 } });
        const int wash = b.colour({ { "colour", QColor(110, 135, 170) } });
        const int cool = b.blend(grey, wash, BlendMode::Multiply, 45);
        return b.done(b.effect(Type::Vignette, cool, { { "amount", 0.45 }, { "color", QColor(20, 30, 50) } }));
    }
    if (id == QLatin1String("memory")) {
        const int pale = b.effect(Type::ColorAdjust, 0, { { "saturation", -50.0 }, { "brightness", 6.0 }, { "contrast", -10.0 } });
        const int soft = b.effect(Type::Diffusion, pale, { { "radius", 22.0 }, { "intensity", 0.7 } });
        const int warm = b.colour({ { "colour", QColor(255, 225, 190) } });
        const int tinted = b.blend(soft, warm, BlendMode::Multiply, 35);
        return b.done(b.effect(Type::Vignette, tinted, { { "amount", 0.6 }, { "softness", 0.8 }, { "color", QColor(255, 250, 240) } }));
    }
    if (id == QLatin1String("neon")) {
        const int strong = b.effect(Type::ColorAdjust, 0, { { "saturation", 50.0 }, { "contrast", 8.0 }, { "brightness", -30.0 } });
        const int shine = b.effect(Type::Bloom, strong, { { "threshold", 0.45 }, { "radius", 28.0 }, { "intensity", 0.9 }, { "color", QColor(255, 255, 255) } });
        return b.done(b.effect(Type::ChromaticAberration, shine, { { "amount", 2.5 } }));
    }
    if (id == QLatin1String("oldFilm")) {
        const int sepia = b.effect(Type::ColorAdjust, 0, { { "saturation", -100.0 }, { "contrast", 8.0 } });
        const int paint = b.colour({ { "colour", QColor(205, 170, 115) } });
        const int toned = b.blend(sepia, paint, BlendMode::Multiply, 70);
        const int grain = b.effect(Type::FilmGrain, toned, { { "amount", 0.11 }, { "size", 1.3 }, { "animated", true } });
        return b.done(b.effect(Type::Vignette, grain, { { "amount", 0.55 } }));
    }
    if (id == QLatin1String("focus")) {
        // Out of focus at first, sharp after a third of the shot.
        const int blur = b.effect(Type::Blur, 0, { { "radius", 0.0 } });
        if (Node *n = b.node(blur)) {
            n->fx.tracks[QStringLiteral("radius")].setKey(0, 18);
            n->fx.tracks[QStringLiteral("radius")].setKey(std::max(1, frames / 3), 0);
        }
        return b.done(blur);
    }
    return {};
}

Look from(const NodeGraph &graph, const QSet<int> &wanted, const QString &name)
{
    QSet<int> chosen = wanted;
    for (int id : wanted)
        if (const Node *n = graph.node(id); n && n->kind == NodeKind::Group)
            chosen += graph.members(id);
    QSet<int> kept;
    for (int id : std::as_const(chosen))
        if (const Node *n = graph.node(id);
            n && n->kind != NodeKind::Layer && n->kind != NodeKind::Output && n->kind != NodeKind::Rest)
            kept.insert(id);
    Look look;
    look.name = name;
    // A single group: what is in it, not the group itself.
    const Node *lone = wanted.size() == 1 ? graph.node(*wanted.begin()) : nullptr;
    if (lone && lone->kind == NodeKind::Group)
        kept.remove(lone->id);
    for (const Node &n : graph.nodes)
        if (kept.contains(n.id)) {
            Node c = n;
            if (!kept.contains(c.group))
                c.group = 0;
            look.graph.nodes.push_back(c);
            look.graph.nextId = std::max(look.graph.nextId, c.id + 1);
        }
    QSet<int> used;
    for (const NodeLink &l : graph.links) {
        if (!kept.contains(l.to))
            continue;
        if (kept.contains(l.from)) {
            look.graph.links.push_back(l);
            used.insert(l.from);
        } else {
            // From outside: this is where the picture comes in. Masks stay open.
            const Node *n = graph.node(l.to);
            if (NodeGraph::inputNames(n->kind).value(l.input) != QLatin1String("mask"))
                look.inputs.push_back({ l.to, l.input });
        }
    }
    // The result leads out of the chosen nodes, or leads nowhere.
    for (const Node &n : std::as_const(look.graph.nodes)) {
        if (!NodeGraph::hasOutput(n.kind))
            continue;
        const bool leads = std::any_of(graph.links.begin(), graph.links.end(),
            [&](const NodeLink &l) { return l.from == n.id && !kept.contains(l.to); });
        if (leads || (!used.contains(n.id) && !look.result))
            look.result = n.id;
        if (leads)
            break;
    }
    return look;
}

int apply(NodeGraph &graph, const Look &look)
{
    const Node *out = graph.mainOutput();
    if (!out || look.isEmpty())
        return 0;
    const int output = out->id;
    const QPointF at = out->pos;
    const int before = graph.source(output, 0);

    Node group = NodeGraph::make(NodeKind::Group);
    group.name = look.name;
    group.pos = at;
    const int gathered = graph.add(group);
    // Its first column where the group stands, its result on the chain's row.
    double left = 0, row = 0;
    for (const Node &n : look.graph.nodes) {
        left = &n == &look.graph.nodes.first() ? n.pos.x() : std::min(left, n.pos.x());
        if (n.id == look.result)
            row = n.pos.y();
    }
    QHash<int, int> now;
    for (const Node &n : look.graph.nodes) {
        Node c = n;
        c.pos += at - QPointF(left, row);
        now.insert(n.id, graph.add(c));
    }
    for (const Node &n : look.graph.nodes) {
        Node *made = graph.node(now.value(n.id));
        made->group = n.group && now.contains(n.group) ? now.value(n.group) : gathered;
    }
    for (const NodeLink &l : look.graph.links)
        graph.link(now.value(l.from), now.value(l.to), l.input);
    if (before)
        for (const auto &[node, input] : look.inputs)
            graph.link(before, now.value(node), input);
    graph.link(now.value(look.result), output, 0);
    graph.node(output)->pos.rx() += NodeGraph::kWidth + 52;
    return gathered;
}

} // namespace wp::looks
