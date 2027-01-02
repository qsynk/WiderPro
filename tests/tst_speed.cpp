// How fast the canvas is where a slow computer feels it: drawing on layers that
// are mixed with others, moving around big projects and playing. Each number is
// a limit here, so that it stays. docs/PERF-PLAN.md has the table; run with -v2
// or read the qInfo lines.

#include "PerfSupport.h"

#include "app/MainWindow.h"
#include "canvas/CanvasView.h"
#include "canvas/FrameStore.h"
#include "core/Document.h"
#include "panels/navigator/NavigatorPanel.h"
#include "render/MachineMemory.h"
#include "tools/ToolManager.h"
#include "tools/drawing/PencilTool.h"

#include <QApplication>
#include <QPainter>
#include <QPointingDevice>
#include <QTabletEvent>
#include <QThread>
#include <QTest>
#include <QUndoStack>

#include <algorithm>
#include <cmath>

using namespace wp;

namespace {

const QPointingDevice &stylus()
{
    static const QPointingDevice device(QStringLiteral("test pen"), 1, QInputDevice::DeviceType::Stylus,
        QPointingDevice::PointerType::Pen,
        QInputDevice::Capability::Position | QInputDevice::Capability::Pressure, 1, 2);
    return device;
}

void pen(QWidget *w, QEvent::Type type, const QPointF &at, double pressure, quint64 ms)
{
    const bool up = type == QEvent::TabletRelease;
    QTabletEvent e(type, &stylus(), at, w->mapToGlobal(at), pressure, 0, 0, 0, 0, 0, Qt::NoModifier,
        type == QEvent::TabletMove ? Qt::NoButton : Qt::LeftButton, up ? Qt::NoButton : Qt::LeftButton);
    e.setTimestamp(ms);
    QApplication::sendEvent(w, &e);
}

void show()
{
    QApplication::sendPostedEvents(nullptr, QEvent::UpdateRequest);
}

double median(QVector<double> v)
{
    std::sort(v.begin(), v.end());
    return v.isEmpty() ? 0 : v[v.size() / 2];
}

// Four painted bitmap layers at 4K; the second is drawn on.
QVector<Uid> setUp(Document &doc)
{
    const int width = 3840, height = 2160;
    doc.setSceneSettings(width, height, 24, 1, Qt::white);
    QVector<Uid> ids { doc.currentLayerUid() };
    while (ids.size() < 4)
        ids << doc.addLayer(LayerType::Drawing)->uid;
    for (int i = 0; i < ids.size(); ++i) {
        const QString name = doc.createDrawing(ids[i], 0);
        Layer *l = doc.scene().findLayer(ids[i]);
        l->artMode.fill(ArtMode::Bitmap);
        BitmapCanvas &b = l->drawings.at(name).layer(ArtLayer::Line).bitmap;
        b.ensureCovers(QRectF(-width / 2.0, -height / 2.0, width, height));
        QPainter p(&b.edit());
        p.fillRect(QRectF(width / 4.0 + i * 300, height / 4.0 + i * 150, 800, 500),
            QColor(60 * i, 120, 200, 140));
    }
    doc.setCurrentArtLayer(ArtLayer::Line);
    doc.setCurrentLayer(ids[1]);
    doc.notifyLayersChanged();
    return ids;
}

// `layers` layers with a few drawn lines each, as a big cut has.
void setUpLines(Document &doc, int width, int height, int layers)
{
    doc.setSceneSettings(width, height, 24, 1, Qt::white);
    if (height > 3 * width)
        doc.setProjectKind(ProjectKind::Webtoon);
    QVector<Uid> ids { doc.currentLayerUid() };
    while (ids.size() < layers)
        ids << doc.addLayer(LayerType::Drawing)->uid;
    for (int i = 0; i < ids.size(); ++i) {
        const QString name = doc.createDrawing(ids[i], 0);
        Drawing &d = doc.scene().findLayer(ids[i])->drawings.at(name);
        for (int k = 0; k < 4; ++k) {
            VectorStroke stroke;
            stroke.uid = newUid();
            stroke.width = 6;
            const double x = ((i * 137 + k * 911) % width) - width / 2.0;
            const double y = ((i * 71 + k * 1733) % height) - height / 2.0;
            for (int n = 0; n < 12; ++n)
                stroke.points.push_back({ { x + n * 14, y + 60 * std::sin(n * 0.6 + k) }, 1.0 });
            d.layer(ArtLayer::Line).strokes.push_back(stroke);
        }
    }
    doc.setCurrentLayer(ids[ids.size() / 2]);
    doc.notifyLayersChanged();
}

// `layers` layers of bitmap cels, each changing its drawing every second
// frame: flat shapes with lines round them, as cels have.
void setUpCels(Document &doc, int layers, int drawings, int frames)
{
    doc.setSceneSettings(1920, 1080, 24, frames, Qt::white);
    QVector<Uid> ids { doc.currentLayerUid() };
    while (ids.size() < layers)
        ids << doc.addLayer(LayerType::Drawing)->uid;
    for (int i = 0; i < ids.size(); ++i) {
        QVector<QString> names;
        for (int d = 0; d < drawings; ++d) {
            const QString name = doc.createDrawing(ids[i], d * 2);
            names << name;
            BitmapCanvas &b
                = doc.scene().findLayer(ids[i])->drawings.at(name).layer(ArtLayer::Line).bitmap;
            const QPointF at((i * 173) % 1500 - 850 + d * 12, (i * 97) % 700 - 450);
            b.ensureCovers(QRectF(at, QSizeF(360, 320)));
            QPainter p(&b.edit());
            p.setRenderHint(QPainter::Antialiasing);
            p.setBrush(QColor(8 * i, 200 - 5 * i, 130 + 10 * d));
            p.setPen(QPen(Qt::black, 3));
            p.drawEllipse(QRectF(b.toPixel(at + QPointF(20, 20)), QSizeF(320, 270)));
        }
        QVector<QString> exposure;
        for (int f = 0; f < frames; ++f)
            exposure << names[(f / 2) % drawings];
        doc.setExposure(ids[i], exposure, QStringLiteral("cels"));
    }
    doc.setCurrentFrame(0);
    doc.notifyLayersChanged();
}

} // namespace

class TestSpeed : public QObject {
    Q_OBJECT

private slots:
    void drawingOnMixedLayers_data()
    {
        QTest::addColumn<int>("what");
        const char *names[] = { "plain", "glow on the layer", "mask on the layer", "multiply above",
            "clipped to the one below", "blur on a layer above" };
        for (int i = 0; i < 6; ++i)
            QTest::addRow("%s", names[i]) << i;
    }
    void drawingOnMixedLayers()
    {
        QFETCH(int, what);
        Document doc;
        const QVector<Uid> ids = setUp(doc);
        Layer *current = doc.scene().findLayer(ids[1]);
        Layer *above = nullptr;
        for (Layer *l : doc.scene().layersInOrder())
            if (l->isDrawingLayer() && l != current) {
                above = l;
                break;
            }
        switch (what) {
        case 1:
            current->effects.push_back(LayerEffect::create(LayerEffect::Type::Glow));
            break;
        case 2: {
            current->mask.emplace();
            BitmapCanvas &b = current->mask->art.bitmap;
            b.ensureCovers(QRectF(-100, -100, 200, 200));
            b.edit().fill(Qt::black);
            break;
        }
        case 3:
            above->blend = BlendMode::Multiply;
            break;
        case 4:
            current->clipToBelow = true;
            break;
        case 5:
            above->effects.push_back(LayerEffect::create(LayerEffect::Type::Blur));
            above->blend = BlendMode::Screen;
            break;
        }
        doc.notifyLayersChanged();
        CanvasView canvas(&doc);
        ToolManager tools(&doc, &canvas);
        canvas.setToolManager(&tools);
        canvas.resize(1600, 900);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        tools.setCurrentTool(QStringLiteral("pencil"));
        qobject_cast<PencilTool *>(tools.currentTool())->settings() = PencilTool::Settings();
        canvas.resetView();
        canvas.invalidate(); // As when the view has come to rest
        canvas.repaint();
        const auto at = [&](int i) {
            return QPointF(canvas.width() * (0.3 + 0.004 * i), canvas.height() * (0.5 + 0.2 * std::sin(i * 0.1)));
        };
        quint64 ms = 1000;
        pen(&canvas, QEvent::TabletPress, at(0), 0.7, ms);
        show();
        QVector<double> total;
        for (int i = 1; i <= 60; ++i) {
            QElapsedTimer t;
            t.start();
            pen(&canvas, QEvent::TabletMove, at(i), 0.7, ms += 4);
            show();
            total << t.nsecsElapsed() / 1e6;
        }
        pen(&canvas, QEvent::TabletRelease, at(60), 0.0, ms += 4);
        show();
        qInfo("sample %.2f ms (median)", median(total));
        QVERIFY2(median(total) < wptest::perfLimitMs(8), "drawing here lags");
        doc.undoStack()->setClean();
    }
    void movingAround_data()
    {
        QTest::addColumn<int>("width");
        QTest::addColumn<int>("height");
        QTest::addColumn<int>("layers");
        for (int layers : { 1, 50, 300, 1000 })
            QTest::addRow("4K %d layers", layers) << 3840 << 2160 << layers;
        QTest::addRow("strip 800x30000 50 layers") << 800 << 30000 << 50;
    }
    void movingAround()
    {
        QFETCH(int, width);
        QFETCH(int, height);
        QFETCH(int, layers);
        Document doc;
        setUpLines(doc, width, height, layers);
        CanvasView canvas(&doc);
        canvas.resize(1600, 900);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        canvas.resetView();
        canvas.invalidate();
        QElapsedTimer whole;
        whole.start();
        canvas.repaint();
        const double sharp = whole.nsecsElapsed() / 1e6;
        const auto steps = [&](const std::function<void(int)> &move) {
            QVector<double> times;
            for (int i = 0; i < 20; ++i) {
                QElapsedTimer t;
                t.start();
                move(i);
                canvas.repaint();
                times << t.nsecsElapsed() / 1e6;
            }
            std::sort(times.begin(), times.end());
            return std::pair { times[times.size() / 2], times.back() };
        };
        const auto pan = steps([&](int) { canvas.panBy({ 9, 5 }); });
        const auto zoom = steps([&](int i) { canvas.setZoom(canvas.zoom() * (i < 10 ? 1.06 : 0.95)); });
        const auto turn = steps([&](int) { canvas.setRotation(canvas.rotation() + 4); });
        qInfo("sharp %.1f ms; step median/worst: pan %.1f/%.1f  zoom %.1f/%.1f  rotate %.1f/%.1f", sharp,
            pan.first, pan.second, zoom.first, zoom.second, turn.first, turn.second);
        // 16 ms is the aim on a free core (WIDERPRO_PERF_STRICT=1 holds it).
        // Beside other tests a step takes several times as long, so the guard
        // without it only catches a view that is rendered again at each step.
        const double limit = wptest::perfStrict() ? 16 : wptest::perfLimitMs(80);
        QVERIFY2(pan.first < limit, "panning stutters");
        QVERIFY2(zoom.first < limit, "zooming stutters");
        QVERIFY2(turn.first < limit, "turning the view stutters");
    }

    // Thirty layers of bitmap cels at 1080p. The first time round, frames are
    // made ahead in the background; after that every frame is held.
    void playing()
    {
        Document doc;
        setUpCels(doc, 30, 8, 48);
        CanvasView canvas(&doc);
        canvas.resize(1600, 900);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        canvas.resetView();
        canvas.invalidate();
        canvas.repaint();
        const auto frame = [&](int f) {
            QElapsedTimer t;
            t.start();
            doc.setCurrentFrame(f);
            canvas.repaint();
            return t.nsecsElapsed() / 1e6;
        };
        QVector<double> first, again;
        for (int f = 1; f < 48; ++f)
            first << frame(f);
        // Played: the clock gives each frame its 41 ms.
        canvas.invalidate();
        canvas.repaint();
        frame(0);
        canvas.setPlaying(true, 0, 47);
        QTRY_VERIFY_WITH_TIMEOUT(canvas.cachedFrames().size() >= 47 || QThread::idealThreadCount() < 2, 20000);
        const int ready = int(canvas.cachedFrames().size());
        for (int f = 1; f < 48; ++f)
            again << frame(f);
        canvas.setPlaying(false);
        const double raw = 1600.0 * 900 * 4 * canvas.devicePixelRatioF() * canvas.devicePixelRatioF();
        qInfo("frame: drawn %.1f ms, held %.1f ms (medians); %d ready, %.2f MB each of %.1f", median(first),
            median(again), ready, canvas.cachedFrameBytes() / 1e6 / std::max(1, ready), raw / 1e6);
        QVERIFY(canvas.cachedFrameBytes() <= qsizetype(machine::frameCacheMiB()) << 20);
        QVERIFY2(median(again) < wptest::perfLimitMs(20), "a held frame is not ready for 24 a second");
    }

    // A frame made ahead is the picture a plain render gives.
    void framesMadeAheadAreRight()
    {
        if (QThread::idealThreadCount() < 2)
            QSKIP("Nothing is made ahead on one core.");
        Document doc;
        setUpCels(doc, 6, 3, 6);
        CanvasView canvas(&doc);
        canvas.resize(640, 400);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        canvas.resetView();
        canvas.invalidate();
        canvas.repaint();
        canvas.setPlaying(true, 0, 5);
        QTRY_COMPARE_WITH_TIMEOUT(canvas.cachedFrames().size(), 5, 20000);
        canvas.setPlaying(false);
        const int before = CanvasView::cacheMismatches();
        CanvasView::setCacheVerification(true);
        for (int f = 1; f < 6; ++f) {
            doc.setCurrentFrame(f);
            canvas.repaint();
        }
        CanvasView::setCacheVerification(false);
        QCOMPARE(CanvasView::cacheMismatches(), before);
        // A change drops them all: they show the old drawing.
        doc.notifyLayersChanged();
        QVERIFY(canvas.cachedFrames().isEmpty());
    }

    void packedFramesComeBackExactly()
    {
        QImage img(317, 211, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        {
            QPainter p(&img);
            p.setRenderHint(QPainter::Antialiasing);
            p.setBrush(QColor(20, 120, 220, 130));
            p.drawEllipse(QRectF(20, 30, 200, 150));
        }
        quint32 seed = 1;
        for (int y = 100; y < 130; ++y) // Noise: no runs at all
            for (int x = 0; x < img.width(); ++x)
                img.setPixel(x, y, 0xff000000u | (seed = seed * 1103515245 + 12345) >> 8);
        const FrameStore::Packed packed = FrameStore::pack(img);
        QCOMPARE(FrameStore::unpack(packed), img);
        FrameStore store(packed.data.size() * 3);
        for (int f = 0; f < 5; ++f)
            store.put(f, packed);
        QCOMPARE(store.frames().size(), 3);
        QVERIFY(!store.contains(0) && store.contains(4));
        // Playing at 3: frame 2 is needed last and goes, though it was not the
        // one used longest ago. A frame needed later than all held stays out.
        store.picture(2);
        QVERIFY(store.put(5, packed, 3, 8));
        QVERIFY(store.contains(3) && store.contains(4) && store.contains(5) && !store.contains(2));
        QVERIFY(!store.put(1, packed, 3, 8));
    }

    // Dragging a setting of a slow effect shows a coarse picture that keeps up,
    // and the sharp one when let go.
    void draggingASlowEffectStaysQuick()
    {
        Document doc;
        const QVector<Uid> ids = setUp(doc);
        LayerEffect blur = LayerEffect::create(LayerEffect::Type::SpinBlur);
        doc.scene().findLayer(ids[1])->effects.push_back(blur);
        doc.notifyLayersChanged();
        CanvasView canvas(&doc);
        canvas.resize(1600, 900);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        canvas.resetView();
        canvas.invalidate();
        QElapsedTimer t;
        t.start();
        canvas.repaint();
        const double sharp = t.nsecsElapsed() / 1e6;
        if (sharp < 60)
            QSKIP("This computer renders it whole fast enough.");
        QWidget slider;
        slider.show();
        const auto change = [&](int angle) {
            doc.modifyLayer(ids[1], QStringLiteral("angle"),
                [angle](Layer &l) { l.effects.front().params["angle"] = angle; });
        };
        QTest::mousePress(&slider, Qt::LeftButton);
        change(25);
        QVERIFY(canvas.isDraft());
        t.start();
        canvas.repaint();
        const double coarse = t.nsecsElapsed() / 1e6;
        qInfo("spin blur on the canvas: sharp %.0f ms, while dragged %.0f ms", sharp, coarse);
        QVERIFY(coarse < sharp * 0.7);
        QTest::mouseRelease(&slider, Qt::LeftButton);
        QTRY_VERIFY(!canvas.isDraft());
        const int before = CanvasView::cacheMismatches();
        CanvasView::setCacheVerification(true);
        canvas.repaint();
        CanvasView::setCacheVerification(false);
        QCOMPARE(CanvasView::cacheMismatches(), before);
        // Without a button held (a script, an undo), it is sharp at once.
        change(30);
        QVERIFY(!canvas.isDraft());
        doc.undoStack()->setClean();
    }

    // The navigator's picture waits while one draws: rendering beside the pen
    // takes a core, and shares the picture the pen writes into.
    void previewsWaitForTheHand()
    {
        MainWindow window;
        window.resize(1600, 900);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const AppContext app = window.context();
        setUp(*app.doc);
        app.tools->setCurrentTool(QStringLiteral("pencil"));
        NavigatorPanel navigator(app);
        navigator.resize(300, 300);
        navigator.show();
        QTRY_VERIFY_WITH_TIMEOUT(!navigator.thumbnail().isNull(), 5000);
        CanvasView &canvas = *app.canvas;
        canvas.resetView();
        QTest::qWait(700);
        const QImage before = navigator.thumbnail();
        const QPointF from(canvas.width() * 0.4, canvas.height() * 0.5);
        quint64 ms = 1000;
        pen(&canvas, QEvent::TabletPress, from, 0.9, ms);
        for (int i = 1; i <= 30; ++i) {
            pen(&canvas, QEvent::TabletMove, from + QPointF(6 * i, 2 * i), 0.9, ms += 4);
            QTest::qWait(20);
        }
        QVERIFY(canvas.isBusy());
        QVERIFY(navigator.thumbnail() == before);
        pen(&canvas, QEvent::TabletRelease, from + QPointF(180, 60), 0.0, ms += 4);
        QVERIFY(!canvas.isBusy());
        QTRY_VERIFY_WITH_TIMEOUT(navigator.thumbnail() != before, 5000);
        app.doc->undoStack()->setClean();
    }
};

QTEST_MAIN(TestSpeed)
#include "tst_speed.moc"
