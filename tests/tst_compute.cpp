#include "render/Renderer.h"
#include "render/fx/FxUtil.h"
#include "render/gpu/ComputeBlur.h"

#include <QColorSpace>
#include <QRandomGenerator>
#include <QTest>

class TestCompute : public QObject {
    Q_OBJECT
private slots:
    void fallback()
    {
        QImage input(15, 16, QImage::Format_ARGB32_Premultiplied);
        input.fill(Qt::red);
        const QImage original = input;
        QVERIFY(!wp::gpu::computeBlur(input, 1, 1, 3));
        QVERIFY(!wp::gpu::computeBlur(input, -1, 1, 1));
        QCOMPARE(original, input);
    }
    void motion()
    {
        if (!qEnvironmentVariableIsSet("WP_TEST_COMPUTE"))
            return;
        QRandomGenerator rng(300);
        QImage img(127, 131, QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x)
                img.setPixel(x, y, qPremultiply(rng.generate()));
        for (int distance : { 4, 80 }) {
            wp::LayerEffect effect;
            effect.type = wp::LayerEffect::Type::MotionBlur;
            effect.params["distance"] = distance;
            effect.params["angle"] = 0;
            auto expected = img;
            wp::Renderer::applyEffect(expected, effect, 1);
            const int n = distance == 4 ? 2 : 20;
            std::vector<int> x(n + 1), y(n + 1, 0);
            for (int i = 0; i <= n; ++i)
                x[i] = distance * i / n - distance / 2;
            wp::gpu::BlurTimings times;
            auto actual = img;
            QVERIFY(wp::gpu::computeBlur(actual, distance == 4 ? 1 : 2, 0, 1, &times, { x, y }));
            QCOMPARE(actual, expected);
        }
    }
    void exact()
    {
        if (!qEnvironmentVariableIsSet("WP_TEST_COMPUTE"))
            return;
        QRandomGenerator rng(176);
        for (QSize size : { QSize(1, 5), QSize(127, 259), QSize(1920, 1080) }) {
            QImage input(size, QImage::Format_ARGB32_Premultiplied);
            input.setColorSpace(QColorSpace::SRgb);
            input.setDevicePixelRatio(2);
            for (int y = 0; y < size.height(); ++y) {
                auto *row = reinterpret_cast<QRgb *>(input.scanLine(y));
                for (int x = 0; x < size.width(); ++x)
                    row[x] = qPremultiply(rng.generate());
            }
            for (QPoint r : { QPoint(4, 4), QPoint(0, 6), QPoint(7, 0), QPoint(400, 310) }) {
                if (size.width() > 1000 && r != QPoint(4, 4))
                    continue;
                auto reference = input;
                QElapsedTimer t;
                t.start();
                wp::fx::boxBlur(reference, r.x(), r.y(), 3);
                auto cpu = t.nsecsElapsed();
                auto gpu = input;
                wp::gpu::BlurTimings times;
                QVERIFY(wp::gpu::computeBlur(gpu, r.x(), r.y(), 3, &times));
                QCOMPARE(reference, gpu);
                QCOMPARE(gpu.colorSpace(), input.colorSpace());
                QCOMPARE(gpu.devicePixelRatio(), 2.);
                qInfo() << size << r << "ns CPU, upload, kernel, readback" << cpu << times.uploadNs
                        << times.computeNs << times.readbackNs;
            }
        }
    }
};
QTEST_MAIN(TestCompute)
#include "tst_compute.moc"
