#include "render/gpu/Hardware.h"

#include <QGuiApplication>
#include <QTest>

using namespace wp::gpu;
class TestGpu : public QObject {
    Q_OBJECT
private slots:
    void software()
    {
        QVERIFY(softwareRenderer("Mesa llvmpipe (LLVM)"));
        QVERIFY(softwareRenderer("Google SwiftShader"));
        QVERIFY(!softwareRenderer("Example graphics adapter"));
        Hardware h;
        Adapter a { "Vulkan", "virtual" };
        a.software = true;
        h.devices << a;
        QVERIFY(!h.available("Vulkan"));
        QVERIFY(h.available("Vulkan", true));
        QVERIFY(!h.report().contains("MiB"));
        a.software = false;
        h.devices << a;
        QVERIFY(h.available("Vulkan"));
        QVERIFY(!h.available("D3D11"));
    }
    void environment()
    {
        const auto h = detect();
        qInfo().noquote() << h.report();
        QVERIFY(!h.report().isEmpty());
        if (QGuiApplication::platformName() == "offscreen")
            QVERIFY(h.devices.isEmpty());
        if (qEnvironmentVariableIsSet("WP_TEST_MESA")) {
            QVERIFY(h.available("OpenGL", true));
            QVERIFY(!h.available("OpenGL"));
        }
        for (const auto &a : h.devices)
            QVERIFY(!a.api.isEmpty() && !a.name.isEmpty());
    }
};
QTEST_MAIN(TestGpu)
#include "tst_gpu.moc"
