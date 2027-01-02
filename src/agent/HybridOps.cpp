#include "agent/HybridOps.h"

#include "agent/Ids.h"
#include "agent/Mcp.h"
#include "agent/SpaceOps.h"
#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "core/EffectCatalog.h"
#include "core/Scene.h"
#include "core/nodes/NodeGraph.h"
#include "panels/PanelRegistry.h"

#include <QCoreApplication>

namespace wp::agent {

namespace {

    QString trh(const char *text) { return QCoreApplication::translate("wp::Hybrid", text); }

    struct Mood {
        const char *id;
        QRgb sky, horizon;
        QRgb dark, mid; // Tones, multiplied over the colours
        const char *sun; // Settings of the scene's sun
        QRgb rim; // The light on the drawn character
        double haze; // Percent of the sky colour far off
        double lamps; // Percent of the finished 3D picture laid on, for lamps
        double soft; // Edge of the tones
        int pattern;
        double glow;
        QRgb grade; // Multiplied over set and character; 0: none
    };
    const Mood kMoods[] = {
        { "day", 0xff6fb0ee, 0xffe2f1ff, 0xffa6b0d8, 0xffdcdaea, "az=-35 el=48 color=#fff3dc strength=1", 0xffffe9bc,
            35, 0, 10, 0, 0.15, 0 },
        { "evening", 0xff4a4a90, 0xffffaa68, 0xff9a6a98, 0xffeaa890, "az=-65 el=18 color=#ffb070 strength=1",
            0xffffb060, 45, 0, 10, 0, 0.3, 0xffffd8c8 },
        { "night", 0xff0b1230, 0xff324478, 0xff505a98, 0xff7884bc, "az=40 el=38 color=#93aaff strength=0.7",
            0xff9db8ff, 40, 35, 8, 0, 0.3, 0xff8a94d0 },
        { "comic", 0xffffffff, 0xffffe9a8, 0xff8a8a96, 0xffc6c6cc, "az=-40 el=45 color=#ffffff strength=1",
            0xffffffff, 0, 0, 0, 1, 0.0, 0 },
    };

    const Layer *find(const Layer &parent, const std::function<bool(const Layer &)> &wanted)
    {
        for (const auto &child : parent.children) {
            if (wanted(*child))
                return child.get();
            if (const Layer *in = find(*child, wanted))
                return in;
        }
        return nullptr;
    }

    bool isSet(const Layer &l)
    {
        return l.type == LayerType::Generator && l.generator.type == GeneratorSettings::Type::Space3D;
    }

    // A line of nodes: each helper gives the number of what it made.
    struct Build {
        NodeGraph &g;
        int add(NodeKind kind, const QString &name, const QVariantMap &set = {}, Uid layer = 0)
        {
            Node n = NodeGraph::make(kind);
            n.name = name;
            n.layer = layer;
            for (auto it = set.cbegin(); it != set.cend(); ++it)
                n.fx.params.insert(it.key(), it.value());
            return g.add(n);
        }
        int effect(LayerEffect::Type type, int from, const QVariantMap &set)
        {
            Node n = NodeGraph::make(NodeKind::Effect);
            n.fx = LayerEffect::create(type);
            for (auto it = set.cbegin(); it != set.cend(); ++it)
                n.fx.params.insert(it.key(), it.value());
            const int id = g.add(n);
            g.link(from, id, 0);
            return id;
        }
        int blend(int below, int above, const QString &name = {}, int mode = -1, double strength = 100, int mask = 0)
        {
            const int id = add(NodeKind::Blend, name, { { "mode", mode }, { "strength", strength } });
            g.link(below, id, 0);
            g.link(above, id, 1);
            if (mask)
                g.link(mask, id, 2);
            return id;
        }
    };

    NodeGraph graphOf(const Mood &mood, Uid set, Uid character, Uid effects)
    {
        NodeGraph g;
        Build b { g };
        const auto colour = [](QRgb c) { return QColor::fromRgb(c); };
        const auto pass = [&](const char *name, int which) {
            return b.add(NodeKind::Pass, trh(name), { { "pass", which } }, set);
        };
        const int sky = b.add(NodeKind::Colour, trh("Sky"),
            { { "fill", 1 }, { "colour", colour(mood.sky) }, { "colour2", colour(mood.horizon) }, { "angle", 90.0 } });
        const int flat = pass(QT_TRANSLATE_NOOP("wp::Hybrid", "Set colours"), 1);
        const int shade = pass(QT_TRANSLATE_NOOP("wp::Hybrid", "Set shade"), 2);
        const int tones = b.add(NodeKind::Tones, trh("Tones"),
            { { "dark", colour(mood.dark) }, { "mid", colour(mood.mid) }, { "soft", mood.soft }, { "pattern", mood.pattern } });
        g.link(shade, tones, 0);
        g.link(flat, tones, 1);
        int top = b.blend(sky, tones);
        if (mood.lamps > 0)
            top = b.blend(top, pass(QT_TRANSLATE_NOOP("wp::Hybrid", "Lamps"), 0), {}, int(BlendMode::Lighten), mood.lamps);
        top = b.blend(top, pass(QT_TRANSLATE_NOOP("wp::Hybrid", "Lines"), 3));
        if (mood.haze > 0) {
            const int far = b.add(NodeKind::Pass, trh("Distance"), { { "pass", 4 }, { "near", 6.0 }, { "far", 40.0 } }, set);
            const int haze = b.add(NodeKind::Colour, trh("Haze"), { { "fill", 0 }, { "colour", colour(mood.horizon) } });
            top = b.blend(top, haze, {}, -1, mood.haze, far);
        }
        // The drawn character: a little of the scene's light round its edge, and
        // a flat shadow. "In front" hides it behind what is nearer than its
        // distance, or behind a named object.
        const int drawn = b.add(NodeKind::Layer, {}, {}, character);
        const int front = b.add(NodeKind::InFront, trh("In front"), { { "distance", 0.0 } }, set);
        g.link(drawn, front, 0);
        const int tinted = b.effect(LayerEffect::Type::Tint, front, { { "color", colour(mood.horizon) }, { "amount", 0.08 } });
        // Drawn behind the character and moved a little towards the light.
        QColor rim = colour(mood.rim);
        const int lit = b.effect(LayerEffect::Type::DropShadow, tinted,
            { { "offsetX", -4.0 }, { "offsetY", -3.0 }, { "radius", 2.0 }, { "color", rim } });
        const int shadowed = b.effect(LayerEffect::Type::DropShadow, lit,
            { { "offsetX", 26.0 }, { "offsetY", 10.0 }, { "radius", 3.0 }, { "color", QColor(10, 10, 30, 90) } });
        top = b.blend(top, shadowed, QStringLiteral("Character"));
        if (mood.grade) {
            const int grade = b.add(NodeKind::Colour, trh("Colour mood"), { { "fill", 0 }, { "colour", colour(mood.grade) } });
            top = b.blend(top, grade, {}, int(BlendMode::Multiply));
        }
        top = b.blend(top, b.add(NodeKind::Layer, {}, {}, effects), QStringLiteral("Effects"));
        if (mood.glow > 0)
            top = b.effect(LayerEffect::Type::Bloom, top,
                { { "threshold", 0.85 }, { "radius", 24.0 }, { "intensity", mood.glow }, { "color", colour(mood.rim) } });
        top = b.effect(LayerEffect::Type::Vignette, top,
            { { "amount", mood.pattern ? 0.0 : 0.3 }, { "color", colour(mood.sky).darker(220) } });
        const int out = b.add(NodeKind::Output, {});
        g.link(top, out, 0);
        g.tidy();
        return g;
    }

    Reply make(const AppContext &ctx, const Mood &mood, int frame)
    {
        Document &doc = *ctx.doc;
        const Scene &scene = doc.scene();
        if (scene.symbol)
            return { QStringLiteral("a hybrid scene belongs to a shot, not to a symbol"), true };
        doc.beginMacro(trh("Hybrid Scene"));
        const auto space = [&](const QString &line) { return spaceOperation(ctx, line, frame); };
        Reply failed;
        if (!find(*doc.rootLayer(), isSet)) {
            failed = space(QStringLiteral("3d add street"));
            if (!failed.error)
                failed = space(QStringLiteral("3d cam eye=0,1.7,8 target=0,1.6,0 lens=35"));
        }
        if (!failed.error)
            failed = space(QStringLiteral("3d lt 2 %1").arg(QLatin1String(mood.sun)));
        if (!failed.error)
            failed = space(QStringLiteral("3d env ground=1 sky=0 rim=0"));
        const Layer *set = find(*doc.rootLayer(), isSet);
        if (failed.error || !set) {
            doc.endMacro();
            doc.undoStack()->undo();
            return { failed.text.isEmpty() ? QStringLiteral("the 3D layer could not be made") : failed.text, true };
        }
        const Uid setUid = set->uid;
        const auto drawing = [&](const QString &name) -> Uid {
            if (const Layer *l = find(*doc.rootLayer(), [&](const Layer &x) { return x.isDrawingLayer() && x.name == name; }))
                return l->uid;
            Layer *l = doc.addLayer(LayerType::Drawing, name, doc.rootLayer()->uid, 0);
            if (!l)
                return 0;
            const Uid uid = l->uid;
            const int frames = doc.scene().frameCount;
            doc.modifyLayer(uid, trh("Hybrid Scene"), [frames](Layer &x) {
                x.artMode.fill(ArtMode::Vector);
                // One drawing that stands for the whole shot, until more are made.
                Drawing d;
                d.name = QStringLiteral("1");
                x.drawings = { { d.name, d } };
                x.exposure.fill(d.name, frames);
            });
            return uid;
        };
        const Uid character = drawing(trh("Character"));
        const Uid effects = drawing(trh("Effects"));
        const NodeGraph graph = graphOf(mood, setUid, character, effects);
        doc.modifyNodes(trh("Hybrid Scene"), [&](NodeGraph &g) { g = graph; });
        doc.endMacro();
        doc.setCurrentLayer(character);
        return { QStringLiteral("ok %1 character %2 effects %3 set. nodes in wp_get nodes")
                     .arg(ids::layer(doc, character), ids::layer(doc, effects), ids::layer(doc, setUid)),
            false };
    }

} // namespace

bool isHybridOperation(const QString &verb) { return verb == QLatin1String("hybrid"); }

Reply hybridOperation(const AppContext &ctx, const QString &line, int frame)
{
    const QString mood = line.simplified().section(QLatin1Char(' '), 1);
    for (const Mood &m : kMoods)
        if (mood == QLatin1String(m.id) || (mood.isEmpty() && &m == kMoods))
            return make(ctx, m, frame);
    return { QStringLiteral("hybrid day|evening|night|comic"), true };
}

void hybridTake(const AppContext &ctx, Uid layer, bool behind)
{
    const NodeGraph &now = ctx.doc->scene().nodes;
    const QString wanted = behind ? QStringLiteral("Character") : QStringLiteral("Effects");
    int at = 0;
    for (const Node &n : now.nodes)
        if (n.kind == NodeKind::Blend && n.name == wanted)
            at = n.id;
    if (!at || !layer)
        return;
    ctx.doc->modifyNodes(trh("Add to Hybrid Scene"), [&](NodeGraph &g) {
        Build b { g };
        const int drawn = b.add(NodeKind::Layer, {}, {}, layer);
        // Behind: under what the character is laid on. In front: over the effects.
        const int below = behind ? g.source(at, 0) : at;
        const QVector<NodeLink> links = g.links;
        const int over = b.blend(below, drawn);
        for (const NodeLink &l : links)
            if (l.from == below && (!behind || (l.to == at && l.input == 0)))
                g.link(over, l.to, l.input);
        g.tidy();
    });
}

} // namespace wp::agent

namespace {

void insertHybrid(const wp::AppContext &c)
{
    wp::agent::hybridOperation(c, QStringLiteral("hybrid day"), c.doc->currentFrame());
}

} // namespace

WP_REGISTER_COMMAND({ "insert.hybridScene", QT_TRANSLATE_NOOP("wp::Commands", "Hybrid Scene"), "Insert/3D", 400, {},
    insertHybrid, [](const wp::AppContext &c) { return c.doc != nullptr && !c.doc->scene().symbol; }, {}, "space/cube" })
