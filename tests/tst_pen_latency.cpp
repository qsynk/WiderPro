// The time from a pen event to the painted picture: the tool takes the sample
// and the canvas repaints. It has to fit in a frame, however large the scene.

#include "PerfSupport.h"

#include "canvas/CanvasView.h"
#include "core/BrushLibrary.h"
#include "core/Document.h"
#include "tools/BrushTool.h"
#include "tools/ToolManager.h"

#include <QTest>

#include <algorithm>
#include <cmath>

using namespace wp;

class TestPenLatency : public QObject {
    Q_OBJECT

private slots:
    void eventToPaint_data()
    {
        QTest::addColumn<int>("width");
        QTest::addColumn<int>("mode");
        QTest::addColumn<double>("size");
        for (int w : { 1920, 3840 })
            for (ArtMode mode : { ArtMode::Bitmap, ArtMode::Vector })
                for (double size : { 8.0, 250.0 })
                    QTest::addRow("%d %s %d px", w, mode == ArtMode::Bitmap ? "bitmap" : "vector",
                        int(size))
                        << w << int(mode) << size;
    }
    void eventToPaint()
    {
        QFETCH(int, width);
        QFETCH(int, mode);
        QFETCH(double, size);
        Document doc;
        doc.setSceneSettings(width, width * 9 / 16, 24, 24, Qt::white);
        Layer *layer = doc.currentLayer();
        doc.setCurrentArtLayer(ArtLayer::Line);
        layer->artMode[int(ArtLayer::Line)] = ArtMode(mode);
        doc.exposeDrawing(layer->uid, 0, 24, doc.createDrawing(layer->uid, 0));
        CanvasView canvas(&doc);
        ToolManager tools(&doc, &canvas);
        canvas.setToolManager(&tools);
        canvas.resize(1600, 900);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        BrushTool tool;
        tool.setContext(&doc, &canvas, &tools);
        tool.settings().holdShape = false;
        BrushPreset soft = tool.preset();
        tool.editPreset([&](BrushPreset &p) {
            p.size = size;
            p.tip.hardness = 0.0;
            p.stabilizerMode = 0;
        });
        canvas.repaint();

        ToolEvent e;
        e.pressure = 1.0f;
        e.stagePos = { -width * 0.3, 0 };
        tool.press(e);
        QVector<qint64> times;
        constexpr int kEvents = 200;
        for (int i = 1; i <= kEvents; ++i) {
            e.stagePos = { -width * 0.3 + width * 0.6 * i / kEvents, std::sin(i * 0.15) * width * 0.1 };
            e.timestampMs = i * 8;
            QElapsedTimer t;
            t.start();
            tool.move(e);
            canvas.repaint();
            times.push_back(t.nsecsElapsed());
        }
        QElapsedTimer end;
        end.start();
        tool.release(e);
        canvas.repaint();
        const double releaseMs = end.nsecsElapsed() / 1e6;
        tool.editPreset([&](BrushPreset &p) { p = soft; });
        std::sort(times.begin(), times.end());
        const double median = times[kEvents / 2] / 1e6, slow = times[kEvents * 9 / 10] / 1e6;
        qInfo("median %.1f ms, 90%% %.1f ms, release %.1f ms", median, slow, releaseMs);
        // A large brush covers hundreds of thousands of pixels per sample.
        QVERIFY2(median < wptest::perfLimitMs(size > 100 ? 45 : 20), "the pen lags");
        QVERIFY2(releaseMs < wptest::perfLimitMs(250), "lifting the pen stalls");
    }
};

QTEST_MAIN(TestPenLatency)
#include "tst_pen_latency.moc"
