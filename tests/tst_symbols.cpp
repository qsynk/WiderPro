#include "TestSupport.h"

#include "agent/Journal.h"
#include "agent/ProjectState.h"
#include "canvas/CanvasView.h"
#include "core/CanvasSize.h"
#include "core/PageImport.h"
#include "core/Symbols.h"
#include "io/psd/PsdScene.h"
#include "io/ProjectIO.h"
#include "render/Renderer.h"
#include "tools/symbols/SymbolEditing.h"
#include "tools/symbols/SymbolOps.h"

#include <QElapsedTimer>
#include <QRandomGenerator>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>

#ifdef __GLIBC__
#include <malloc.h>
#endif

using namespace wp;

namespace {

// A square of side 40 with its corner at (x, y), painted on an empty drawing.
Drawing square(const QString &name, double x, double y, const QColor &colour = Qt::black)
{
    Drawing d;
    d.name = name;
    FillRegion fill;
    fill.uid = newUid();
    fill.path.addRect(QRectF(x, y, 40, 40));
    fill.color = freeColor(colour);
    d.layer(ArtLayer::Line).fills << fill;
    return d;
}

// A layer whose four drawings change every two frames, then the last is held:
// a wing beat.
Layer *wing(Document &doc, const QString &name = QStringLiteral("Wing"))
{
    Layer *l = doc.addLayer(LayerType::Drawing, name);
    l->artMode.fill(ArtMode::Vector);
    QVector<QString> exposure(doc.scene().frameCount);
    for (int i = 0; i < 4; ++i) {
        const QString n = QString::number(i + 1);
        l->drawings[n] = square(n, -200 + i * 60, 0);
        exposure[i * 2] = exposure[i * 2 + 1] = n;
    }
    for (int f = 8; f < exposure.size(); ++f)
        exposure[f] = exposure[7];
    l->exposure = exposure;
    return l;
}

QImage shot(const Scene &scene, int frame)
{
    return Renderer::renderFrame(scene, frame, 0.25);
}

// Dark paint at a place given in stage coordinates of a 1920x1080 picture.
bool painted(const QImage &img, double x, double y)
{
    return qGray(img.pixel(int((x + 960) / 4), int((y + 540) / 4))) < 128;
}

std::unique_ptr<Document> butterfly(Layer **instance = nullptr)
{
    auto doc = std::make_unique<Document>();
    doc->removeLayer(doc->scene().layersInOrder().first()->uid);
    Layer *l = wing(*doc);
    doc->setCurrentLayer(l->uid);
    Layer *made = symbols::make(*doc, { l->uid }, QStringLiteral("Butterfly"));
    if (instance)
        *instance = made;
    return doc;
}

} // namespace

class TestSymbols : public QObject {
    Q_OBJECT

private slots:
    void playbackModes();
    void makingChangesNothingSeen();
    void changingTheSymbolChangesAllInstances();
    void editingInPlace();
    void symbolsAreNoPages();
    void savedOnceAndOpened();
    void openedWhileInside();
    void copiesRenderTheSame();
    void recordingsSeeSymbols();
    void uniqueAndBackToLayers();
    void noCircles();
    void fromSelection();
    void onionSkins();
    void toAnotherProject();
    void manyInstancesCostOne();
    void aSharedPictureLooksTheSame();
    void resizingTheProjectKeepsThemInPlace();
    void pagesBringTheirSymbols();
    void exportedInLayers();
    void theCanvasNeverShowsAnOldPicture();
};

void TestSymbols::playbackModes()
{
    SymbolInstance i;
    QCOMPARE(i.localFrame(9, 8), 1);
    i.first = 3;
    QCOMPARE(i.localFrame(0, 8), 3);
    i.first = 0;
    i.speed = 0.5;
    QCOMPARE(i.localFrame(5, 8), 2);
    i.speed = 1;
    i.play = SymbolInstance::Play::Once;
    QCOMPARE(i.localFrame(20, 8), 7);
    i.play = SymbolInstance::Play::PingPong;
    QCOMPARE(i.localFrame(7, 8), 7);
    QCOMPARE(i.localFrame(8, 8), 6);
    QCOMPARE(i.localFrame(14, 8), 0);
    i.play = SymbolInstance::Play::Single;
    i.frame = 5;
    QCOMPARE(i.localFrame(30, 8), 5);
    i.keys = { { 4, 2 }, { 10, 6 } };
    QCOMPARE(i.localFrame(0, 8), 2);
    QCOMPARE(i.localFrame(9, 8), 2);
    QCOMPARE(i.localFrame(10, 8), 6);
    QCOMPARE(i.localFrame(10, 1), 0);
}

void TestSymbols::makingChangesNothingSeen()
{
    Document doc;
    doc.removeLayer(doc.scene().layersInOrder().first()->uid);
    Layer *l = wing(doc);
    const QImage before[] = { shot(doc.scene(), 0), shot(doc.scene(), 5) };
    Layer *made = symbols::make(doc, { l->uid }, QStringLiteral("Butterfly"));
    QVERIFY(made);
    QCOMPARE(made->type, LayerType::Instance);
    const Scene *sym = symbols::find(doc.scene(), made->instance.symbol);
    QVERIFY(sym);
    QCOMPARE(sym->frameCount, 8); // The beat goes round, the long hold is not part of it
    QCOMPARE(shot(doc.scene(), 0), before[0]);
    QCOMPARE(shot(doc.scene(), 5), before[1]);
    QCOMPARE(shot(doc.scene(), 8), before[0]); // And now it loops
    doc.undoStack()->undo();
    QCOMPARE(doc.scene().layersInOrder().size(), 1);
    QVERIFY(symbols::all(doc.scene()).isEmpty());
    doc.undoStack()->redo();
    QCOMPARE(symbols::all(doc.scene()).size(), 1);
    QCOMPARE(shot(doc.scene(), 5), before[1]);
}

void TestSymbols::changingTheSymbolChangesAllInstances()
{
    Layer *first = nullptr;
    auto doc = butterfly(&first);
    const Uid id = first->instance.symbol;
    const QPointF there(-90, 320); // Where it was made, 300 lower
    Layer *second = symbols::place(*doc, id, &there);
    QVERIFY(second);
    QVERIFY(painted(shot(doc->scene(), 0), -180, 20));
    QVERIFY(painted(shot(doc->scene(), 0), -180, 320));
    QVERIFY(SymbolEditing::of(*doc).enter(second->uid));
    Layer *inside = doc->scene().layersInOrder().first();
    Drawing changed = square(QStringLiteral("1"), -200, -200);
    doc->setDrawing(inside->uid, changed, QStringLiteral("draw"));
    QVERIFY(SymbolEditing::of(*doc).leave());
    const QImage img = shot(doc->scene(), 0);
    QVERIFY(!painted(img, -180, 20));
    QVERIFY(painted(img, -180, -180));
    QVERIFY(painted(img, -180, 120)); // The placed one moved along
}

void TestSymbols::editingInPlace()
{
    Layer *instance = nullptr;
    auto doc = butterfly(&instance);
    const Uid uid = instance->uid;
    const QString page = doc->scene().timelineName;
    doc->setCurrentFrame(13);
    SymbolEditing &editing = SymbolEditing::of(*doc);
    QVERIFY(editing.enter(uid));
    QCOMPARE(doc->scene().timelineName, QStringLiteral("Butterfly"));
    QCOMPARE(doc->currentFrame(), 5); // The frame of the symbol that was seen
    QCOMPARE(doc->scene().frameCount, 8);
    QCOMPARE(editing.path().size(), 1);
    QCOMPARE(editing.path().first().from, page);
    QVERIFY(editing.leave());
    QCOMPARE(doc->scene().timelineName, page);
    QCOMPARE(doc->currentFrame(), 13);
    QCOMPARE(doc->currentLayerUid(), uid);
    doc->undoStack()->undo(); // Back inside
    QVERIFY(doc->scene().symbol);
    QCOMPARE(editing.path().size(), 1);
    doc->undoStack()->redo();
    // Colours chosen inside count outside.
    QVERIFY(editing.enter(uid));
    const ColorId id = doc->scene().palettes.palettes[0].swatches[0].id;
    doc->modifyPalettes(QStringLiteral("colour"),
        [](PaletteList &list) { list.palettes[0].swatches[0].color = QColor(1, 2, 3); });
    editing.leave();
    QCOMPARE(doc->scene().palettes.colorOf(id), QColor(1, 2, 3));
    // Only what is painted is picked.
    doc->setCurrentFrame(0);
    QCOMPARE(editing.instanceAt(QPointF(-180, 20)), uid);
    QCOMPARE(editing.instanceAt(QPointF(300, 300)), Uid(0));
}

void TestSymbols::symbolsAreNoPages()
{
    Layer *instance = nullptr;
    auto doc = butterfly(&instance);
    QCOMPARE(doc->pages().size(), 1);
    SymbolEditing::of(*doc).enter(instance->uid);
    QCOMPARE(doc->pages().size(), 1);
    QVERIFY(!doc->pages().contains(QStringLiteral("Butterfly")));
    SymbolEditing::of(*doc).leave();
    // A symbol that is used stays; one that is not can go.
    const Uid id = instance->instance.symbol;
    QVERIFY(!symbols::remove(*doc, id));
    doc->removeLayer(instance->uid);
    QVERIFY(symbols::remove(*doc, id));
    QVERIFY(symbols::all(doc->scene()).isEmpty());
    doc->undoStack()->undo();
    QCOMPARE(symbols::all(doc->scene()).size(), 1);
}

void TestSymbols::savedOnceAndOpened()
{
    Layer *instance = nullptr;
    auto doc = butterfly(&instance);
    instance->instance.play = SymbolInstance::Play::Single;
    instance->instance.keys = { { 0, 2 }, { 6, 4 } };
    instance->instance.speed = 2;
    instance->instance.first = 1;
    const Uid id = instance->instance.symbol;
    for (int i = 0; i < 3; ++i) {
        const QPointF at(100 * i, 300);
        symbols::place(*doc, id, &at);
    }
    symbols::setFolder(*doc, id, QStringLiteral("Insects"));
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("a.wpro"));
    QString error;
    QVERIFY2(io::saveScene(doc->scene(), path, &error), qPrintable(error));
    auto back = io::loadScene(path, &error);
    QVERIFY2(back.get(), qPrintable(error));
    QCOMPARE(symbols::all(*back).size(), 1); // Once, however often it is seen
    QCOMPARE(symbols::all(*back).first()->symbolFolder, QStringLiteral("Insects"));
    const Layer *again = back->findLayer(instance->uid);
    QVERIFY(again);
    QCOMPARE(again->type, LayerType::Instance);
    QVERIFY(again->instance == instance->instance);
    QCOMPARE(shot(*back, 7), shot(doc->scene(), 7));
}

void TestSymbols::openedWhileInside()
{
    Layer *instance = nullptr;
    auto doc = butterfly(&instance);
    const QString page = doc->scene().timelineName;
    const QImage outside = shot(doc->scene(), 0);
    SymbolEditing::of(*doc).enter(instance->uid);
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("a.wpro"));
    QVERIFY(io::saveScene(doc->scene(), path));
    Document other;
    other.resetScene(io::loadScene(path), path);
    QCOMPARE(other.scene().timelineName, page);
    QVERIFY(!other.scene().symbol);
    QCOMPARE(shot(other.scene(), 0), outside);
}

void TestSymbols::copiesRenderTheSame()
{
    Layer *instance = nullptr;
    auto doc = butterfly(&instance);
    const Scene &scene = doc->scene();
    for (int frame : { 0, 5, 11 }) {
        const QImage want = shot(scene, frame);
        QVERIFY(want.size().isValid());
        QCOMPARE(shot(*scene.snapshot(), frame), want);
        QCOMPARE(shot(*scene.snapshotForFrame(frame), frame), want);
        QCOMPARE(shot(*scene.snapshotOfPage(frame), frame), want);
    }
    // A page that is not the edited one, as the strip draws it.
    const QString page = doc->scene().timelineName;
    doc->addTimeline(QStringLiteral("Second"), false);
    const Scene *first = pages::find(doc->scene(), page);
    QVERIFY(first);
    QVERIFY(painted(shot(*first->snapshotOfPage(0), 0), -180, 20));
    // A duplicated layer shows the same symbol.
    doc->switchTimeline(page);
    Layer *copy = doc->duplicateLayer(doc->scene().layersInOrder().first()->uid);
    QVERIFY(copy);
    QCOMPARE(copy->instance.symbol, symbols::all(doc->scene()).first()->symbolId);
}

void TestSymbols::recordingsSeeSymbols()
{
    Layer *instance = nullptr;
    auto doc = butterfly(&instance);
    const Scene &scene = doc->scene();
    agent::StateChange change;
    change.scene = scene.snapshotForFrame(3);
    change.checkpoint = true;
    for (const Scene *s : { &scene, symbols::all(scene).first() })
        for (Layer *l : s->drawingLayers())
            for (const auto &[name, d] : l->drawings)
                change.drawings.append({ { s->timelineName, l->uid, name }, d });
    agent::ProjectState state, replay;
    agent::Blobs blobs;
    const QByteArray bytes = state.encode(change, &blobs);
    QVERIFY(!bytes.isEmpty());
    QVERIFY(replay.apply(bytes, [&](const QByteArray &hash) { return blobs.value(hash); }));
    const auto seen = replay.scene(3);
    QVERIFY(seen.get());
    QCOMPARE(shot(*seen, 3), shot(scene, 3));
}

void TestSymbols::uniqueAndBackToLayers()
{
    Layer *instance = nullptr;
    auto doc = butterfly(&instance);
    const Uid id = instance->instance.symbol;
    const QPointF below(-90, 320);
    Layer *second = symbols::place(*doc, id, &below);
    QVERIFY(symbols::makeUnique(*doc, second->uid));
    QVERIFY(second->instance.symbol != id);
    QCOMPARE(symbols::all(doc->scene()).size(), 2);

    instance->transform.channel(Channel::PosY).setBaseValue(-100);
    instance->instance.first = 2;
    QVector<QImage> want;
    for (int f : { 0, 3, 7, 13 })
        want << shot(doc->scene(), f);
    const Uid uid = instance->uid;
    Layer *group = symbols::unpack(*doc, uid);
    QVERIFY(group);
    QVERIFY(group->isContainer());
    int i = 0;
    for (int f : { 0, 3, 7, 13 })
        QCOMPARE(shot(doc->scene(), f), want[i++]);
    doc->undoStack()->undo();
    QVERIFY(doc->scene().findLayer(uid));
    QCOMPARE(shot(doc->scene(), 13), want[3]);
}

void TestSymbols::noCircles()
{
    Layer *instance = nullptr;
    auto doc = butterfly(&instance);
    const Uid inner = instance->instance.symbol;
    Layer *outer = symbols::make(*doc, { instance->uid }, QStringLiteral("Swarm"));
    QVERIFY(outer);
    const Uid swarm = outer->instance.symbol;
    QVERIFY(symbols::shows(doc->scene(), swarm, inner));
    QVERIFY(!symbols::shows(doc->scene(), inner, swarm));
    QVERIFY(painted(shot(doc->scene(), 0), -180, 20)); // Symbol in symbol
    SymbolEditing &editing = SymbolEditing::of(*doc);
    QVERIFY(editing.enter(outer->uid));
    QVERIFY(!symbols::place(*doc, swarm));
    const Uid nested = doc->scene().layersInOrder().first()->uid;
    QVERIFY(editing.enter(nested));
    QCOMPARE(editing.path().size(), 2);
    QVERIFY(!symbols::place(*doc, swarm));
    QVERIFY(!symbols::place(*doc, inner));
    QVERIFY(editing.leave(-1));
    QVERIFY(!doc->scene().symbol);
}

void TestSymbols::fromSelection()
{
    Document doc;
    Layer *l = doc.scene().layersInOrder().first();
    l->artMode.fill(ArtMode::Vector);
    Drawing d = square(QStringLiteral("1"), -300, 0);
    d.layer(ArtLayer::Line).fills << square(QStringLiteral("1"), 200, 0).layer(ArtLayer::Line).fills;
    l->drawings[d.name] = d;
    l->exposure = QVector<QString>(doc.scene().frameCount, d.name);
    doc.setCurrentLayer(l->uid);
    const QImage before = shot(doc.scene(), 0);
    QPainterPath area;
    area.addRect(150, -50, 200, 200);
    doc.setSelection(SelectionMask::fromPath(area), QStringLiteral("select"));
    QString error;
    Layer *made = symbolops::makeFromChoice(doc, QStringLiteral("Stone"), &error);
    QVERIFY2(made, qPrintable(error));
    const Scene *sym = symbols::find(doc.scene(), made->instance.symbol);
    QVERIFY(symbols::bounds(doc.scene(), *sym).left() > 150);
    QCOMPARE(doc.scene().findLayer(l->uid)->drawings.at("1").layer(ArtLayer::Line).fills.size(), 1);
    QCOMPARE(shot(doc.scene(), 0), before);
}

void TestSymbols::onionSkins()
{
    Layer *instance = nullptr;
    auto doc = butterfly(&instance);
    OnionSkinSettings onion;
    onion.enabled = true;
    onion.previous = 1;
    onion.next = 0;
    QImage img(480, 270, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    {
        QPainter p(&img);
        p.translate(240, 135);
        p.scale(0.25, 0.25);
        Renderer::drawOnionSkins(p, doc->scene(), *instance, 2, onion);
    }
    QVERIFY(qAlpha(img.pixel((-180 + 960) / 4, (20 + 540) / 4)) > 20); // The drawing before
    QVERIFY(qAlpha(img.pixel((-120 + 960) / 4, (20 + 540) / 4)) < 20); // Not the one that is shown
}

void TestSymbols::toAnotherProject()
{
    Layer *instance = nullptr;
    auto doc = butterfly(&instance);
    Layer *outer = symbols::make(*doc, { instance->uid }, QStringLiteral("Swarm"));
    auto pack = symbols::package(doc->scene(), outer->instance.symbol);
    QVERIFY(pack.get());
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("swarm.wpsym"));
    QVERIFY(io::saveScene(*pack, path));
    auto read = io::loadScene(path);
    QVERIFY(read.get());
    Document other;
    const Uid id = symbols::bring(other, *read);
    QVERIFY(id);
    QCOMPARE(symbols::all(other.scene()).size(), 2);
    QVERIFY(symbols::place(other, id));
    QVERIFY(painted(shot(other.scene(), 0), -180, 20));
    // Bringing it again adds nothing.
    QCOMPARE(symbols::bring(other, *read), id);
    QCOMPARE(symbols::all(other.scene()).size(), 2);
}

void TestSymbols::manyInstancesCostOne()
{
    // A tree of 400 leaves and 60 branches: lines and fills worth a few hundred KB.
    Document doc;
    Layer *l = doc.scene().layersInOrder().first();
    l->artMode.fill(ArtMode::Vector);
    Drawing d;
    d.name = QStringLiteral("1");
    QRandomGenerator random(7);
    for (int i = 0; i < 400; ++i) {
        FillRegion leaf;
        leaf.uid = newUid();
        leaf.path.addEllipse(QRectF(random.bounded(240) - 120, random.bounded(240) - 220, 22, 14));
        leaf.color = freeColor(QColor(40, 110 + random.bounded(80), 50));
        d.layer(ArtLayer::Colour).fills << leaf;
    }
    for (int i = 0; i < 60; ++i) {
        VectorStroke branch;
        branch.uid = newUid();
        branch.color = freeColor(QColor(80, 50, 30));
        for (int k = 0; k < 40; ++k) {
            StrokePoint point;
            point.pos = QPointF((i - 30) * k / 20.0, 100 - k * 7);
            branch.points << point;
        }
        d.layer(ArtLayer::Line).strokes << branch;
    }
    l->drawings[d.name] = d;
    l->exposure = QVector<QString>(doc.scene().frameCount, d.name);
    doc.setCurrentLayer(l->uid);
    Layer *first = symbols::make(doc, { l->uid }, QStringLiteral("Tree"));
    QVERIFY(first);
    const Uid id = first->instance.symbol;
    first->transform.channel(Channel::PosX).setBaseValue(-850);

    QTemporaryDir dir;
    QVERIFY(io::saveScene(doc.scene(), dir.filePath(QStringLiteral("one.wpro"))));
    const auto render = [&doc] {
        QElapsedTimer timer;
        timer.start();
        const QImage img = Renderer::renderFrame(doc.scene(), 0, 1.0);
        return std::pair<double, QImage>(timer.nsecsElapsed() / 1e6, img);
    };
    render(); // Outlines are worked out once
    const double oneMs = render().first;
#ifdef __GLIBC__
    const size_t heapBefore = mallinfo2().uordblks + mallinfo2().hblkhd;
#endif
    for (int i = 1; i < 200; ++i) {
        const QPointF at(-850 + (i % 20) * 90, -420 + (i / 20) * 95);
        QVERIFY(symbols::place(doc, id, &at));
    }
#ifdef __GLIBC__
    const size_t grown = mallinfo2().uordblks + mallinfo2().hblkhd - heapBefore;
    qInfo("199 more instances, undo steps included: %zu KB of memory", grown / 1024);
    QVERIFY(grown < 8 * 1024 * 1024);
#endif
    const double manyMs = render().first;
    qInfo("rendering 1920x1080: 1 instance %.1f ms, 200 instances %.1f ms", oneMs, manyMs);
    QVERIFY(io::saveScene(doc.scene(), dir.filePath(QStringLiteral("many.wpro"))));
    const qint64 one = QFileInfo(dir.filePath(QStringLiteral("one.wpro"))).size();
    const qint64 many = QFileInfo(dir.filePath(QStringLiteral("many.wpro"))).size();
    qInfo("project with 1 instance: %lld bytes, with 200: %lld bytes", one, many);
    QVERIFY(many - one < 200 * 300); // A few settings for each, no art
    for (Layer *layer : doc.scene().layersInOrder())
        if (layer->type == LayerType::Instance)
            QVERIFY(layer->drawings.empty());
}

void TestSymbols::aSharedPictureLooksTheSame()
{
    Layer *instance = nullptr;
    auto doc = butterfly(&instance);
    const Uid id = instance->instance.symbol;
    instance->transform.channel(Channel::ScaleX).setBaseValue(0.73);
    instance->transform.channel(Channel::Rotation).setBaseValue(17);
    for (int i = 0; i < 5; ++i) {
        const QPointF at(-500 + i * 233.3, 100 + i * 41.7);
        symbols::place(*doc, id, &at)->transform.channel(Channel::Rotation).setBaseValue(i % 2 * 17);
    }
    const Scene &scene = doc->scene();
    const QImage shared = Renderer::renderFrame(scene, 2, 0.5);
    // Each by itself, which never shares a picture.
    QImage each(shared.size(), shared.format());
    each.fill(scene.backgroundColor);
    {
        QPainter p(&each);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.setTransform(scene.cameraToOutput(2, 0.5));
        Renderer::Options options;
        options.output = true;
        for (auto it = scene.root->children.rbegin(); it != scene.root->children.rend(); ++it)
            Renderer::drawLayer(p, scene, **it, 2, options);
    }
    qint64 different = 0, painted = 0;
    for (int y = 0; y < shared.height(); ++y)
        for (int x = 0; x < shared.width(); ++x) {
            if (qGray(each.pixel(x, y)) < 250)
                ++painted;
            if (std::abs(qGray(each.pixel(x, y)) - qGray(shared.pixel(x, y))) > 64)
                ++different;
        }
    QVERIFY(painted > 500);
    QVERIFY2(different * 100 < painted, qPrintable(QString::number(different)));
}

void TestSymbols::resizingTheProjectKeepsThemInPlace()
{
    Layer *instance = nullptr;
    auto doc = butterfly(&instance);
    const QImage before = Renderer::renderFrame(doc->scene(), 0, 0.25);
    QVERIFY(canvasSize::resample(*doc, 960).isEmpty());
    const QImage after = Renderer::renderFrame(doc->scene(), 0, 0.5); // The same pixels
    QCOMPARE(after.size(), before.size());
    QVERIFY(qGray(after.pixel((-180 + 960) / 4, (20 + 540) / 4)) < 128);
    QVERIFY(qGray(after.pixel((-60 + 960) / 4, (20 + 540) / 4)) > 128);
}

void TestSymbols::pagesBringTheirSymbols()
{
    Layer *instance = nullptr;
    auto drawing = butterfly(&instance);
    Document film;
    const pageimport::Result out = pageimport::bring(film, drawing->scene(), {});
    QVERIFY(out.ok());
    QCOMPARE(symbols::all(film.scene()).size(), 1);
    QVERIFY(painted(shot(film.scene(), 0), -180, 20));
}

void TestSymbols::exportedInLayers()
{
    Layer *instance = nullptr;
    auto doc = butterfly(&instance);
    const io::psd::PsdDocument psd = io::buildLayeredFrame(doc->scene(), 0, 8, 0.25);
    QCOMPARE(psd.layers.size(), 1);
    QVERIFY(!psd.layers.first().image.isNull());
}

void TestSymbols::theCanvasNeverShowsAnOldPicture()
{
    CanvasView::setCacheVerification(true);
    const auto off = qScopeGuard([] { CanvasView::setCacheVerification(false); });
    const int before = CanvasView::cacheMismatches();
    Layer *instance = nullptr;
    auto doc = butterfly(&instance);
    const Uid id = instance->instance.symbol;
    // Still ones (a chosen picture) and moving ones, enough for the run cache.
    for (int i = 0; i < 12; ++i) {
        const QPointF at(-500 + i * 80, 200);
        Layer *placed = symbols::place(*doc, id, &at);
        if (i < 6)
            placed->instance.play = SymbolInstance::Play::Single;
    }
    doc->notifyLayersChanged();
    Layer *pen = doc->addLayer(LayerType::Drawing, QStringLiteral("Pen"));
    CanvasView canvas(doc.get());
    canvas.resize(800, 500);
    const auto look = [&](std::initializer_list<int> frames) {
        for (const int f : frames) {
            doc->setCurrentFrame(f);
            (void)canvas.grab();
        }
    };
    look({ 0, 1, 2, 5, 2, 0 });
    // A change to the symbol while instances of it are cached.
    SymbolEditing &editing = SymbolEditing::of(*doc);
    doc->setCurrentLayer(instance->uid);
    QVERIFY(editing.enter(instance->uid));
    (void)canvas.grab();
    const Uid inside = doc->scene().layersInOrder().first()->uid;
    doc->setDrawing(inside, square(QStringLiteral("1"), -200, -200), QStringLiteral("draw"));
    look({ 0, 1 });
    QVERIFY(editing.leave());
    look({ 0, 1, 2 });
    doc->undoStack()->undo(); // Back inside, then the drawing back
    doc->undoStack()->undo();
    doc->undoStack()->undo();
    look({ 0, 3 });
    doc->setCurrentLayer(pen->uid);
    doc->modifyLayer(instance->uid, QStringLiteral("move"),
        [](Layer &l) { l.transform.channel(Channel::PosY).setBaseValue(-100); });
    look({ 0, 1, 0 });
    QCOMPARE(CanvasView::cacheMismatches(), before);
}

QTEST_MAIN(TestSymbols)
#include "tst_symbols.moc"
