// The time from a pen event to the changed pixels being handed to the window,
// measured through the real path: a QTabletEvent to the canvas, then the
// repaint it asked for. Also that a fast pen loses no sample.
//
// "take" is the canvas and the tool taking the sample, "show" the repaint. Run
// with -v2 or look at the qInfo lines for the table.

#include "PerfSupport.h"

#include "app/MainWindow.h"
#include "canvas/CanvasView.h"
#include "core/BrushLibrary.h"
#include "core/Document.h"
#include "render/gpu/Presentation.h"
#include "tools/BrushTool.h"
#include "tools/ToolManager.h"
#include "tools/drawing/EraserTool.h"
#include "tools/drawing/PencilTool.h"

#include <QApplication>
#include <QPainter>
#include <QPointingDevice>
#include <QScreen>
#include <QTabletEvent>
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

// Where the pen is after `i` of `n` samples: a wavy line across the middle.
QPointF along(const QWidget &w, int i, int n)
{
    const double t = double(i) / n;
    return { w.width() * (0.3 + 0.4 * t), w.height() * (0.5 + 0.25 * std::sin(t * 9)) };
}

double median(QVector<double> v)
{
    std::sort(v.begin(), v.end());
    return v.isEmpty() ? 0 : v[v.size() / 2];
}

// A document with `layers` painted layers; the one in the middle is drawn on.
void setUp(Document &doc, int width, int height, int layers, ArtMode mode)
{
    doc.setSceneSettings(width, height, 24, 1, Qt::white);
    if (height > width)
        doc.setProjectKind(ProjectKind::Webtoon);
    QVector<Uid> ids { doc.currentLayerUid() };
    while (ids.size() < layers)
        ids << doc.addLayer(LayerType::Drawing)->uid;
    for (int i = 0; i < ids.size(); ++i) {
        const QString name = doc.createDrawing(ids[i], 0);
        Layer *l = doc.scene().findLayer(ids[i]);
        l->artMode.fill(mode);
        BitmapCanvas &b = l->drawings.at(name).layer(ArtLayer::Line).bitmap;
        b.ensureCovers(QRectF(-width / 2.0, -height / 2.0, width, height));
        QPainter p(&b.image);
        p.fillRect(QRectF(i * width / 12.0, i * height / 12.0, width / 5.0, height / 5.0),
            QColor(40 * i % 255, 120, 200, 90));
    }
    doc.setCurrentArtLayer(ArtLayer::Line);
    doc.setCurrentLayer(ids[ids.size() / 2]);
    doc.notifyLayersChanged();
}

// Counts what the canvas hands to the tool.
class Probe : public Tool {
    Q_OBJECT
public:
    QString id() const override { return QStringLiteral("probe"); }
    QString name() const override { return id(); }
    Category category() const override { return Category::Utilities; }
    void press(const ToolEvent &) override { ++presses; }
    void move(const ToolEvent &e) override { moves.push_back(e.stagePos); }
    void release(const ToolEvent &) override { ++releases; }
    int presses = 0, releases = 0;
    QVector<QPointF> moves;
};

} // namespace

class TestPenLatency : public QObject {
    Q_OBJECT

private slots:
    void sampleToScreen_data()
    {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<int>("width");
        QTest::addColumn<int>("height");
        QTest::addColumn<int>("layers");
        QTest::addColumn<bool>("vector");
        const auto row = [](const char *kind, int w, int h, int layers, bool vector) {
            QTest::addRow("%s %dx%d %d layers %s", kind, w, h, layers, vector ? "vector" : "bitmap")
                << QString::fromLatin1(kind) << w << h << layers << vector;
        };
        for (const char *kind : { "pencil", "g-pen", "textured", "eraser" })
            for (const auto &size : { std::pair { 800, 3200 }, std::pair { 3840, 2160 } })
                for (int layers : { 1, 4, 9 })
                    row(kind, size.first, size.second, layers, false);
        row("pencil", 3840, 2160, 4, true);
        row("g-pen", 3840, 2160, 4, true);
    }
    void sampleToScreen()
    {
        QFETCH(QString, kind);
        QFETCH(int, width);
        QFETCH(int, height);
        QFETCH(int, layers);
        QFETCH(bool, vector);
        Document doc;
        setUp(doc, width, height, layers, vector ? ArtMode::Vector : ArtMode::Bitmap);
        CanvasView canvas(&doc);
        ToolManager tools(&doc, &canvas);
        canvas.setToolManager(&tools);
        canvas.resize(1600, 900);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        if (kind == QLatin1String("pencil") || kind == QLatin1String("eraser")) {
            tools.setCurrentTool(kind);
        } else {
            BrushLibrary::instance()->setCurrentPresetId(QStringLiteral("brush"),
                kind == QLatin1String("g-pen") ? QStringLiteral("builtin.g-pen")
                                               : QStringLiteral("builtin.charcoal"));
            tools.setCurrentTool(QStringLiteral("brush"));
        }
        QCOMPARE(tools.currentTool()->id(),
            kind == QLatin1String("pencil") || kind == QLatin1String("eraser") ? kind : QStringLiteral("brush"));
        // The tools as they come, whatever other tests left in the settings.
        if (auto *eraser = qobject_cast<EraserTool *>(tools.currentTool()))
            eraser->settings() = EraserTool::Settings();
        if (auto *pencil = qobject_cast<PencilTool *>(tools.currentTool()))
            pencil->settings() = PencilTool::Settings();
        canvas.repaint();
        show();

        constexpr int kSamples = 120; // Half a second of a 240 Hz pen
        QVector<double> take, shown, total;
        quint64 ms = 1000;
        // Pen down and pen up, a few strokes: the first of a document makes
        // caches that later ones find.
        QVector<double> downs, ups;
        for (int s = 0; s < 5; ++s) {
            const QPointF at = along(canvas, 7 * s, kSamples);
            QElapsedTimer d;
            d.start();
            pen(&canvas, QEvent::TabletPress, at, 0.6, ms += 100);
            downs << d.nsecsElapsed() / 1e6;
            show();
            for (int i = 1; i <= 6; ++i)
                pen(&canvas, QEvent::TabletMove, at + QPointF(4 * i, 2 * i), 0.6, ms += 4);
            show();
            d.start();
            pen(&canvas, QEvent::TabletRelease, at + QPointF(24, 12), 0.0, ms += 4);
            ups << d.nsecsElapsed() / 1e6;
            show();
        }
        pen(&canvas, QEvent::TabletPress, along(canvas, 0, kSamples), 0.6, ms += 100);
        show();
        for (int i = 1; i <= kSamples; ++i) {
            QElapsedTimer t;
            t.start();
            pen(&canvas, QEvent::TabletMove, along(canvas, i, kSamples), 0.6, ms += 4);
            const qint64 taken = t.nsecsElapsed();
            show();
            const qint64 all = t.nsecsElapsed();
            take << taken / 1e6;
            shown << (all - taken) / 1e6;
            total << all / 1e6;
        }
        // A 240 Hz pen on a 60 Hz screen: four samples for each repaint.
        QVector<double> frames;
        for (int i = 0; i < 30; ++i) {
            QElapsedTimer t;
            t.start();
            for (int k = 0; k < 4; ++k)
                pen(&canvas, QEvent::TabletMove, along(canvas, kSamples - i * 4 - k, kSamples), 0.6, ms += 4);
            show();
            frames << t.nsecsElapsed() / 1e6;
        }
        QElapsedTimer up;
        up.start();
        pen(&canvas, QEvent::TabletRelease, along(canvas, 0, kSamples), 0.0, ms += 4);
        show();
        const double release = up.nsecsElapsed() / 1e6;

        qInfo("take %.3f  show %.3f  sample %.3f  frame of 4 %.3f  release %.1f  down %.2f  up %.2f (ms, medians)",
            median(take), median(shown), median(total), median(frames), release, median(downs), median(ups));
        QVERIFY2(median(take) < wptest::perfLimitMs(1), "taking a sample is slow");
        // A sample, taken and shown, is our own work of under 1 ms on a quiet
        // desktop; four of them fit many times into a frame.
        QVERIFY2(median(total) < wptest::perfLimitMs(vector ? 4 : 1), "the pen lags");
        QVERIFY2(median(frames) < wptest::perfLimitMs(vector ? 8 : 3), "the pen is more than a frame behind");
        QVERIFY2(release < wptest::perfLimitMs(250), "lifting the pen stalls");
        // Neither end of a stroke depends on the size of the picture.
        QVERIFY2(median(downs) < wptest::perfLimitMs(4), "putting the pen down stalls");
        QVERIFY2(median(ups) < wptest::perfLimitMs(4), "lifting the pen stalls");
    }

    // The same in the whole program, with its panels listening to the drawing.
    void sampleInTheWholeWindow()
    {
        MainWindow window;
        window.resize(1920, 1080);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const AppContext app = window.context();
        setUp(*app.doc, 3840, 2160, 4, ArtMode::Bitmap);
        BrushLibrary::instance()->setCurrentPresetId(QStringLiteral("brush"), QStringLiteral("builtin.g-pen"));
        app.tools->setCurrentTool(QStringLiteral("brush"));
        CanvasView &canvas = *app.canvas;
        canvas.resetView();
        QTest::qWait(400);
        constexpr int kSamples = 120;
        QVector<double> total;
        quint64 ms = 1000;
        pen(&canvas, QEvent::TabletPress, along(canvas, 0, kSamples), 0.6, ms);
        show();
        for (int i = 1; i <= kSamples; ++i) {
            QElapsedTimer t;
            t.start();
            pen(&canvas, QEvent::TabletMove, along(canvas, i, kSamples), 0.6, ms += 4);
            show();
            total << t.nsecsElapsed() / 1e6;
        }
        pen(&canvas, QEvent::TabletRelease, along(canvas, kSamples, kSamples), 0.0, ms += 4);
        show();
        qInfo("take+show in the window: sample %.3f ms (median)", median(total));
        QVERIFY2(median(total) < wptest::perfLimitMs(3), "the panels slow the pen");
        app.doc->undoStack()->setClean();
    }

    // A stroke that runs off a 4K picture: the canvas under it grows.
    void leavingThePicture()
    {
        Document doc;
        setUp(doc, 3840, 2160, 1, ArtMode::Bitmap);
        CanvasView canvas(&doc);
        ToolManager tools(&doc, &canvas);
        canvas.setToolManager(&tools);
        canvas.resize(1600, 900);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        tools.setCurrentTool(QStringLiteral("pencil"));
        qobject_cast<PencilTool *>(tools.currentTool())->settings() = PencilTool::Settings();
        canvas.setZoom(0.2);
        QTest::qWait(200);
        double worst = 0;
        QVector<double> grows;
        quint64 ms = 1000;
        const QPointF from(canvas.width() / 2.0, canvas.height() / 2.0);
        pen(&canvas, QEvent::TabletPress, from, 0.6, ms);
        show();
        for (int i = 1; i <= 120; ++i) {
            const Drawing *d = doc.currentDrawing();
            const QSize before = d->art[int(ArtLayer::Line)].bitmap.image.size();
            QElapsedTimer t;
            t.start();
            pen(&canvas, QEvent::TabletMove, from + QPointF(5.0 * i, 3.0 * i), 0.6, ms += 4);
            const double took = t.nsecsElapsed() / 1e6;
            if (d->art[int(ArtLayer::Line)].bitmap.image.size() != before)
                grows << took;
            worst = std::max(worst, took);
            show();
        }
        QElapsedTimer up;
        up.start();
        pen(&canvas, QEvent::TabletRelease, from + QPointF(600, 360), 0.0, ms += 4);
        qInfo("%d grows, median %.1f ms, worst sample %.1f ms, pen up %.1f ms", int(grows.size()), median(grows),
            worst, up.nsecsElapsed() / 1e6);
        QVERIFY(!grows.isEmpty());
    }

    // With the graphics card (WP_TEST_RHI=OpenGL and a display): until the
    // changed tiles are uploaded to it.
    void sampleToGraphicsCard_data()
    {
        QTest::addColumn<int>("width");
        QTest::addRow("1600x900 view") << 1600;
        QTest::addRow("3840x2160 view") << 3840;
    }
    void sampleToGraphicsCard()
    {
        if (!qEnvironmentVariableIsSet("WP_TEST_RHI"))
            QSKIP("Set WP_TEST_RHI and run with a display.");
        QFETCH(int, width);
        Document doc;
        setUp(doc, 3840, 2160, 4, ArtMode::Bitmap);
        gpu::Options options;
        options.api = qEnvironmentVariable("WP_TEST_RHI");
        options.textureMiB = 1024;
        std::unique_ptr<gpu::Presentation> host(
            gpu::Presentation::create(nullptr, gpu::detect(), options, true));
        QVERIFY(host);
        auto *canvas = new CanvasView(&doc);
        host->attach(canvas);
        ToolManager tools(&doc, canvas);
        canvas->setToolManager(&tools);
        host->resize(width, width * 9 / 16);
        host->show();
        QVERIFY(QTest::qWaitForWindowExposed(host.get()));
        tools.setCurrentTool(QStringLiteral("pencil"));
        canvas->resetView();
        QTest::qWait(500);
        QTRY_COMPARE(host->stats().active, options.api);
        QVector<double> total;
        quint64 ms = 1000;
        pen(canvas, QEvent::TabletPress, along(*canvas, 0, 60), 0.6, ms);
        QTest::qWait(100);
        for (int i = 1; i <= 60; ++i) {
            const auto uploads = host->stats().uploads;
            QElapsedTimer t;
            t.start();
            pen(canvas, QEvent::TabletMove, along(*canvas, i, 60), 0.6, ms += 4);
            while (host->stats().uploads == uploads && t.elapsed() < 500)
                QCoreApplication::processEvents();
            total << t.nsecsElapsed() / 1e6;
        }
        pen(canvas, QEvent::TabletRelease, along(*canvas, 60, 60), 0.0, ms += 4);
        qInfo("sample until uploaded %.3f ms (median)", median(total));
    }

    // Repainting only around the pen must leave the window as a whole repaint
    // would: no stale circle, no missing piece of the line.
    void partialRepaintLooksTheSame_data()
    {
        QTest::addColumn<QString>("tool");
        QTest::addColumn<bool>("vector");
        QTest::addColumn<double>("zoom");
        for (const char *tool : { "pencil", "brush", "eraser" })
            for (bool vector : { false, true })
                for (double zoom : { 0.4, 1.0, 3.5 })
                    QTest::addRow("%s %s x%g", tool, vector ? "vector" : "bitmap", zoom)
                        << QString::fromLatin1(tool) << vector << zoom;
    }
    void partialRepaintLooksTheSame()
    {
        QFETCH(QString, tool);
        QFETCH(bool, vector);
        QFETCH(double, zoom);
        Document doc;
        setUp(doc, 640, 480, 3, vector ? ArtMode::Vector : ArtMode::Bitmap);
        CanvasView canvas(&doc);
        ToolManager tools(&doc, &canvas);
        canvas.setToolManager(&tools);
        canvas.resize(480, 360);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        BrushLibrary::instance()->setCurrentPresetId(QStringLiteral("brush"), QStringLiteral("builtin.g-pen"));
        tools.setCurrentTool(tool);
        canvas.setZoom(zoom);
        QTest::qWait(200); // The view rests
        const int before = CanvasView::cacheMismatches();
        CanvasView::setCacheVerification(true);
        const auto differing = [&]() {
            const QImage screen = canvas.screen()->grabWindow(canvas.winId()).toImage().convertToFormat(QImage::Format_RGB32);
            const QImage whole = canvas.grab().toImage().convertToFormat(QImage::Format_RGB32);
            if (screen.size() != whole.size()) {
                qWarning() << screen.size() << screen.devicePixelRatio() << whole.size() << whole.devicePixelRatio();
                return -1;
            }
            int n = 0;
            QRect where;
            for (int y = 0; y < whole.height(); ++y)
                for (int x = 0; x < whole.width(); ++x) {
                    const QRgb a = screen.pixel(x, y), b = whole.pixel(x, y);
                    if (std::max({ std::abs(qRed(a) - qRed(b)), std::abs(qGreen(a) - qGreen(b)),
                            std::abs(qBlue(a) - qBlue(b)) })
                        > 12) {
                        ++n;
                        where |= QRect(x, y, 1, 1);
                    }
                }
            if (n)
                qDebug() << "differs in" << where << "pointer" << canvas.mapToView(canvas.hoverStagePos());
            return n;
        };
        quint64 ms = 1000;
        const auto at = [&](int i) { return along(canvas, i, 60); };
        for (int i = 0; i < 5; ++i) { // Hovering
            pen(&canvas, QEvent::TabletMove, at(i * 7), 0.0, ms += 4);
            show();
        }
        QCOMPARE(differing(), 0);
        pen(&canvas, QEvent::TabletPress, at(0), 0.7, ms += 4);
        show();
        for (int i = 1; i <= 60; ++i) {
            pen(&canvas, QEvent::TabletMove, at(i), 0.3 + 0.6 * (i % 7) / 7.0, ms += 4);
            show();
            if (i % 20 == 0)
                QCOMPARE(differing(), 0);
        }
        pen(&canvas, QEvent::TabletRelease, at(60), 0.0, ms += 4);
        show();
        QCOMPARE(differing(), 0);
        CanvasView::setCacheVerification(false);
        QCOMPARE(CanvasView::cacheMismatches(), before);
    }

    // Every sample of a pen far faster than the screen reaches the tool, in order.
    void noSampleIsLost()
    {
        Document doc;
        setUp(doc, 800, 3200, 1, ArtMode::Bitmap);
        CanvasView canvas(&doc);
        ToolManager tools(&doc, &canvas);
        canvas.setToolManager(&tools);
        canvas.resize(800, 600);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        Probe probe;
        probe.setContext(&doc, &canvas, &tools);
        tools.setCurrentTool(&probe);
        constexpr int kSamples = 1000;
        pen(&canvas, QEvent::TabletPress, along(canvas, 0, kSamples), 0.5, 1);
        // Queued as a driver delivers them, then handled in one go.
        for (int i = 1; i <= kSamples; ++i) {
            const QPointF at = along(canvas, i, kSamples);
            QCoreApplication::postEvent(&canvas,
                new QTabletEvent(QEvent::TabletMove, &stylus(), at, canvas.mapToGlobal(at), 0.5, 0, 0, 0, 0, 0,
                    Qt::NoModifier, Qt::NoButton, Qt::LeftButton));
        }
        QApplication::processEvents();
        pen(&canvas, QEvent::TabletRelease, along(canvas, kSamples, kSamples), 0.0, 2);
        QCOMPARE(probe.presses, 1);
        QCOMPARE(probe.releases, 1);
        QCOMPARE(probe.moves.size(), kSamples);
        for (int i = 1; i <= kSamples; ++i)
            QVERIFY(QLineF(probe.moves[i - 1], canvas.mapToStage(along(canvas, i, kSamples))).length() < 1e-6);
        tools.setCurrentTool(QStringLiteral("pencil"));
    }
};

QTEST_MAIN(TestPenLatency)
#include "tst_pen_latency.moc"
