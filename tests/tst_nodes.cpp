// Compositing with nodes (docs/NODES.md).
#include "TestSupport.h"

#include "canvas/CanvasView.h"
#include "canvas/LayerRunCache.h"

#include "core/Document.h"
#include "comic/Tone.h"
#include "core/Symbols.h"
#include "core/rig/Rig.h"
#include "panels/nodes/NodeEditor.h"
#include "io/NodeJson.h"
#include "io/ProjectIO.h"
#include "io/export/ExportWriters.h"
#include "render/Renderer.h"
#include "render/nodes/NodeRender.h"

#include <QElapsedTimer>
#include <QLineEdit>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>

#include <cmath>

using namespace wp;

namespace {

ArtContent &lines(Drawing &d)
{
    return d.layer(ArtLayer::Line);
}

// A layer of round, soft-edged shapes: antialiasing is where two ways of
// putting a picture together would differ first.
Layer *shapes(Document &doc, const QString &name, const QColor &colour, QPointF at,
    double radius = 260, Uid parent = 0)
{
    Layer *l = doc.addLayer(LayerType::Drawing, name, parent, 0);
    l->artMode.fill(ArtMode::Vector);
    Drawing d;
    d.name = QStringLiteral("1");
    FillRegion fill;
    fill.uid = newUid();
    fill.path.addEllipse(at, radius, radius * 0.7);
    fill.color = freeColor(colour);
    lines(d).fills << fill;
    FillRegion second;
    second.uid = newUid();
    second.path.addEllipse(at + QPointF(radius * 0.6, radius * 0.4), radius * 0.5, radius * 0.5);
    QColor half = colour.lighter(130);
    half.setAlpha(120);
    second.color = freeColor(half);
    lines(d).fills << second;
    l->drawings[d.name] = d;
    l->exposure.fill(d.name, doc.scene().frameCount);
    return l;
}

void set(Document &doc, Uid uid, const std::function<void(Layer &)> &fn)
{
    doc.modifyLayer(uid, QStringLiteral("Change"), fn);
}

LayerEffect effect(LayerEffect::Type type, const QVariantMap &params = {})
{
    LayerEffect e = LayerEffect::create(type);
    for (auto it = params.begin(); it != params.end(); ++it)
        e.params[it.key()] = it.value();
    return e;
}

std::unique_ptr<Document> empty()
{
    auto doc = std::make_unique<Document>();
    doc->removeLayer(doc->scene().layersInOrder().first()->uid);
    doc->setSceneSettings(640, 360, 24, 12, QColor(236, 232, 220));
    return doc;
}

// One scene for each thing the layer stack can do.
std::unique_ptr<Document> scene(const QString &what)
{
    auto doc = empty();
    Layer *back = shapes(*doc, "Back", QColor(70, 120, 180), { -60, -20 });
    Layer *mid = shapes(*doc, "Mid", QColor(220, 150, 60), { 20, 30 }, 190);
    Layer *front = shapes(*doc, "Front", QColor(90, 170, 90), { 80, -30 }, 130);
    if (what == "opacity") {
        set(*doc, mid->uid, [](Layer &l) { l.transform.channel(Channel::Opacity).setBaseValue(55); });
        set(*doc, front->uid, [](Layer &l) { l.visible = false; });
    } else if (what.startsWith("blend")) {
        const int mode = what.mid(5).toInt();
        set(*doc, mid->uid, [mode](Layer &l) { l.blend = BlendMode(mode); });
        set(*doc, front->uid, [mode](Layer &l) {
            l.blend = BlendMode(mode);
            l.transform.channel(Channel::Opacity).setBaseValue(70);
        });
        if (mode == int(BlendMode::PassThrough)) {
            set(*doc, mid->uid, [](Layer &l) { l.blend = BlendMode::Normal; });
        }
    } else if (what == "mask") {
        set(*doc, mid->uid, [](Layer &l) {
            LayerMask m;
            m.art.bitmap.setImage(QImage(200, 120, QImage::Format_ARGB32_Premultiplied));
            m.art.bitmap.edit().fill(QColor(0, 0, 0, 180));
            m.art.bitmap.origin = QPointF(-80, -40);
            l.mask = m;
        });
    } else if (what == "clip") {
        set(*doc, mid->uid, [](Layer &l) { l.clipToBelow = true; });
        set(*doc, front->uid, [](Layer &l) {
            l.clipToBelow = true;
            l.blend = BlendMode::Multiply;
        });
        set(*doc, back->uid, [](Layer &l) {
            l.transform.channel(Channel::Opacity).setBaseValue(80);
            l.blend = BlendMode::Screen;
        });
    } else if (what == "adjust" || what == "adjustAbove") {
        Layer *a = doc->addLayer(LayerType::Adjustment, "Look", 0, what == "adjust" ? 0 : 1);
        set(*doc, a->uid, [](Layer &l) {
            l.effects = { effect(LayerEffect::Type::ColorAdjust, { { "hue", 90 } }),
                effect(LayerEffect::Type::Blur, { { "radius", 4 } }) };
            l.transform.channel(Channel::Opacity).setBaseValue(75);
        });
        if (what == "adjustAbove")
            set(*doc, front->uid, [](Layer &l) { l.blend = BlendMode::Screen; });
    } else if (what.startsWith("folder")) {
        Layer *folder = doc->addLayer(LayerType::Group, "Folder", 0, 1);
        const Uid f = folder->uid;
        doc->moveLayer(mid->uid, f, 0);
        Layer *inside = shapes(*doc, "Inside", QColor(190, 60, 120), { -90, 60 }, 110, f);
        set(*doc, inside->uid, [](Layer &l) { l.blend = BlendMode::Multiply; });
        set(*doc, f, [&what](Layer &l) {
            if (what == "folderNormal")
                l.blend = BlendMode::Normal;
            if (what == "folderScreen")
                l.blend = BlendMode::Screen;
            if (what == "folderFaded")
                l.transform.channel(Channel::Opacity).setBaseValue(60);
            if (what == "folderEffects")
                l.effects = { effect(LayerEffect::Type::Glow) };
        });
        if (what == "folderAdjust") {
            Layer *a = doc->addLayer(LayerType::Adjustment, "Inner look", f, 0);
            set(*doc, a->uid,
                [](Layer &l) { l.effects = { effect(LayerEffect::Type::InvertColours) }; });
        }
    } else if (what == "effects") {
        set(*doc, mid->uid, [](Layer &l) {
            l.effects = { effect(LayerEffect::Type::Glow), effect(LayerEffect::Type::DropShadow) };
        });
        set(*doc, front->uid, [](Layer &l) {
            l.effects = { effect(LayerEffect::Type::Blur, { { "radius", 6 } }) };
            l.blend = BlendMode::Add;
        });
    } else if (what == "camera") {
        doc->modifyCamera("Camera", [](LayerTransform &t) {
            t.channel(Channel::ScaleX).setBaseValue(1.3);
            t.channel(Channel::ScaleY).setBaseValue(1.3);
            t.channel(Channel::Rotation).setBaseValue(7);
            t.channel(Channel::PosX).setBaseValue(35);
        });
        set(*doc, back->uid, [](Layer &l) { l.transform.channel(Channel::PosZ).setBaseValue(400); });
    } else if (what == "generator") {
        Layer *g = doc->addLayer(LayerType::Generator, "Para", 0, 0);
        set(*doc, g->uid, [](Layer &l) {
            l.generator = GeneratorSettings::create(GeneratorSettings::Type::Gradient);
            l.blend = BlendMode::Multiply;
        });
    } else if (what == "symbols") {
        doc->setCurrentLayer(front->uid);
        Layer *instance = symbols::make(*doc, { front->uid }, "Leaf");
        const Uid symbol = instance->instance.symbol;
        const QPointF there(-150, -40);
        symbols::place(*doc, symbol, &there);
    }
    return doc;
}

// The layers' picture, then the same shot with the graph made from them.
bool sameAsLayers(Document &doc, int frame, double scale, bool transparent, int *worst = nullptr)
{
    const QImage layers = Renderer::renderFrame(doc.scene(), frame, scale, transparent);
    doc.scene().nodes = NodeGraph::fromLayers(doc.scene());
    const QImage graph = Renderer::renderFrame(doc.scene(), frame, scale, transparent);
    doc.scene().nodes = {};
    if (worst) {
        *worst = 0;
        for (int y = 0; y < layers.height(); ++y)
            for (int x = 0; x < layers.width(); ++x) {
                const QRgb a = layers.pixel(x, y), b = graph.pixel(x, y);
                *worst = std::max({ *worst, std::abs(qRed(a) - qRed(b)), std::abs(qGreen(a) - qGreen(b)),
                    std::abs(qBlue(a) - qBlue(b)), std::abs(qAlpha(a) - qAlpha(b)) });
            }
    }
    return layers == graph;
}

} // namespace

class TestNodes : public QObject {
    Q_OBJECT

private slots:
    void samePictureAsTheLayers_data()
    {
        QTest::addColumn<QString>("what");
        for (const char *name : { "plain", "opacity", "mask", "clip", "adjust", "adjustAbove",
                 "folderPass", "folderNormal", "folderScreen", "folderFaded", "folderEffects",
                 "folderAdjust", "effects", "camera", "generator", "symbols" })
            QTest::newRow(name) << QString::fromLatin1(name);
        for (int mode = 0; mode <= int(BlendMode::PassThrough); ++mode)
            QTest::newRow(qPrintable(blendModeName(BlendMode(mode))))
                << QStringLiteral("blend%1").arg(mode);
    }
    void samePictureAsTheLayers()
    {
        QFETCH(QString, what);
        auto doc = scene(what);
        int worst = 0;
        const bool same = sameAsLayers(*doc, 0, 1.0, false, &worst);
        QVERIFY2(same, qPrintable(QStringLiteral("differs by %1 levels").arg(worst)));
        QVERIFY(sameAsLayers(*doc, 0, 0.5, true));
        // Not trivially so: there is something in the picture.
        const QImage img = Renderer::renderFrame(doc->scene(), 0, 0.25);
        QVERIFY(img.pixel(80, 45) != doc->scene().backgroundColor.rgb());
    }

    void sameOnTheCanvasWithPasteboard()
    {
        auto doc = scene("blend" + QString::number(int(BlendMode::Screen)));
        const auto paint = [&doc]() {
            QImage img(900, 600, QImage::Format_ARGB32_Premultiplied);
            img.fill(QColor(60, 60, 64));
            QPainter p(&img);
            p.setRenderHint(QPainter::Antialiasing);
            p.setTransform(QTransform::fromScale(1.4, 1.4) * QTransform::fromTranslate(450, 300));
            p.fillRect(doc->scene().cameraRect(), doc->scene().backgroundColor);
            Renderer::drawLayer(p, doc->scene(), *doc->scene().root, 0, {});
            return img;
        };
        const QImage layers = paint();
        doc->modifyNodes("Nodes", [&](NodeGraph &g) { g = NodeGraph::fromLayers(doc->scene()); });
        QCOMPARE(paint(), layers);
    }

    void theGraphIsWhatIsDrawn()
    {
        auto doc = scene("plain");
        const QImage layers = Renderer::renderFrame(doc->scene(), 0, 0.25);
        int eyes = 0, out = 0;
        doc->modifyNodes("Nodes", [&](NodeGraph &g) {
            g = NodeGraph::fromLayers(doc->scene());
            out = g.mainOutput()->id;
            // Turn the whole picture round, between the layers and the output.
            Node move = NodeGraph::make(NodeKind::Move);
            move.fx.params["turn"] = 180.0;
            eyes = g.add(move);
            QVERIFY(g.insert(eyes, { g.source(out, 0), out, 0 }));
        });
        const QImage turned = Renderer::renderFrame(doc->scene(), 0, 0.25);
        QVERIFY(turned != layers);
        // The corner that was empty paper has the big shape's mirror image.
        doc->modifyNodes("Off", [&](NodeGraph &g) { g.node(eyes)->off = true; });
        QCOMPARE(Renderer::renderFrame(doc->scene(), 0, 0.25), layers);
        // A layer whose node is deleted stays away; it is not "new".
        doc->modifyNodes("Delete", [&](NodeGraph &g) {
            QSet<int> all;
            for (const Node &n : g.nodes)
                if (n.kind != NodeKind::Output)
                    all.insert(n.id);
            g.remove(all);
        });
        const QImage none = Renderer::renderFrame(doc->scene(), 0, 0.25);
        QCOMPARE(none.pixelColor(80, 45), doc->scene().backgroundColor);
    }

    void effectOnOnePartAndMatteAsMask()
    {
        auto doc = empty();
        Layer *face = shapes(*doc, "Face", QColor(200, 150, 120), { -120, 0 }, 100);
        Layer *eyes = shapes(*doc, "Eyes", QColor(40, 200, 255), { 150, 0 }, 30);
        doc->modifyNodes("Nodes", [&](NodeGraph &g) {
            g = NodeGraph::fromLayers(doc->scene());
            const int out = g.mainOutput()->id;
            Node source = NodeGraph::make(NodeKind::Layer);
            source.layer = eyes->uid;
            const int only = g.add(source);
            Node glow = NodeGraph::make(NodeKind::Effect);
            glow.fx.params["radius"] = 30.0;
            const int lit = g.add(glow);
            const int over = g.add(NodeGraph::make(NodeKind::Blend));
            g.node(over)->fx.params["mode"] = int(BlendMode::Screen);
            g.link(only, lit, 0);
            g.link(g.source(out, 0), over, 0);
            g.link(lit, over, 1);
            g.link(over, out, 0);
        });
        const QImage glowing = Renderer::renderFrame(doc->scene(), 0, 1.0);
        const NodeGraph with = doc->scene().nodes;
        doc->modifyNodes("Off", [&](NodeGraph &g) {
            for (Node &n : g.nodes)
                if (n.kind == NodeKind::Effect)
                    n.off = true;
        });
        const QImage flat = Renderer::renderFrame(doc->scene(), 0, 1.0);
        QVERIFY(glowing.pixel(320 + 150 + 45, 180) != flat.pixel(320 + 150 + 45, 180)); // By the eyes
        QCOMPARE(glowing.pixel(200, 180), flat.pixel(200, 180)); // Not on the face

        // The same glow, let through only where the face is: nothing of it shows.
        doc->modifyNodes("Mask", [&](NodeGraph &g) {
            g = with;
            Node source = NodeGraph::make(NodeKind::Layer);
            source.layer = face->uid;
            const int f = g.add(source);
            const int matte = g.add(NodeGraph::make(NodeKind::Matte));
            g.link(f, matte, 0);
            for (const Node &n : with.nodes)
                if (n.kind == NodeKind::Blend && n.fx.params["mode"].toInt() >= 0)
                    g.link(matte, n.id, 2);
        });
        const QImage masked = Renderer::renderFrame(doc->scene(), 0, 1.0);
        QCOMPARE(masked.pixel(320 + 150 + 45, 180), flat.pixel(320 + 150 + 45, 180));
    }

    void aChangeCalculatesOnlyWhatItTouches()
    {
        // Three layers that each need a sheet: those are what is kept.
        auto doc = scene("plain");
        for (const Layer *l : doc->scene().layersInOrder())
            set(*doc, l->uid, [](Layer &x) { x.effects = { effect(LayerEffect::Type::Glow) }; });
        doc->modifyNodes("Nodes", [&](NodeGraph &g) { g = NodeGraph::fromLayers(doc->scene()); });
        nodes::Cache cache(256 * 1024 * 1024);
        const auto paint = [&]() {
            QImage img(640, 360, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::white);
            QPainter p(&img);
            p.setTransform(QTransform::fromTranslate(320, 180));
            Renderer::Options o;
            o.nodeCache = &cache;
            o.layerStamp = [&doc](Uid uid) { return doc->layerGeneration(uid); };
            Renderer::drawLayer(p, doc->scene(), *doc->scene().root, 0, o);
            return img;
        };
        paint();
        QCOMPARE(cache.misses(), 3);
        cache.resetCounts();
        paint();
        QCOMPARE(cache.misses(), 0);
        const Uid first = doc->scene().layersInOrder().first()->uid;
        set(*doc, first, [](Layer &l) { l.transform.channel(Channel::PosX).setBaseValue(40); });
        cache.resetCounts();
        const QImage now = paint();
        QCOMPARE(cache.misses(), 1);
        QCOMPARE(cache.hits(), 2);
        // A change of the graph leaves every layer's picture good.
        doc->modifyNodes("Note", [](NodeGraph &g) { g.nodes[0].pos += QPointF(5, 5); });
        cache.resetCounts();
        QCOMPARE(paint(), now);
        QCOMPARE(cache.misses(), 0);
    }

    // Kept pictures must not stand still while bones move, and a tone is a look of
    // the layer like any other.
    void bonesAndTonesGoOnWithNodes()
    {
        auto doc = scene("plain");
        const auto all = doc->scene().layersInOrder();
        Rig rig;
        rig.joints.append(Joint { "Shoulder", { -100, 30 }, { 20, 30 } });
        rig.joints.append(Joint { "Elbow", { 20, 30 }, { 150, 30 }, 0 });
        rig.joints[1].key(0, 0);
        rig.joints[1].key(11, 70);
        rig.resetCache();
        const Uid bent = all[1]->uid;
        set(*doc, bent, [](Layer &l) { l.effects = { effect(LayerEffect::Type::Glow) }; });
        doc->setRig(bent, rig, "Rig");
        comic::setTone(*doc, all[0]->uid, comic::Tone());
        nodes::Cache cache(256 * 1024 * 1024);
        const auto paint = [&](int frame) {
            QImage img(640, 360, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::white);
            QPainter p(&img);
            p.setTransform(QTransform::fromTranslate(320, 180));
            Renderer::Options o;
            o.nodeCache = &cache;
            o.layerStamp = [&doc](Uid uid) { return doc->layerGeneration(uid); };
            Renderer::drawLayer(p, doc->scene(), *doc->scene().root, frame, o);
            return img;
        };
        QVector<QImage> layers;
        for (const int f : { 0, 5, 11 })
            layers << paint(f);
        QVERIFY(layers[0] != layers[2]);
        doc->modifyNodes("Nodes", [&](NodeGraph &g) { g = NodeGraph::fromLayers(doc->scene()); });
        int i = 0;
        for (const int f : { 0, 5, 11 })
            QCOMPARE(paint(f), layers[i++]);
        // A shot of its own takes the graph along.
        QVERIFY(doc->addPage(0, true));
        QCOMPARE(doc->scene().nodes.nodes.size(), doc->scene().otherTimelines.begin()->second->nodes.nodes.size());
        QVERIFY(!doc->scene().nodes.nodes.isEmpty());
    }

    // The editor, handled as a person would.
    void pullingDroppingSearchingAndDeleting()
    {
        auto doc = scene("plain");
        NodeEditor editor(doc.get(), nullptr);
        editor.resize(1200, 500);
        editor.show();
        editor.makeFromLayers();
        editor.grab();
        const auto graph = [&doc]() -> const NodeGraph & { return doc->scene().nodes; };
        const auto centre = [&editor](int id) { return editor.viewPos(editor.nodeRect(id).center()).toPoint(); };
        const auto drag = [&editor](QPoint from, QPoint to) {
            QTest::mousePress(&editor, Qt::LeftButton, {}, from);
            const QPointF mid = (QPointF(from) + to) / 2;
            for (const QPointF &at : { mid, QPointF(to) }) {
                QMouseEvent move(QEvent::MouseMove, at, editor.mapToGlobal(at), Qt::NoButton, Qt::LeftButton, {});
                QCoreApplication::sendEvent(&editor, &move);
            }
            QTest::mouseRelease(&editor, Qt::LeftButton, {}, to);
        };
        const auto added = [&]() { return graph().nodes.last().id; };

        // Double click, type, Return: the node is there.
        QTest::mouseDClick(&editor, Qt::LeftButton, {}, QPoint(1100, 420));
        auto *search = editor.findChild<QLineEdit *>("nodeSearchText");
        QVERIFY(search);
        QTest::keyClicks(search, "glow");
        QTest::keyClick(search, Qt::Key_Return);
        const int glow = added();
        QCOMPARE(graph().node(glow)->kind, NodeKind::Effect);
        QCOMPARE(graph().node(glow)->fx.type, LayerEffect::Type::Glow);

        // Dropped on the line into the output, it goes in between.
        const int out = graph().mainOutput()->id;
        const int last = graph().source(out, 0);
        editor.grab();
        const QPoint onLine = ((editor.outputPoint(last) + editor.inputPoint(out, 0)) / 2).toPoint();
        const int steps = doc->undoStack()->index();
        drag(centre(glow), onLine);
        QCOMPARE(graph().source(out, 0), glow);
        QCOMPARE(graph().source(glow, 0), last);
        QCOMPARE(doc->undoStack()->index(), steps + 1); // One drag, one step

        // From a dot to a dot, and off again.
        editor.fit();
        const int matte = editor.add(NodeGraph::make(NodeKind::Matte), QPoint(600, 450));
        drag(editor.outputPoint(last).toPoint(), editor.inputPoint(matte, 0).toPoint());
        QCOMPARE(graph().source(matte, 0), last);
        drag(editor.inputPoint(matte, 0).toPoint(), QPoint(30, 470));
        QCOMPARE(graph().source(matte, 0), 0);

        // Delete takes the node out and joins the line again.
        NodeSelection::of(doc.get())->set({ glow });
        QTest::keyClick(&editor, Qt::Key_Delete);
        QVERIFY(!graph().node(glow));
        QCOMPARE(graph().source(out, 0), last);

        // Copy, paste, group: the group is one box, and the picture stays.
        const QImage before = Renderer::renderFrame(doc->scene(), 0, 0.25);
        NodeSelection::of(doc.get())->set({ matte });
        QTest::keyClick(&editor, Qt::Key_D, Qt::ControlModifier);
        const int copies = int(graph().nodes.size());
        NodeSelection::of(doc.get())->set({ matte, added() });
        QTest::keyClick(&editor, Qt::Key_G, Qt::ControlModifier);
        QCOMPARE(int(graph().nodes.size()), copies + 1);
        QCOMPARE(graph().members(added()).size(), 2);
        QCOMPARE(Renderer::renderFrame(doc->scene(), 0, 0.25), before);

        // The eye shows one node on the canvas, and back.
        editor.grab();
        const QRectF r = editor.nodeRect(last);
        const QPoint eye = editor.viewPos(r.topRight() + QPointF(-13, 13)).toPoint();
        QTest::mouseClick(&editor, Qt::LeftButton, {}, eye);
        QCOMPARE(doc->viewOptions().viewNode, last);
        QTest::mouseClick(&editor, Qt::LeftButton, {}, eye);
        QCOMPARE(doc->viewOptions().viewNode, 0);
    }

    void fiveHundredNodesStaySmooth()
    {
        auto doc = empty();
        doc->modifyNodes("Many", [](NodeGraph &g) {
            int chain = g.add(NodeGraph::make(NodeKind::Colour));
            for (int i = 0; i < 498; ++i) {
                const int next = g.add(NodeGraph::make(NodeKind::Move));
                g.link(chain, next, 0);
                chain = next;
            }
            g.link(chain, g.add(NodeGraph::make(NodeKind::Output)), 0);
            g.tidy();
        });
        NodeEditor editor(doc.get(), nullptr);
        editor.resize(1600, 400);
        editor.show();
        editor.grab();
        editor.fit();
        QElapsedTimer timer;
        timer.start();
        for (int i = 0; i < 10; ++i)
            editor.grab();
        const double each = timer.nsecsElapsed() / 1e7;
        qInfo("500 nodes, all in view: %.1f ms a repaint", each);
        QVERIFY(each < 200);
    }

    void anOpenedGroupCoversNothing()
    {
        auto doc = scene("plain");
        NodeGraph g = NodeGraph::fromLayers(doc->scene());
        const int group = looks::apply(g, looks::builtin("window", 24));
        const NodeGraph closed = g;
        g.setOpen(group, true);
        const QSizeF size(NodeGraph::kWidth, NodeGraph::kHeight);
        for (const Node &a : g.nodes)
            for (const Node &b : g.nodes)
                if (a.id < b.id && a.kind != NodeKind::Group && b.kind != NodeKind::Group)
                    QVERIFY2(!QRectF(a.pos, size).intersects(QRectF(b.pos, size)),
                        qPrintable(QStringLiteral("%1 on %2").arg(a.id).arg(b.id)));
        g.setOpen(group, false);
        for (int i = 0; i < g.nodes.size(); ++i)
            QCOMPARE(g.nodes[i].pos, closed.nodes[i].pos);
    }

    void sixteenBitExportKeepsThePicture()
    {
        for (const char *what : { "plain", "blend2", "adjust" }) {
            auto doc = scene(what);
            const QImage layers = io::renderFrame16(doc->scene(), 0, 0.5);
            doc->scene().nodes = NodeGraph::fromLayers(doc->scene());
            QCOMPARE(io::renderFrame16(doc->scene(), 0, 0.5), layers);
        }
    }

    void eightLooksChangeThePictureAndTravel()
    {
        QCOMPARE(looks::builtinIds().size(), 8);
        QTemporaryDir folder;
        for (const QString &id : looks::builtinIds()) {
            auto doc = scene("plain");
            const QImage before = Renderer::renderFrame(doc->scene(), 0, 0.25);
            doc->modifyNodes("Look", [&](NodeGraph &g) {
                g = NodeGraph::fromLayers(doc->scene());
                QVERIFY(looks::apply(g, looks::builtin(id, doc->scene().frameCount)));
            });
            const QImage with = Renderer::renderFrame(doc->scene(), 0, 0.25);
            QVERIFY2(with != before, qPrintable(id));
            // Saved, and put on another shot, it does the same.
            const NodeGraph &g = doc->scene().nodes;
            int group = 0;
            for (const Node &n : g.nodes)
                if (n.kind == NodeKind::Group)
                    group = n.id;
            const Look mine = looks::from(g, { group }, "Mine: " + id);
            QVERIFY(!mine.isEmpty());
            QVERIFY(io::saveLook(mine, folder.path()));
            QVERIFY(io::savedLooks(folder.path()).contains(mine.name));
            auto other = scene("plain");
            other->modifyNodes("Look", [&](NodeGraph &to) {
                to = NodeGraph::fromLayers(other->scene());
                QVERIFY(looks::apply(to, io::loadLook(mine.name, folder.path())));
            });
            QVERIFY2(Renderer::renderFrame(other->scene(), 0, 0.25) == with, qPrintable(id));
            QVERIFY(io::removeLook(mine.name, folder.path()));
        }
    }

    // A vignette is measured on the camera's frame, wherever the canvas is.
    void aVignetteLiesOnTheFrame()
    {
        auto doc = scene("plain");
        doc->modifyNodes("Vignette", [&](NodeGraph &g) {
            g = NodeGraph::fromLayers(doc->scene());
            Node v = NodeGraph::make(NodeKind::Effect);
            v.fx = LayerEffect::create(LayerEffect::Type::Vignette);
            const int id = g.add(v);
            QVERIFY(g.insert(id, { g.source(g.mainOutput()->id, 0), g.mainOutput()->id, 0 }));
        });
        const QImage out = Renderer::renderFrame(doc->scene(), 0, 1.0, true);
        QImage view(1000, 700, QImage::Format_ARGB32_Premultiplied);
        view.fill(Qt::transparent);
        {
            QPainter p(&view);
            p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
            p.setTransform(QTransform::fromTranslate(40 + 320, 25 + 180));
            Renderer::drawLayer(p, doc->scene(), *doc->scene().root, 0, {});
        }
        for (const QPoint at : { QPoint(5, 5), QPoint(320, 180), QPoint(600, 340) })
            QCOMPARE(view.pixel(at + QPoint(40, 25)), out.pixel(at));
    }

    void namedOutputsBecomePasses()
    {
        auto doc = scene("plain");
        const Uid front = doc->scene().layersInOrder().first()->uid;
        doc->modifyNodes("Pass", [&](NodeGraph &g) {
            g = NodeGraph::fromLayers(doc->scene());
            Node layer = NodeGraph::make(NodeKind::Layer);
            layer.layer = front;
            Node out = NodeGraph::make(NodeKind::Output);
            out.name = "Eyes/only";
            const int from = g.add(layer), to = g.add(out);
            g.link(from, to, 0);
        });
        QTemporaryDir folder;
        io::ExportSettings s;
        s.format = io::ExportFormat::PngSequence;
        s.path = folder.path() + "/shot.png";
        s.from = 0;
        s.to = 1;
        QString error;
        QVERIFY2(io::exportScene(doc->scene(), s, [](int, int) { return true; }, &error), qPrintable(error));
        const QImage main(folder.path() + "/shot_0002.png"), pass(folder.path() + "/Eyes_only/shot_0002.png");
        QCOMPARE(main.size(), QSize(640, 360));
        QCOMPARE(pass.size(), main.size());
        // Only that layer, clear elsewhere.
        QCOMPARE(qAlpha(pass.pixel(2, 2)), 0);
        QCOMPARE(qAlpha(pass.pixel(400, 150)), 255);
        QVERIFY(qAlpha(main.pixel(2, 2)) == 255);
    }

    // Art that goes on past the page lies on the pasteboard as it does without nodes.
    void theWholeCanvasIsTheSameWithAndWithoutNodes_data()
    {
        QTest::addColumn<QString>("what");
        for (const char *name : { "plain", "opacity", "blend1", "blend2", "clip", "adjust", "folderPass", "effects" })
            QTest::newRow(name) << QString::fromLatin1(name);
    }
    void theWholeCanvasIsTheSameWithAndWithoutNodes()
    {
        QFETCH(QString, what);
        auto doc = scene(what);
        shapes(*doc, "Over the edge", QColor(240, 200, 60), { 320, 60 }, 150);
        // Without nodes the canvas keeps what lies under and over the current
        // layer apart, which rounds by a level or two. Turned off here, so the
        // comparison is with the layers drawn in one go.
        OnionSkinSettings onion = doc->onionSkin();
        onion.allLayers = true; // Onion skin itself stays off
        doc->setOnionSkin(onion);
        LayerRunCache::setEnabled(false);
        const auto restore = qScopeGuard([]() { LayerRunCache::setEnabled(true); });
        CanvasView canvas(doc.get());
        canvas.resize(1000, 640);
        canvas.show();
        canvas.grab();
        const QImage layers = canvas.grab().toImage();
        doc->modifyNodes("Nodes", [&](NodeGraph &g) { g = NodeGraph::fromLayers(doc->scene()); });
        const QImage graph = canvas.grab().toImage();
        int worst = 0, count = 0;
        for (int y = 0; y < layers.height(); ++y)
            for (int x = 0; x < layers.width(); ++x) {
                const QRgb a = layers.pixel(x, y), b = graph.pixel(x, y);
                const int d = std::max({ std::abs(qRed(a) - qRed(b)), std::abs(qGreen(a) - qGreen(b)),
                    std::abs(qBlue(a) - qBlue(b)) });
                worst = std::max(worst, d);
                count += d > 0;
            }
        QVERIFY2(worst == 0, qPrintable(QStringLiteral("%1 pixels differ, by up to %2").arg(count).arg(worst)));
    }

    void theCanvasShowsItAndStaysTrue()
    {
        auto doc = scene("effects");
        CanvasView canvas(doc.get());
        canvas.resize(800, 500);
        canvas.show();
        CanvasView::setCacheVerification(true);
        const int before = CanvasView::cacheMismatches();
        canvas.grab();
        const QImage layers = canvas.grab().toImage();
        doc->modifyNodes("Nodes", [&](NodeGraph &g) { g = NodeGraph::fromLayers(doc->scene()); });
        QImage graph = canvas.grab().toImage();
        const Uid top = doc->scene().layersInOrder().first()->uid;
        set(*doc, top, [](Layer &l) { l.transform.channel(Channel::PosX).setBaseValue(-90); });
        QVERIFY(canvas.grab().toImage() != graph);
        QVERIFY(canvas.nodeCache().hits() > 0);
        doc->setCurrentFrame(3);
        canvas.grab();
        ViewOptions view = doc->viewOptions();
        for (const Node &n : doc->scene().nodes.nodes)
            if (n.kind == NodeKind::Layer) {
                view.viewNode = n.id; // Look at one node, and back
                break;
            }
        doc->setViewOptions(view);
        const QImage one = canvas.grab().toImage();
        view.viewNode = 0;
        doc->setViewOptions(view);
        QVERIFY(canvas.grab().toImage() != one);
        CanvasView::setCacheVerification(false);
        QCOMPARE(CanvasView::cacheMismatches(), before);
    }

    // Measured, and held to a generous limit: 20 nodes at 1920x1080.
    void twentyNodesAtFullSize()
    {
        auto doc = empty();
        doc->setSceneSettings(1920, 1080, 24, 12, QColor(236, 232, 220));
        QVector<Layer *> layers;
        for (int i = 0; i < 5; ++i)
            layers << shapes(*doc, QString::number(i), QColor::fromHsv(i * 60, 180, 210),
                { -500.0 + 250 * i, -100.0 + 50 * i }, 300);
        int setting = 0;
        doc->modifyNodes("Nodes", [&](NodeGraph &g) {
            g = NodeGraph::fromLayers(doc->scene()); // 5 layers, 4 blends, output
            const int out = g.mainOutput()->id;
            int chain = g.source(out, 0);
            const auto add = [&g](NodeKind kind) { return g.add(NodeGraph::make(kind)); };
            const auto effectNode = [&](LayerEffect::Type type, int in) {
                Node n = NodeGraph::make(NodeKind::Effect);
                n.fx = LayerEffect::create(type);
                const int id = g.add(n);
                g.link(in, id, 0);
                return id;
            };
            const auto over = [&](int below, int above, int mode) {
                const int id = add(NodeKind::Blend);
                g.node(id)->fx.params["mode"] = mode;
                g.link(below, id, 0);
                g.link(above, id, 1);
                return id;
            };
            Node source = NodeGraph::make(NodeKind::Layer);
            source.layer = layers.last()->uid;
            const int eyes = g.add(source);
            const int glow = effectNode(LayerEffect::Type::Glow, eyes);
            setting = glow;
            chain = over(chain, glow, int(BlendMode::Screen));
            const int matte = add(NodeKind::Matte);
            g.link(eyes, matte, 0);
            const int light = add(NodeKind::Colour);
            const int lit = over(chain, light, int(BlendMode::SoftLight));
            g.link(matte, lit, 2);
            const int graded = effectNode(LayerEffect::Type::ColorAdjust, lit);
            const int soft = effectNode(LayerEffect::Type::Blur, graded);
            chain = over(graded, soft, int(BlendMode::Lighten));
            g.link(chain, out, 0);
            g.tidy();
        });
        QVERIFY(doc->scene().nodes.nodes.size() >= 18);
        nodes::Cache cache(600 * 1024 * 1024);
        const auto paint = [&]() {
            QImage img(1920, 1080, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::white);
            QPainter p(&img);
            p.setRenderHint(QPainter::Antialiasing);
            p.setTransform(QTransform::fromTranslate(960, 540));
            Renderer::Options o;
            o.nodeCache = &cache;
            o.layerStamp = [&doc](Uid uid) { return doc->layerGeneration(uid); };
            QElapsedTimer t;
            t.start();
            Renderer::drawLayer(p, doc->scene(), *doc->scene().root, 0, o);
            return t.nsecsElapsed() / 1e6;
        };
        const double cold = paint();
        const double still = paint();
        doc->modifyNodes("Setting", [&](NodeGraph &g) { g.node(setting)->fx.params["radius"] = 25.0; });
        cache.resetCounts();
        const double changed = paint();
        qInfo("%d nodes at 1920x1080: first %.0f ms, unchanged %.0f ms, after one setting %.0f ms "
              "(%lld made again)",
            int(doc->scene().nodes.nodes.size()), cold, still, changed, cache.misses());
        // Times vary with the machine; what was made again does not.
        QVERIFY(cache.misses() <= 4);
        QVERIFY(cold < 5000);
    }

    void layersMadeLaterStillAppearOnTop()
    {
        auto doc = scene("plain");
        doc->modifyNodes("Nodes", [&](NodeGraph &g) { g = NodeGraph::fromLayers(doc->scene()); });
        shapes(*doc, "New", QColor(20, 20, 20), { 0, 0 }, 100);
        const QImage img = Renderer::renderFrame(doc->scene(), 0, 1.0);
        QCOMPARE(img.pixelColor(320, 180), QColor(20, 20, 20));
    }

    void savedAndOpenedAndUndone()
    {
        auto doc = scene("plain");
        doc->modifyNodes("Nodes", [&](NodeGraph &g) {
            g = NodeGraph::fromLayers(doc->scene());
            Node glow = NodeGraph::make(NodeKind::Effect);
            glow.fx.tracks["radius"].setKey(0, 3);
            glow.fx.tracks["radius"].setKey(8, 30);
            glow.name = "Eyes";
            g.add(glow);
            g.frames.push_back({ g.nextId++, QRectF(0, 0, 300, 200), "Light", QColor(200, 120, 40), false });
        });
        const NodeGraph &a = doc->scene().nodes;
        const auto loaded = io::sceneFromJson(io::sceneToJson(doc->scene()));
        QVERIFY(loaded);
        const NodeGraph &b = loaded->nodes;
        QCOMPARE(b.nodes.size(), a.nodes.size());
        QCOMPARE(b.links, a.links);
        QCOMPARE(b.known, a.known);
        QCOMPARE(b.frames.size(), 1);
        QCOMPARE(b.frames[0].text, QString("Light"));
        QCOMPARE(b.nodes.last().name, QString("Eyes"));
        QCOMPARE(b.nodes.last().fx.tracks["radius"].valueAt(8), 30.0);
        QCOMPARE(Renderer::renderFrame(*loaded, 0), Renderer::renderFrame(doc->scene(), 0));

        // A project without a graph says nothing about one.
        doc->undoStack()->undo();
        QVERIFY(doc->scene().nodes.isEmpty());
        QVERIFY(!io::sceneToJson(doc->scene()).value("scene").toObject().contains("nodes"));
        doc->undoStack()->redo();
        QVERIFY(!doc->scene().nodes.isEmpty());
        // A copy for a worker thread has it too.
        QCOMPARE(doc->scene().snapshot()->nodes.nodes.size(), a.nodes.size());
    }

    void noLoopsAndHealingDelete()
    {
        NodeGraph g;
        const int a = g.add(NodeGraph::make(NodeKind::Colour));
        const int b = g.add(NodeGraph::make(NodeKind::Effect));
        const int c = g.add(NodeGraph::make(NodeKind::Blend));
        const int out = g.add(NodeGraph::make(NodeKind::Output));
        QVERIFY(g.link(a, b, 0));
        QVERIFY(g.link(b, c, 0));
        QVERIFY(g.link(c, out, 0));
        QVERIFY(!g.link(c, b, 0)); // Round in a circle
        QVERIFY(!g.link(c, c, 1));
        g.remove({ b });
        QCOMPARE(g.source(c, 0), a);
        g.remove({ out }); // The picture stays
        QVERIFY(g.mainOutput());
        const int d = g.add(NodeGraph::make(NodeKind::Move));
        QVERIFY(g.insert(d, { a, c, 0 }));
        QCOMPARE(g.source(d, 0), a);
        QCOMPARE(g.source(c, 0), d);
    }

    void aDeletedLayerGivesNothing()
    {
        auto doc = scene("plain");
        doc->modifyNodes("Nodes", [&](NodeGraph &g) { g = NodeGraph::fromLayers(doc->scene()); });
        for (const Layer *l : doc->scene().layersInOrder())
            doc->removeLayer(l->uid);
        const QImage img = Renderer::renderFrame(doc->scene(), 0, 0.25);
        QCOMPARE(img.pixelColor(80, 45), doc->scene().backgroundColor);
    }
};

QTEST_MAIN(TestNodes)
#include "tst_nodes.moc"
