// The time from a pen sample to changed pixels (the tool takes the sample and
// paints into the drawing), for small to very large brushes on tall and 4K
// bitmap layers.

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

class TestBrushSpeed : public QObject {
    Q_OBJECT

private slots:
    void sample_data()
    {
        QTest::addColumn<QString>("brush");
        QTest::addColumn<QSize>("canvas");
        QTest::addColumn<double>("size");
        const char *brushes[] = { "builtin.g-pen", "builtin.charcoal", "builtin.oil" };
        for (const char *id : brushes)
            for (const QSize &s : { QSize(800, 3200), QSize(3840, 2160) })
                for (double size : { 20.0, 120.0, 500.0 })
                    QTest::addRow("%s %dx%d %d px", id + 8, s.width(), s.height(), int(size))
                        << QString::fromLatin1(id) << s << size;
    }
    void sample()
    {
        QFETCH(QString, brush);
        QFETCH(QSize, canvas);
        QFETCH(double, size);
        Document doc;
        doc.setSceneSettings(canvas.width(), canvas.height(), 24, 24, Qt::white);
        Layer *layer = doc.currentLayer();
        doc.setCurrentArtLayer(ArtLayer::Line);
        layer->artMode[int(ArtLayer::Line)] = ArtMode::Bitmap;
        const QString name = doc.createDrawing(layer->uid, 0);
        doc.exposeDrawing(layer->uid, 0, 24, name);
        // A layer that already has paint all over it.
        BitmapCanvas &art = layer->findDrawing(name)->art[int(ArtLayer::Line)].bitmap;
        art.setImage(QImage(canvas, QImage::Format_ARGB32_Premultiplied));
        art.edit().fill(QColor(0, 0, 0, 8));
        art.origin = QPointF(-canvas.width() / 2.0, -canvas.height() / 2.0);
        art.scale = 1.0;

        CanvasView view(&doc);
        ToolManager tools(&doc, &view);
        view.setToolManager(&tools);
        view.resize(1200, 800);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        BrushTool tool;
        tool.setContext(&doc, &view, &tools);
        tool.settings().holdShape = false;
        auto *lib = BrushLibrary::instance();
        BrushPreset p = *lib->preset(brush);
        p.size = size;
        p.stabilizerMode = 0;
        lib->updatePreset(p);
        lib->setCurrentPresetId(QStringLiteral("brush"), brush);
        view.repaint();

        ToolEvent e;
        e.pressure = 0.9f;
        const double x0 = -canvas.width() * 0.3;
        e.stagePos = { x0, 0 };
        QElapsedTimer t;
        t.start();
        tool.press(e);
        const double pressMs = t.nsecsElapsed() / 1e6;
        // A fast hand: 1500 px per second at 200 samples per second.
        constexpr int kEvents = 150;
        QVector<double> times;
        for (int i = 1; i <= kEvents; ++i) {
            e.stagePos = { x0 + std::sin(i * 0.05) * canvas.width() * 0.25 + i * 1.0,
                std::sin(i * 0.11) * 60 };
            e.timestampMs = i * 5;
            t.start();
            tool.move(e);
            times.push_back(t.nsecsElapsed() / 1e6);
        }
        t.start();
        tool.release(e);
        const double releaseMs = t.nsecsElapsed() / 1e6;
        lib->resetPreset(brush);
        std::sort(times.begin(), times.end());
        qInfo("RESULT %s: press %.2f ms, sample median %.2f ms, 95%% %.2f ms, max %.2f ms, release %.1f ms",
            QTest::currentDataTag(), pressMs, times[kEvents / 2], times[kEvents * 95 / 100],
            times.last(), releaseMs);
        // Measured on an ordinary machine: pens stay far below 1 ms, a 500 px
        // textured brush near 3 ms a sample.
        const double limit = size > 200 ? 12 : 4;
        QVERIFY2(times[kEvents / 2] < wptest::perfLimitMs(limit), "the pen lags");
    }
};

QTEST_MAIN(TestBrushSpeed)
#include "tst_brush_speed.moc"
