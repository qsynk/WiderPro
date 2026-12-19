#include "render/gpu/Presentation.h"

#include <QPainter>
#include <QTest>

using namespace wp::gpu;
class TestPresentation : public QObject {
    Q_OBJECT
private slots:
    void fallback()
    {
        Options o;
        Hardware h;
        QVERIFY(!Presentation::create(nullptr, h, o));
        h.devices.append(Adapter { "OpenGL", "test" });
        o.enabled = false;
        QVERIFY(!Presentation::create(nullptr, h, o));
        o.enabled = true;
        o.api = "unknown";
        QVERIFY(choose(h, o).isEmpty());
    }
    void composite()
    {
        if (!qEnvironmentVariableIsSet("WP_TEST_RHI")) {
            if (QGuiApplication::platformName() == "offscreen")
                QVERIFY(choose(detect(), { }).isEmpty());
            return;
        }
        Options o;
        o.api = qEnvironmentVariable("WP_TEST_RHI");
        o.textureMiB = 32;
        QWidget parent;
        auto *s = Presentation::create(&parent, detect(), o, true);
        QVERIFY2(s, qPrintable(diagnostic()));
        parent.resize(256, 192);
        s->resize(parent.size());
        parent.show();
        QVERIFY(QTest::qWaitForWindowExposed(&parent));
        QImage back(parent.size(), QImage::Format_ARGB32_Premultiplied);
        back.fill(QColor(40, 60, 80));
        QImage ink(back.size(), back.format());
        ink.fill(Qt::transparent);
        QPainter p(&ink);
        p.fillRect(24, 12, 50, 100, QColor(200, 0, 100, 155));
        p.end();
        auto verify = [&](int x) {
            QVERIFY(s->present({ back, ink }, QTransform::fromTranslate(x, 0), Qt::black, x != 0));
            QImage expected(back.size(), back.format());
            expected.fill(Qt::black);
            QPainter painter(&expected);
            painter.drawImage(x, 0, back);
            painter.drawImage(x, 0, ink);
            painter.end();
            QTest::qWait(30);
            auto got = s->readback().convertToFormat(expected.format());
            QCOMPARE(got.size(), expected.size());
            int maxDiff = 0;
            for (int y = 0; y < got.height(); ++y)
                for (int i = 0; i < got.width() * 4; ++i)
                    maxDiff = std::max(
                        maxDiff, std::abs(got.constScanLine(y)[i] - expected.constScanLine(y)[i]));
            qInfo() << "Max channel delta" << maxDiff;
            QVERIFY(maxDiff <= 1);
        };
        verify(0);
        verify(7);
        QCOMPARE(s->stats().active, o.api);
        QCOMPARE(s->stats().uploads, 2);
        QVERIFY(s->stats().hits >= 2);
        ink.fill(Qt::red);
        verify(0);
        QCOMPARE(s->stats().uploads, 3);
        QImage large(3000, 3000, back.format());
        QVERIFY(!s->present({ large }, { }, Qt::black, false));
        QCOMPARE(s->stats().active, QString("CPU"));
        verify(0);
        parent.resize(1200, 800);
        s->resize(parent.size());
        QTest::qWait(40);
        QImage base(parent.size(), back.format());
        base.fill(Qt::white);
        QImage layer(base.size(), base.format());
        layer.fill(Qt::transparent);
        QImage top = layer;
        QPainter stroke(&layer);
        stroke.fillRect(450, 460, 280, 110, Qt::blue);
        stroke.end();
        QVERIFY(s->present({ base, layer, top }, { }, Qt::black, false));
        auto before = s->readback();
        QCOMPARE(before.pixelColor(512, 512), QColor(Qt::blue));
        const auto uploads = s->stats().uploads;
        const auto bytes = s->stats().bytes;
        layer.setPixelColor(18, 20, Qt::red);
        QVERIFY(s->present({ base, layer, top }, { }, Qt::black, false));
        auto after = s->readback();
        QCOMPARE(after.pixelColor(18, 20), QColor(Qt::red));
        QCOMPARE(s->stats().uploads, uploads + 1);
        qInfo() << "active plane bytes vs uploaded" << layer.sizeInBytes()
                << s->stats().bytes - bytes;
        QVERIFY(s->stats().bytes - bytes < layer.sizeInBytes() / 2);
        QVERIFY(s->present({ base, layer, top }, QTransform::fromTranslate(5, 6), Qt::black, true));
        auto moved = s->readback();
        QCOMPARE(moved.pixelColor(23, 26), QColor(Qt::red));
        for (int y = 470; y < 575; ++y)
            for (int x = 470; x < 720; ++x)
                QCOMPARE(moved.pixelColor(x, y), QColor(Qt::blue));
        QCOMPARE(s->stats().uploads, uploads + 1);
    }
};
QTEST_MAIN(TestPresentation)
#include "tst_presentation.moc"
