#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "render/gpu/Presentation.h"

#include <QScreen>
#include <QTest>

using namespace wp;
class TestGpuCanvas : public QObject {
    Q_OBJECT
private slots:
    void liveCanvas()
    {
        if (!qEnvironmentVariableIsSet("WP_TEST_RHI")) {
            if (QGuiApplication::platformName() == "offscreen")
                QVERIFY(!gpu::Presentation::create(nullptr, gpu::detect(), { }));
            return;
        }
        Document doc;
        doc.setSceneSettings(320, 200, 24, 12, Qt::white);
        auto *d = doc.editableDrawing();
        QVERIFY(d);
        auto &bitmap = d->layer(ArtLayer::Line).bitmap;
        bitmap.setImage(QImage(80, 60, QImage::Format_ARGB32_Premultiplied));
        bitmap.edit().fill(QColor(255, 0, 0, 160));
        bitmap.origin = QPointF(-40, -30);
        doc.exposeDrawing(doc.currentLayerUid(), 0, 8, d->name);
        gpu::Options o;
        o.api = qEnvironmentVariable("WP_TEST_RHI");
        std::unique_ptr<gpu::Presentation> host(
            gpu::Presentation::create(nullptr, gpu::detect(), o, true));
        QVERIFY(host);
        auto *canvas = new CanvasView(&doc);
        host->attach(canvas);
        host->resize(480, 360);
        host->show();
        QVERIFY(QTest::qWaitForWindowExposed(host.get()));
        canvas->setZoom(1);
        QTRY_COMPARE(host->stats().active, o.api);
        auto check = [&]() {
            // Widget paints and scene graph submissions are asynchronous.
            // Compare only after the screen has caught up with the CPU grab.
            QCoreApplication::processEvents();
            const auto reference = canvas->grab().toImage().convertToFormat(QImage::Format_RGB32);
            auto difference = [&]() {
                auto actual = host->screen()
                                  ->grabWindow(host->winId())
                                  .toImage()
                                  .convertToFormat(QImage::Format_RGB32);
                if (actual.size() != reference.size())
                    return 256;
                int diff = 0;
                for (int y = 0; y < actual.height(); ++y)
                    for (int i = 0; i < actual.width() * 4; ++i)
                        diff = std::max(diff,
                            std::abs(actual.constScanLine(y)[i] - reference.constScanLine(y)[i]));
                return diff;
            };
            QTRY_VERIFY_WITH_TIMEOUT(difference() <= 2, 2000);
            qInfo() << gpu::diagnostic() << "max delta" << difference();
            QVERIFY(difference() <= 2);
        };
        // Wait for the 150 ms deferred zoom refinement before measuring pan.
        QTest::qWait(200);
        check();
        const auto before = host->stats().uploads;
        canvas->panBy({ 18, 12 });
        QTRY_VERIFY(host->stats().hits > 0);
        QCOMPARE(host->stats().uploads, before);
        QTest::qWait(200);
        check();
        doc.setCurrentFrame(1);
        check();
        // The first held hit replaces split planes by a single cached picture.
        doc.setCurrentFrame(2);
        check();
        const auto heldUploads = host->stats().uploads;
        doc.setCurrentFrame(3);
        check();
        QCOMPARE(host->stats().uploads, heldUploads);
        doc.setCurrentFrame(10);
        check();
        QVERIFY(host->stats().uploads > heldUploads);
        doc.setCurrentFrame(0);
        check();
    }
};
QTEST_MAIN(TestGpuCanvas)
#include "tst_gpu_canvas.moc"
