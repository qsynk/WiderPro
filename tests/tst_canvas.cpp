// Canvas rendering: the split caches (below / current / above) must show
// exactly what a full re-render shows, and edits on the current layer must
// not re-render the whole stage.

#include "PerfSupport.h"
#include "canvas/CanvasView.h"
#include "canvas/LayerRunCache.h"
#include "core/Document.h"
#include "render/Renderer.h"
#include "tools/ToolSupport.h"

#include <QElapsedTimer>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTest>
#include <QThreadPool>

#include <algorithm>
#include <cstdlib>

using namespace wp;

namespace {

VectorStroke strokeAt(double y, ColorId color)
{
    VectorStroke s;
    s.uid = newUid();
    s.type = StrokeType::Pencil;
    s.width = 6;
    s.minWidth = 6;
    s.color = color;
    for (int i = 0; i < 24; ++i) {
        StrokePoint p;
        p.pos = QPointF(-600 + i * 50, y + ((i % 2) ? 20 : -20));
        s.points.push_back(p);
    }
    return s;
}

// A scene with `count` drawing layers, each with one stroke on frame 0.
void fill(Document &doc, int count)
{
    for (int i = 0; i < count; ++i) {
        Layer *l = doc.addLayer(LayerType::Drawing);
        doc.setCurrentLayer(l->uid);
        Drawing *d = doc.editableDrawing();
        d->layer(ArtLayer::Line)
            .strokes.push_back(strokeAt(-400 + (i % 80) * 10, doc.currentColor()));
    }
}

// A scene that exercises every band-safe drawing path: strokes, fills,
// bitmap art, invisible strokes, groups, a hidden layer.
void fillRich(Document &doc, int count)
{
    Layer *group = doc.addLayer(LayerType::Group, QStringLiteral("group"));
    for (int i = 0; i < count; ++i) {
        Layer *l = doc.addLayer(LayerType::Drawing, {}, (i % 3 == 0) ? group->uid : 0);
        doc.setCurrentLayer(l->uid);
        Drawing *d = doc.editableDrawing();
        d->layer(ArtLayer::Line).strokes.push_back(strokeAt(-400 + (i % 80) * 10, doc.currentColor()));
        if (i % 2 == 0) {
            FillRegion f;
            f.uid = newUid();
            f.color = doc.currentColor();
            QPainterPath path;
            path.addEllipse(QPointF(-500 + (i * 37) % 1000, -250 + (i * 23) % 500), 60 + i % 40, 35);
            f.path = path;
            d->layer(ArtLayer::Colour).fills.push_back(f);
        }
        if (i % 7 == 0) {
            QImage img(48, 48, QImage::Format_ARGB32_Premultiplied);
            img.fill(QColor(200, 80, 40, 160));
            d->layer(ArtLayer::Underlay).bitmap.setImage(img);
            d->layer(ArtLayer::Underlay).bitmap.origin = QPointF(-300 + i * 3, -100);
            d->layer(ArtLayer::Underlay).bitmap.scale = 2.5;
        }
        if (i % 11 == 0) {
            VectorStroke inv = strokeAt(i - 200.0, doc.currentColor());
            inv.type = StrokeType::Invisible;
            d->layer(ArtLayer::Colour).strokes.push_back(inv);
        }
        if (i % 13 == 5)
            l->visible = false;
    }
}

// A cut where most layers hold one cel for the whole scene and every
// `animatedEvery`-th layer changes: a new cel on frame 1, or a moving peg.
// Also a multiply layer and a group, which are never cached.
void fillCut(Document &doc, int count, int animatedEvery)
{
    const int last = doc.scene().frameCount - 1;
    Layer *group = doc.addLayer(LayerType::Group, QStringLiteral("group"));
    for (int i = 0; i < count; ++i) {
        Layer *l = doc.addLayer(LayerType::Drawing, {}, (i % 9 == 4) ? group->uid : 0);
        doc.setCurrentLayer(l->uid);
        const QString name = doc.createDrawing(l->uid, 0);
        doc.exposeDrawing(l->uid, 0, last, name);
        Drawing *d = l->findDrawing(name);
        d->layer(ArtLayer::Line)
            .strokes.push_back(strokeAt(-400 + (i % 80) * 10, doc.currentColor()));
        if (i % 3 == 0) {
            FillRegion f;
            f.uid = newUid();
            f.color = doc.currentColor();
            QPainterPath path;
            path.addEllipse(QPointF(-500 + (i * 37) % 1000, -250 + (i * 23) % 500), 50, 30);
            f.path = path;
            d->layer(ArtLayer::Colour).fills.push_back(f);
        }
        if (animatedEvery > 0 && i % animatedEvery == 0) {
            if ((i / animatedEvery) % 2 == 0) {
                const QString second = doc.createDrawing(l->uid, 1);
                l->findDrawing(second)->layer(ArtLayer::Line)
                    .strokes.push_back(strokeAt(300 - (i % 60) * 10, doc.currentColor()));
            } else {
                l->transform.channel(Channel::PosX).setKey(0, 0);
                l->transform.channel(Channel::PosX).setKey(10, 120);
            }
        }
        if (i == count / 2)
            l->blend = BlendMode::Multiply;
    }
    doc.notifyLayersChanged();
}

QImage newImage(QSize logical, qreal dpr)
{
    QImage img(QSize(int(logical.width() * dpr), int(logical.height() * dpr)),
        QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(dpr);
    img.fill(QColor(40, 42, 48));
    return img;
}

struct ImageDiff {
    int pixels = 0; // Pixels that differ at all
    int maxChannel = 0; // Largest difference of one channel
    int worstRow = 0; // Most differing pixels in one row (a seam fills a row)
};

ImageDiff compareImages(const QImage &a, const QImage &b)
{
    ImageDiff d;
    for (int y = 0; y < a.height(); ++y) {
        const auto *ra = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const auto *rb = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        int row = 0;
        for (int x = 0; x < a.width(); ++x) {
            if (ra[x] == rb[x])
                continue;
            ++row;
            d.maxChannel = std::max({ d.maxChannel, std::abs(qRed(ra[x]) - qRed(rb[x])),
                std::abs(qGreen(ra[x]) - qGreen(rb[x])), std::abs(qBlue(ra[x]) - qBlue(rb[x])),
                std::abs(qAlpha(ra[x]) - qAlpha(rb[x])) });
        }
        d.pixels += row;
        d.worstRow = std::max(d.worstRow, row);
    }
    return d;
}

// Switches the global run cache off for its lifetime and back on after,
// even when a QVERIFY fails in between.
struct RunCacheOff {
    RunCacheOff() { LayerRunCache::setEnabled(false); }
    ~RunCacheOff() { LayerRunCache::setEnabled(true); }
};

} // namespace

class TestCanvas : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Exercise the parallel path even on small CI machines.
        QThreadPool *pool = Renderer::renderThreadPool();
        pool->setMaxThreadCount(std::max(4, pool->maxThreadCount()));
    }

    void bandRenderMatchesSerial_data()
    {
        QTest::addColumn<qreal>("dpr");
        QTest::addColumn<bool>("lightTable");
        QTest::newRow("dpr 1") << qreal(1.0) << false;
        QTest::newRow("dpr 1.25") << qreal(1.25) << false;
        QTest::newRow("dpr 1.5 light table") << qreal(1.5) << true;
        QTest::newRow("dpr 2") << qreal(2.0) << false;
        QTest::newRow("dpr 3") << qreal(3.0) << true;
    }

    void bandRenderMatchesSerial()
    {
        QFETCH(qreal, dpr);
        QFETCH(bool, lightTable);
        Document doc;
        fillRich(doc, 60);
        const Scene &scene = doc.scene();
        Renderer::Options opt;
        opt.showInvisible = true;
        opt.drawBackground = false; // Painted unbanded first, as the canvas does
        if (lightTable) {
            opt.focusLayer = doc.currentLayerUid();
            opt.otherLayersOpacity = 0.4;
        }
        QVERIFY(Renderer::canRenderInBands(scene, opt));

        const QSize size(997, 601); // Odd sizes: bands do not divide evenly
        const QRectF cam = scene.cameraRect();
        QTransform xf;
        xf.translate(size.width() / 2.0, size.height() / 2.0);
        xf.scale(size.width() / cam.width() * 0.9, size.width() / cam.width() * 0.9);
        xf.rotate(7);
        xf.translate(-cam.center().x(), -cam.center().y());
        auto paint = [&](QPainter &p) {
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            p.setTransform(xf);
            Renderer::drawStage(p, scene, 0, opt);
        };

        auto background = [&](QImage &img) {
            QPainter p(&img);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setTransform(xf);
            p.fillRect(cam, scene.backgroundColor);
        };
        QImage serial = newImage(size, dpr);
        background(serial);
        {
            QPainter p(&serial);
            paint(p);
        }
        for (int round = 0; round < 3; ++round) { // Repeat to shake out races
            QImage banded = newImage(size, dpr);
            background(banded);
            QVERIFY(Renderer::renderInBands(banded, scene, 0, paint));
            if (qEnvironmentVariableIsSet("WP_DUMP")) {
                serial.save(qEnvironmentVariable("WP_DUMP") + QStringLiteral("/serial.png"));
                banded.save(qEnvironmentVariable("WP_DUMP") + QStringLiteral("/banded.png"));
            }
            // Strokes and fills match exactly. Images drawn under rotation go
            // through Qt's convex rasteriser, whose edge coverage a clip can
            // nudge by a few levels: allow that on a few pixels, but no seams.
            const ImageDiff d = compareImages(serial, banded);
            QVERIFY2(d.maxChannel <= 8 && d.pixels * 2000 <= serial.width() * serial.height()
                    && d.worstRow * 20 <= serial.width(),
                qPrintable(QStringLiteral("%1 pixels differ, max %2, worst row %3")
                        .arg(d.pixels)
                        .arg(d.maxChannel)
                        .arg(d.worstRow)));
        }
    }

    void runCacheMatchesDirectRendering()
    {
        Document doc;
        fillCut(doc, 120, 10);
        const QVector<Layer *> layers = doc.scene().drawingLayers();
        doc.setCurrentLayer(layers[70]->uid);
        CanvasView canvas(&doc);
        canvas.resize(900, 560);
        auto renderBoth = [&](QImage &cached, QImage &direct) {
            LayerRunCache::setEnabled(true);
            canvas.invalidate();
            cached = canvas.grab().toImage();
            {
                RunCacheOff off;
                canvas.invalidate();
                direct = canvas.grab().toImage();
            }
        };
        auto check = [&](const char *what) {
            QImage cached, direct;
            renderBoth(cached, direct);
            const ImageDiff d = compareImages(cached, direct);
            // Compositing a pre-rendered run rounds 8-bit channels slightly
            // differently from drawing its layers one by one.
            QVERIFY2(d.maxChannel <= 3,
                qPrintable(QStringLiteral("%1: %2 pixels differ, max %3")
                        .arg(QLatin1String(what))
                        .arg(d.pixels)
                        .arg(d.maxChannel)));
        };
        for (int frame : { 0, 1, 5, 12 }) {
            doc.setCurrentFrame(frame);
            check("frame");
        }
        // Light table: other layers dimmed, depends on the current layer.
        ViewOptions view = doc.viewOptions();
        view.lightTable = true;
        view.lightTableOpacity = 0.35;
        doc.setViewOptions(view);
        check("light table");
        doc.setCurrentLayer(layers[20]->uid);
        check("light table, other layer");
        view.lightTable = false;
        doc.setViewOptions(view);

        // Editing a cached (not current) layer shows at once.
        Layer *edited = layers[30];
        QVERIFY(edited->uid != doc.currentLayerUid());
        Drawing *d = edited->drawingAt(doc.currentFrame());
        QVERIFY(d);
        d->layer(ArtLayer::Line).strokes.push_back(strokeAt(-100, doc.currentColor()));
        doc.notifyDrawingChanged(edited->uid, d->name);
        check("after editing a cached layer");
        // Hiding a layer.
        layers[40]->visible = false;
        doc.notifyLayerChanged(layers[40]->uid);
        check("after hiding a layer");
        // Moving a group.
        Layer *group = layers[4]->parent;
        QVERIFY(group && group->isContainer() && group != doc.scene().root.get());
        group->transform.channel(Channel::PosY).setBaseValue(60);
        doc.notifyLayerChanged(group->uid);
        check("after moving a group");
    }

    void runCacheKeepsCompositedGroupsWhole()
    {
        // A multiply group at 50% holding A, four hidden layers, then B, with A
        // and B overlapping. The group must be composited once, as a whole:
        // its hidden layers must not form a cached run that splits it.
        Document doc;
        const int last = doc.scene().frameCount - 1;
        Layer *base = doc.addLayer(LayerType::Drawing, QStringLiteral("base"));
        Layer *group = doc.addLayer(LayerType::Group, QStringLiteral("multiply"));
        group->blend = BlendMode::Multiply;
        group->transform.channel(Channel::Opacity).setBaseValue(50);
        // A mid-tone swatch: multiplying it twice is visibly darker.
        ColorId tone = 0;
        for (const Swatch &sw : doc.scene().palettes.palettes[0].swatches)
            if (sw.type == Swatch::Type::Solid && sw.color.lightness() > 120
                && sw.color.lightness() < 200 && sw.color.alpha() == 255)
                tone = sw.id;
        QVERIFY(tone);
        auto addFilled = [&](Uid parent, double x) {
            Layer *l = doc.addLayer(LayerType::Drawing, {}, parent);
            const QString name = doc.createDrawing(l->uid, 0);
            doc.exposeDrawing(l->uid, 0, last, name);
            FillRegion f;
            f.uid = newUid();
            f.color = tone;
            QPainterPath path;
            path.addRect(QRectF(x, -200, 500, 400));
            f.path = path;
            l->findDrawing(name)->layer(ArtLayer::Colour).fills.push_back(f);
            return l;
        };
        addFilled(base->uid, -600);
        // Children are stored front to back: B, hidden x4, A.
        addFilled(group->uid, -300); // A (back)
        for (int i = 0; i < 4; ++i)
            addFilled(group->uid, 0)->visible = false;
        addFilled(group->uid, -100); // B (front)
        // Current layer outside (in front of) the group, so the view is split.
        Layer *top = doc.addLayer(
            LayerType::Drawing, QStringLiteral("top"), doc.scene().root->uid, 0);
        doc.setCurrentLayer(top->uid);
        doc.notifyLayersChanged();

        {
            LayerRunCache probe;
            for (const LayerRunCache::Leaf &leaf : probe.leaves(doc))
                QVERIFY(!leaf.cacheable || leaf.layer->parent != group);
        }
        CanvasView canvas(&doc);
        canvas.resize(800, 500);
        LayerRunCache::setEnabled(true);
        canvas.invalidate();
        const QImage cached = canvas.grab().toImage();
        QImage direct;
        {
            RunCacheOff off;
            canvas.invalidate();
            direct = canvas.grab().toImage();
        }
        const ImageDiff d = compareImages(cached, direct);
        QVERIFY2(d.maxChannel <= 3,
            qPrintable(QStringLiteral("%1 pixels differ, max %2").arg(d.pixels).arg(d.maxChannel)));
    }

    void panShowsMovedImagesThenRefines()
    {
        Document doc;
        fillCut(doc, 600, 20);
        doc.setCurrentLayer(doc.scene().drawingLayers()[300]->uid);
        CanvasView canvas(&doc);
        canvas.resize(1280, 720);
        (void)canvas.grab();
        QElapsedTimer t;
        canvas.zoomIn(); // A new view: no cached run fits it
        canvas.invalidate(); // Render now instead of previewing
        t.start();
        (void)canvas.grab();
        const qint64 fullMs = t.restart();

        // Panning shows the cached images moved along at once.
        canvas.panBy(QPointF(40, 25));
        t.restart();
        const QImage preview = canvas.grab().toImage();
        const qint64 previewMs = t.elapsed();
        qInfo("600 layers: pan preview %lld ms, full render %lld ms", previewMs, fullMs);
        QVERIFY2(wptest::cheaperBy(double(previewMs), std::max<double>(fullMs, wptest::perfLimitMs(15)), 3),
            qPrintable(QStringLiteral("%1 ms vs %2 ms").arg(previewMs).arg(fullMs)));

        // Once the view rests it is rendered properly, like a fresh render.
        QTest::qWait(300);
        const QImage refined = canvas.grab().toImage();
        canvas.invalidate();
        const QImage fresh = canvas.grab().toImage();
        QCOMPARE(compareImages(refined, fresh).pixels, 0);
        // A whole-pixel pan moves the picture without changing it: the
        // preview matches the proper render except at the uncovered edges.
        const ImageDiff d = compareImages(preview, refined);
        QVERIFY2(d.pixels * 10 <= preview.width() * preview.height(),
            qPrintable(QStringLiteral("%1 pixels differ").arg(d.pixels)));
    }

    void newDocumentNeverShowsTheOldOne()
    {
        Document doc;
        fillCut(doc, 20, 0);
        CanvasView canvas(&doc);
        canvas.resize(640, 400);
        (void)canvas.grab();
        doc.resetScene(Scene::createDefault());
        const QImage after = canvas.grab().toImage();
        canvas.invalidate();
        QCOMPARE(compareImages(after, canvas.grab().toImage()).pixels, 0);
    }

    void cacheVerifierFindsNoMismatchInNormalUse()
    {
        CanvasView::setCacheVerification(true);
        auto off = qScopeGuard([] { CanvasView::setCacheVerification(false); });
        const int before = CanvasView::cacheMismatches();
        Document doc;
        fillCut(doc, 120, 10);
        const QVector<Layer *> layers = doc.scene().drawingLayers();
        layers[3]->effects = { LayerEffect::create(LayerEffect::Type::Glow) };
        doc.setCurrentLayer(layers[60]->uid);
        CanvasView canvas(&doc);
        canvas.resize(800, 500);
        for (int f : { 0, 1, 2, 1, 0, 5 }) { // Frame cache and run cache hits
            doc.setCurrentFrame(f);
            (void)canvas.grab();
        }
        // Edit the current layer, then a cached one; hide one; move the view.
        DrawingEdit edit(&doc);
        QVERIFY(edit.begin());
        edit.art().strokes.push_back(strokeAt(10, doc.currentColor()));
        edit.touch();
        (void)canvas.grab();
        edit.commit(QStringLiteral("stroke"));
        (void)canvas.grab();
        Drawing *d = layers[20]->drawingAt(doc.currentFrame());
        d->layer(ArtLayer::Line).strokes.push_back(strokeAt(-60, doc.currentColor()));
        doc.notifyDrawingChanged(layers[20]->uid, d->name);
        (void)canvas.grab();
        layers[33]->visible = false;
        doc.notifyLayerChanged(layers[33]->uid);
        (void)canvas.grab();
        doc.undoStack()->undo();
        (void)canvas.grab();
        canvas.zoomIn();
        canvas.invalidate();
        (void)canvas.grab();
        // Switching the current layer keeps the cached frames (the picture
        // does not depend on it here); flipping frames must still be right.
        doc.setCurrentLayer(layers[90]->uid);
        (void)canvas.grab();
        for (int f : { 1, 0, 2 }) {
            doc.setCurrentFrame(f);
            (void)canvas.grab();
        }
        QCOMPARE(CanvasView::cacheMismatches(), before);

        // The verifier does catch a change that skipped the Document.
        Drawing *stale = layers[25]->drawingAt(doc.currentFrame());
        stale->layer(ArtLayer::Line).strokes.push_back(strokeAt(120, doc.currentColor()));
        doc.setCurrentFrame(doc.currentFrame() == 0 ? 1 : 0); // Served from caches
        QTest::ignoreMessage(QtWarningMsg,
            QRegularExpression(QStringLiteral("WIDERPRO_VERIFY_CACHES.*")));
        (void)canvas.grab();
        QVERIFY(CanvasView::cacheMismatches() > before);
    }

    void blendModesAboveTheCurrentLayerRenderCorrectly_data()
    {
        QTest::addColumn<int>("where"); // 0: current layer, 1: above it
        QTest::addColumn<int>("blend");
        QTest::newRow("current multiply") << 0 << int(BlendMode::Multiply);
        QTest::newRow("above multiply") << 1 << int(BlendMode::Multiply);
        QTest::newRow("above screen") << 1 << int(BlendMode::Screen);
        QTest::newRow("current hue") << 0 << int(BlendMode::Hue);
        QTest::newRow("above subtract") << 1 << int(BlendMode::Subtract);
    }

    void blendModesAboveTheCurrentLayerRenderCorrectly()
    {
        // A Multiply/Screen layer blends with everything below it. The split
        // caches render the current layer and the layers above it on their
        // own transparent images, which must not change the picture.
        QFETCH(int, where);
        QFETCH(int, blend);
        CanvasView::setCacheVerification(true);
        auto off = qScopeGuard([] { CanvasView::setCacheVerification(false); });
        const int before = CanvasView::cacheMismatches();
        Document doc;
        const int last = doc.scene().frameCount - 1;
        ColorId tone = 0;
        for (const Swatch &sw : doc.scene().palettes.palettes[0].swatches)
            if (sw.type == Swatch::Type::Solid && sw.color.lightness() > 120
                && sw.color.lightness() < 200 && sw.color.alpha() == 255)
                tone = sw.id;
        auto addFilled = [&](double x) {
            Layer *l = doc.addLayer(LayerType::Drawing, {}, doc.scene().root->uid, 0);
            const QString name = doc.createDrawing(l->uid, 0);
            doc.exposeDrawing(l->uid, 0, last, name);
            FillRegion f;
            f.uid = newUid();
            f.color = tone;
            QPainterPath path;
            path.addRect(QRectF(x, -200, 500, 400));
            f.path = path;
            l->findDrawing(name)->layer(ArtLayer::Colour).fills.push_back(f);
            return l;
        };
        addFilled(-500); // Back
        Layer *current = addFilled(-300);
        Layer *top = addFilled(-100); // Front
        (where == 0 ? current : top)->blend = BlendMode(blend);
        doc.setCurrentLayer(current->uid);
        doc.notifyLayersChanged();
        CanvasView canvas(&doc);
        canvas.resize(800, 500);
        (void)canvas.grab();
        QCOMPARE(CanvasView::cacheMismatches(), before);
    }

    void adjustmentLayersStayCorrectWithCaches()
    {
        // An adjustment layer blurs everything below it in its parent; with
        // the run cache in use (unsplit view), its siblings must never be
        // cached apart from it, even after it is shown or hidden.
        CanvasView::setCacheVerification(true);
        auto off = qScopeGuard([] { CanvasView::setCacheVerification(false); });
        const int before = CanvasView::cacheMismatches();
        Document doc;
        fillCut(doc, 40, 0);
        const QVector<Layer *> layers = doc.scene().drawingLayers();
        Layer *adj = doc.addLayer(LayerType::Adjustment, {}, doc.scene().root->uid, 5);
        adj->effects = { LayerEffect::create(LayerEffect::Type::Blur) };
        doc.setCurrentLayer(layers[30]->uid);
        doc.notifyLayersChanged();
        CanvasView canvas(&doc);
        canvas.resize(700, 440);
        (void)canvas.grab();
        adj->visible = false;
        doc.notifyLayerChanged(adj->uid); // Scoped to the adjustment layer
        (void)canvas.grab();
        adj->visible = true;
        doc.notifyLayerChanged(adj->uid);
        (void)canvas.grab();
        doc.setCurrentFrame(1);
        (void)canvas.grab();
        QCOMPARE(CanvasView::cacheMismatches(), before);
    }

    void runCacheFollowsRarelyChangingCels()
    {
        // Background layers that change cel once in the cut are cached, one
        // image per stretch; a layer animated on twos is drawn every frame.
        Document doc;
        fillCut(doc, 60, 0);
        const QVector<Layer *> layers = doc.scene().drawingLayers();
        const int last = doc.scene().frameCount - 1;
        auto swapCelAt = [&](Layer *l, int from, double y) {
            const QString name = doc.createDrawing(l->uid, from);
            doc.exposeDrawing(l->uid, from, last, name);
            l->findDrawing(name)->layer(ArtLayer::Line)
                .strokes.push_back(strokeAt(y, doc.currentColor()));
        };
        for (int i : { 5, 6, 7, 8, 9 })
            swapCelAt(layers[i], 24, 200 - i * 9.0); // A BG change at frame 24
        for (int f = 0; f <= last; f += 2) // On twos
            swapCelAt(layers[30], f, (f % 4) ? 100.0 : -100.0);
        doc.notifyLayersChanged();

        LayerRunCache probe;
        QHash<const Layer *, bool> cacheable;
        for (const LayerRunCache::Leaf &leaf : probe.leaves(doc))
            cacheable.insert(leaf.layer, leaf.cacheable);
        QVERIFY(cacheable.value(layers[5]));
        QVERIFY(!cacheable.value(layers[30]));
        // A one-frame blink: a cached run would be re-rendered twice for it.
        swapCelAt(layers[12], 10, 50);
        swapCelAt(layers[12], 11, -50);
        doc.notifyLayersChanged();
        for (const LayerRunCache::Leaf &leaf : probe.leaves(doc))
            if (leaf.layer == layers[12])
                QVERIFY(!leaf.cacheable);

        doc.setCurrentLayer(layers[45]->uid);
        CanvasView canvas(&doc);
        canvas.resize(900, 560);
        for (int frame : { 3, 20, 24, 30, 3 }) {
            doc.setCurrentFrame(frame);
            LayerRunCache::setEnabled(true);
            canvas.invalidate();
            const QImage cached = canvas.grab().toImage();
            QImage direct;
            {
                RunCacheOff off;
                canvas.invalidate();
                direct = canvas.grab().toImage();
            }
            const ImageDiff d = compareImages(cached, direct);
            QVERIFY2(d.maxChannel <= 3,
                qPrintable(QStringLiteral("frame %1: %2 pixels differ, max %3")
                        .arg(frame)
                        .arg(d.pixels)
                        .arg(d.maxChannel)));
        }
    }

    void runCacheKeepsLayersWithStillEffects()
    {
        Document doc;
        fillCut(doc, 200, 10);
        const QVector<Layer *> layers = doc.scene().drawingLayers();
        // Satsuei-style layers: blurred background, glow, drop shadow.
        layers[2]->effects = { LayerEffect::create(LayerEffect::Type::Blur) };
        layers[13]->effects = { LayerEffect::create(LayerEffect::Type::Glow) };
        layers[27]->effects = { LayerEffect::create(LayerEffect::Type::DropShadow),
            LayerEffect::create(LayerEffect::Type::Diffusion) };
        LayerEffect grain = LayerEffect::create(LayerEffect::Type::FilmGrain);
        grain.params[QStringLiteral("animated")] = true;
        layers[44]->effects = { grain };
        LayerEffect stillGrain = grain;
        stillGrain.params[QStringLiteral("animated")] = false;
        layers[57]->effects = { stillGrain };
        LayerEffect offGrain = grain;
        offGrain.enabled = false;
        layers[61]->effects = { offGrain };
        doc.notifyLayersChanged();

        LayerRunCache probe;
        QHash<const Layer *, bool> cacheable;
        for (const LayerRunCache::Leaf &leaf : probe.leaves(doc))
            cacheable.insert(leaf.layer, leaf.cacheable);
        QVERIFY(cacheable.value(layers[2]));
        QVERIFY(cacheable.value(layers[13]));
        QVERIFY(cacheable.value(layers[27]));
        QVERIFY(!cacheable.value(layers[44])); // Grain changes every frame
        QVERIFY(cacheable.value(layers[57]));
        QVERIFY(cacheable.value(layers[61])); // Disabled effects do not count

        doc.setCurrentLayer(layers[100]->uid);
        CanvasView canvas(&doc);
        canvas.resize(900, 560);
        CanvasView::setFrameCacheEnabled(false);
        auto restore = qScopeGuard([] { CanvasView::setFrameCacheEnabled(true); });
        for (int frame : { 0, 1, 2 }) {
            doc.setCurrentFrame(frame);
            LayerRunCache::setEnabled(true);
            canvas.invalidate();
            const QImage cached = canvas.grab().toImage();
            QImage direct;
            {
                RunCacheOff off;
                canvas.invalidate();
                direct = canvas.grab().toImage();
            }
            const ImageDiff d = compareImages(cached, direct);
            QVERIFY2(d.maxChannel <= 3,
                qPrintable(QStringLiteral("frame %1: %2 pixels differ, max %3")
                        .arg(frame)
                        .arg(d.pixels)
                        .arg(d.maxChannel)));
        }

        // Frame changes skip the effect layers' blurs now.
        (void)canvas.grab();
        auto frameChanges = [&]() {
            QElapsedTimer t;
            t.start();
            for (int f = 1; f <= 4; ++f) {
                doc.setCurrentFrame(f % 2);
                (void)canvas.grab();
            }
            return t.elapsed() / 4;
        };
        const qint64 cachedMs = frameChanges();
        qint64 directMs;
        {
            RunCacheOff off;
            directMs = frameChanges();
        }
        qInfo("200 layers with effect layers: frame change %lld ms cached, %lld ms direct",
            cachedMs, directMs);
    }

    void framesSeenBeforeAreInstant()
    {
        Document doc;
        fillCut(doc, 300, 2); // Half of the layers change: the run cache helps little
        const QVector<Layer *> layers = doc.scene().drawingLayers();
        doc.setCurrentLayer(layers[150]->uid);
        CanvasView canvas(&doc);
        canvas.resize(1000, 600);
        (void)canvas.grab();
        auto flip = [&](QVector<QImage> *shots) {
            QElapsedTimer t;
            t.start();
            for (int f = 0; f < 6; ++f) {
                doc.setCurrentFrame(f);
                const QImage shot = canvas.grab().toImage();
                if (shots)
                    shots->push_back(shot);
            }
            return t.elapsed();
        };
        QVector<QImage> first, second;
        const qint64 firstMs = flip(&first);
        const qint64 secondMs = flip(&second);
        qInfo("300 layers, half changing, 6 frames: first pass %lld ms, again %lld ms", firstMs,
            secondMs);
        QVERIFY2(wptest::cheaperBy(double(secondMs), std::max<double>(firstMs, wptest::perfLimitMs(15)), 3),
            qPrintable(QStringLiteral("%1 ms vs %2 ms").arg(secondMs).arg(firstMs)));
        for (int f = 0; f < 6; ++f)
            QCOMPARE(compareImages(first[f], second[f]).pixels, 0);

        // An edit outdates every cached frame.
        Drawing *d = layers[10]->drawingAt(3);
        QVERIFY(d);
        d->layer(ArtLayer::Line).strokes.push_back(strokeAt(150, doc.currentColor()));
        doc.notifyDrawingChanged(layers[10]->uid, d->name);
        QVector<QImage> after;
        flip(&after);
        CanvasView::setFrameCacheEnabled(false);
        QVector<QImage> direct;
        flip(&direct);
        CanvasView::setFrameCacheEnabled(true);
        for (int f = 0; f < 6; ++f)
            QCOMPARE(compareImages(after[f], direct[f]).pixels, 0);
    }

    void frameChangeReusesStaticRuns()
    {
        Document doc;
        fillCut(doc, 600, 20); // 5% of the layers change
        doc.setCurrentLayer(doc.scene().drawingLayers()[300]->uid);
        CanvasView canvas(&doc);
        canvas.resize(1280, 720);
        CanvasView::setFrameCacheEnabled(false); // Measure the run cache alone
        auto restore = qScopeGuard([] { CanvasView::setFrameCacheEnabled(true); });
        (void)canvas.grab(); // Fill the run cache
        auto frameChanges = [&]() {
            QElapsedTimer t;
            t.start();
            for (int f = 1; f <= 6; ++f) {
                doc.setCurrentFrame(f % 3);
                (void)canvas.grab();
            }
            return t.elapsed() / 6;
        };
        const qint64 cachedMs = frameChanges();
        qint64 directMs;
        {
            RunCacheOff off;
            directMs = frameChanges();
        }
        qInfo("600 layers, 5%% changing: frame change %lld ms with run cache, %lld ms without",
            cachedMs, directMs);
        QVERIFY2(wptest::cheaperBy(double(cachedMs), std::max<double>(directMs, wptest::perfLimitMs(20)), 2),
            qPrintable(QStringLiteral("%1 ms vs %2 ms").arg(cachedMs).arg(directMs)));
    }

    void bandingIsRefusedForOffscreenLayers()
    {
        Document doc;
        fill(doc, 4);
        Scene &scene = doc.scene();
        Renderer::Options opt;
        QVERIFY(Renderer::canRenderInBands(scene, opt));

        Layer *l = scene.drawingLayers().at(1);
        l->blend = BlendMode::Multiply;
        QVERIFY(!Renderer::canRenderInBands(scene, opt));
        // A layer the filter leaves out does not count.
        opt.filter = [l](const Layer &x) { return &x != l; };
        QVERIFY(Renderer::canRenderInBands(scene, opt));
        opt.filter = nullptr;
        l->blend = BlendMode::Normal;

        l->effects.push_back(LayerEffect::create(LayerEffect::Type::Blur));
        QVERIFY(!Renderer::canRenderInBands(scene, opt));
        opt.applyEffects = false;
        QVERIFY(Renderer::canRenderInBands(scene, opt));
        opt.applyEffects = true;
        l->effects.clear();

        Layer *gen = doc.addLayer(LayerType::Generator);
        QVERIFY(!Renderer::canRenderInBands(scene, opt));
        gen->visible = false;
        QVERIFY(Renderer::canRenderInBands(scene, opt));

        Layer *adj = doc.addLayer(LayerType::Adjustment);
        adj->effects.push_back(LayerEffect::create(LayerEffect::Type::Blur));
        QVERIFY(!Renderer::canRenderInBands(scene, opt));
    }

    void bandedFullRenderTiming() // Reports timings; speed is not asserted (noisy CI)
    {
        Document doc;
        fill(doc, 600);
        const Scene &scene = doc.scene();
        Renderer::Options opt;
        opt.drawBackground = false;
        auto paint = [&](QPainter &p) {
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setTransform(QTransform::fromTranslate(640, 360));
            Renderer::drawStage(p, scene, 0, opt);
        };
        QImage img = newImage(QSize(1280, 720), 1.0);
        { // Warm the serial and the per-task caches first.
            QPainter p(&img);
            paint(p);
        }
        QVERIFY(Renderer::renderInBands(img, scene, 0, paint));
        QVERIFY(Renderer::renderInBands(img, scene, 0, paint));
        QElapsedTimer t;
        t.start();
        {
            QPainter p(&img);
            paint(p);
        }
        const qint64 serialMs = t.restart();
        QVERIFY(Renderer::renderInBands(img, scene, 0, paint));
        const qint64 bandedMs = t.elapsed();
        qInfo("600 layers full render: serial %lld ms, banded %lld ms on %d threads", serialMs,
            bandedMs, Renderer::renderThreadPool()->maxThreadCount());
    }

    void splitCacheMatchesFullRender()
    {
        Document doc;
        fill(doc, 40);
        // Pick a layer in the middle as the current one.
        const QVector<Layer *> layers = doc.scene().drawingLayers();
        doc.setCurrentLayer(layers[20]->uid);

        CanvasView canvas(&doc);
        canvas.resize(800, 500);
        (void)canvas.grab(); // first full render

        DrawingEdit edit(&doc);
        QVERIFY(edit.begin());
        edit.art().strokes.push_back(strokeAt(120, doc.currentColor()));
        edit.commit("stroke");

        const QImage partial = canvas.grab().toImage();
        canvas.invalidate();
        const QImage full = canvas.grab().toImage();
        QCOMPARE(partial, full);
    }

    void editingCurrentLayerIsFast()
    {
        Document doc;
        fill(doc, 600);
        const QVector<Layer *> layers = doc.scene().drawingLayers();
        doc.setCurrentLayer(layers[300]->uid);

        CanvasView canvas(&doc);
        canvas.resize(1280, 720);
        QElapsedTimer t;
        t.start();
        (void)canvas.grab();
        const qint64 fullMs = t.elapsed();

        DrawingEdit edit(&doc);
        QVERIFY(edit.begin());
        qint64 partialMs = 0;
        for (int i = 0; i < 10; ++i) {
            edit.art().strokes.push_back(strokeAt(-300 + i * 30, doc.currentColor()));
            edit.touch(); // what tools do while drawing
            t.restart();
            (void)canvas.grab();
            partialMs += t.elapsed();
        }
        edit.commit("strokes");
        partialMs /= 10;
        qInfo("600 layers: full render %lld ms, current-layer update %lld ms", fullMs, partialMs);
        // The current-layer update must be much cheaper than a full render.
        QVERIFY2(wptest::cheaperBy(double(partialMs), std::max<double>(fullMs, wptest::perfLimitMs(9)), 3),
            qPrintable(QStringLiteral("partial %1 ms vs full %2 ms").arg(partialMs).arg(fullMs)));
    }
};

QTEST_MAIN(TestCanvas)
#include "tst_canvas.moc"
