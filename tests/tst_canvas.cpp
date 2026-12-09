// Canvas rendering: the split caches (below / current / above) must show
// exactly what a full re-render shows, and edits on the current layer must
// not re-render the whole stage.

#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "render/Renderer.h"
#include "tools/ToolSupport.h"

#include <QElapsedTimer>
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
            d->layer(ArtLayer::Underlay).bitmap.image = img;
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
        QVERIFY2(partialMs * 3 <= std::max<qint64>(fullMs, 9),
            qPrintable(QStringLiteral("partial %1 ms vs full %2 ms").arg(partialMs).arg(fullMs)));
    }
};

QTEST_MAIN(TestCanvas)
#include "tst_canvas.moc"
