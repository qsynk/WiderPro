#include "app/NatureCommands.h"

#include "app/CommandRegistry.h"
#include "app/space/SpaceBeside.h"
#include "core/Document.h"
#include "core/Palette.h"
#include "core/Scene.h"
#include "render/Nature.h"

#include <QCoreApplication>
#include <QPainterPathStroker>

namespace wp {

namespace {

    QString trn(const char *text) { return QCoreApplication::translate("wp::Nature", text); }

    // The shapes of a frame as filled regions, in the order they are painted.
    QVector<FillRegion> regions(const GeneratorSettings &g, int frame, double fps, const QSize &camera)
    {
        const QVector<NatureShape> shapes = natureShapes(g, frame, fps, camera);
        const bool outline = g.params.value(QStringLiteral("outline")).toBool();
        QVector<FillRegion> out;
        const auto add = [&](const QPainterPath &path, QColor colour, double alpha) {
            FillRegion r;
            r.uid = newUid();
            r.path = path;
            colour.setAlphaF(std::clamp(alpha, 0.0, 1.0));
            r.color = freeColor(colour);
            out << r;
        };
        QPainterPathStroker stroker;
        stroker.setCapStyle(Qt::RoundCap);
        stroker.setJoinStyle(Qt::RoundJoin);
        const auto closed = [](const QPolygonF &points) {
            QPainterPath p;
            p.addPolygon(points);
            p.closeSubpath();
            p.setFillRule(Qt::WindingFill);
            return p;
        };
        for (int i = 0; i < shapes.size(); ++i) {
            const NatureShape &s = shapes[i];
            if (outline && s.outline && (i == 0 || !shapes[i - 1].outline || shapes[i - 1].tone != s.tone)) {
                stroker.setWidth(natureLineWidth(camera) * 2);
                for (int k = i; k < shapes.size() && shapes[k].outline && shapes[k].tone == s.tone; ++k)
                    add(stroker.createStroke(closed(shapes[k].points)), natureLine(g), 1);
            }
            if (s.width > 0) {
                QPainterPath line;
                line.addPolygon(s.points);
                stroker.setWidth(s.width);
                add(stroker.createStroke(line), natureColour(g, s.tone), s.alpha);
            } else {
                add(closed(s.points), natureColour(g, s.tone), s.alpha);
            }
        }
        return out;
    }

} // namespace

Uid addNature(Document &doc, const QString &id)
{
    if (natureKind(id) < 0)
        return 0;
    const GeneratorSettings g = natureSettings(id);
    doc.beginMacro(trn("Add Nature"));
    Layer *l = doc.addLayer(LayerType::Generator, doc.scene().uniqueLayerName(natureName(natureKind(id))));
    const Uid uid = l ? l->uid : 0;
    if (uid)
        doc.modifyLayer(uid, trn("Add Nature"), [&](Layer &x) { x.generator = g; });
    doc.endMacro();
    if (uid)
        doc.setCurrentLayer(uid);
    return uid;
}

void natureToDrawings(const AppContext &ctx, Uid layer, int from, int to, bool wait, const std::function<void(Uid)> &done)
{
    Document &doc = *ctx.doc;
    const Scene &scene = doc.scene();
    const Layer *source = scene.findLayer(layer);
    from = std::max(0, from);
    to = std::min(to, scene.frameCount - 1);
    if (!source || source->generator.type != GeneratorSettings::Type::Nature || to < from) {
        if (done)
            done(0);
        return;
    }
    const GeneratorSettings g = source->generator;
    const QSize camera(scene.width, scene.height);
    const double fps = scene.fps;
    const int step = std::clamp(g.params.value(QStringLiteral("step"), 2).toInt(), 1, 3);
    // The frames with a drawing of their own.
    auto frames = std::make_shared<QVector<int>>();
    for (int f = from; f <= to; ++f)
        if (f == from || f % step == 0)
            *frames << f;
    auto made = std::make_shared<std::vector<QVector<FillRegion>>>();
    const auto work = [g, fps, camera, frames, made] {
        for (int f : std::as_const(*frames))
            made->push_back(regions(g, f, fps, camera));
    };
    const auto put = [&doc, layer, from, to, frames, made, done](bool cancelled) {
        const Layer *source = doc.scene().findLayer(layer);
        if (cancelled || !source || made->size() != size_t(frames->size())) {
            if (done)
                done(0);
            return;
        }
        auto drawn = std::make_unique<Layer>(LayerType::Drawing,
            doc.scene().uniqueLayerName(trn("%1 Drawings").arg(source->name)));
        drawn->artMode.fill(ArtMode::Vector);
        drawn->transform = source->transform;
        drawn->blend = source->blend;
        drawn->exposure.fill(QString(), doc.scene().frameCount);
        for (int i = 0; i < frames->size(); ++i) {
            Drawing d;
            d.name = QString::number(i + 1);
            d.layer(ArtLayer::Colour).fills = (*made)[size_t(i)];
            drawn->drawings[d.name] = d;
            const int next = i + 1 < frames->size() ? frames->at(i + 1) : to + 1;
            for (int f = frames->at(i); f < next; ++f)
                drawn->exposure[f] = d.name;
        }
        const Layer *parent = source->parent;
        const Uid above = parent ? parent->uid : doc.rootLayer()->uid;
        int index = 0;
        if (parent)
            while (index < int(parent->children.size()) && parent->children[size_t(index)]->uid != layer)
                ++index;
        doc.beginMacro(trn("Turn into Drawings"));
        const Uid uid = doc.insertLayer(std::move(drawn), above, index, trn("Turn into Drawings"))->uid;
        doc.modifyLayer(layer, trn("Turn into Drawings"), [](Layer &x) { x.visible = false; });
        doc.endMacro();
        doc.setCurrentLayer(uid);
        if (done)
            done(uid);
    };
    if (wait) {
        work();
        put(false);
    } else {
        space::beside(ctx, trn("Turning into drawings"), work, put);
    }
}

namespace {

    bool anyDoc(const AppContext &c) { return c.doc != nullptr; }
    bool natureCurrent(const AppContext &c)
    {
        const Layer *l = c.doc ? c.doc->scene().findLayer(c.doc->currentLayerUid()) : nullptr;
        return l && l->type == LayerType::Generator && l->generator.type == GeneratorSettings::Type::Nature;
    }

} // namespace

} // namespace wp

#define WP_NATURE_CMD(ID, TEXT, ORDER)                                                                              \
    WP_REGISTER_COMMAND({ "nature." ID, QT_TRANSLATE_NOOP("wp::Commands", TEXT), "Insert/Nature", ORDER, {},        \
        [](const wp::AppContext &c) { wp::addNature(*c.doc, QStringLiteral(ID)); }, wp::anyDoc, {}, "nature/" ID })
WP_NATURE_CMD("drizzle", "Drizzle", 400)
WP_NATURE_CMD("rain", "Rain", 401)
WP_NATURE_CMD("storm", "Storm", 402)
WP_NATURE_CMD("rainground", "Rain on Ground", 403)
WP_NATURE_CMD("snow", "Snow", 404)
WP_NATURE_CMD("blizzard", "Blizzard", 405)
WP_NATURE_CMD("torch", "Torch", 406)
WP_NATURE_CMD("campfire", "Campfire", 407)
WP_NATURE_CMD("blaze", "Blaze", 408)
WP_NATURE_CMD("chimney", "Chimney Smoke", 409)
WP_NATURE_CMD("steam", "Steam", 410)
WP_NATURE_CMD("dust", "Dust Cloud", 411)
WP_NATURE_CMD("ripples", "Ripples", 412)
WP_NATURE_CMD("sea", "Sea", 413)
WP_NATURE_CMD("waterfall", "Waterfall", 414)
WP_NATURE_CMD("puddle", "Puddle in the Rain", 415)

WP_REGISTER_COMMAND({ "nature.draw", QT_TRANSLATE_NOOP("wp::Commands", "Turn into Drawings"), "Insert/Nature", 430, {},
    [](const wp::AppContext &c) {
        const wp::Scene &s = c.doc->scene();
        wp::natureToDrawings(c, c.doc->currentLayerUid(), 0, s.frameCount - 1, false);
    },
    wp::natureCurrent })
