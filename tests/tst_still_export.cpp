#include "core/Document.h"
#include "io/export/AnimatedImage.h"
#include "io/export/BackgroundExport.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

using namespace wp;
using namespace wp::io;

class StillExportTest : public QObject {
    Q_OBJECT
private slots:
    void still_data()
    {
        QTest::addColumn<bool>("webp");
        QTest::newRow("WebP") << true;
        QTest::newRow("BMP") << false;
    }

    void still()
    {
        QFETCH(bool, webp);
        Document d;
        d.setSceneSettings(66, 50, 24, 4, Qt::green);
        auto *layer = d.currentLayer();
        d.createDrawing(layer->uid, 1);
        auto &b = layer->drawingAt(1)->layer(ArtLayer::Colour).bitmap;
        b.origin = { -8, -8 };
        b.setImage(QImage(16, 16, QImage::Format_ARGB32_Premultiplied));
        b.edit().fill(QColor(255, 0, 0, 128));
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        ExportSettings s;
        s.format = webp ? ExportFormat::SingleWebp : ExportFormat::SingleBmp;
        s.transparent = true;
        s.scale = .5;
        s.from = 1;
        s.to = 3;
        s.path = dir.filePath(QStringLiteral("空 白.") + exportFormatExtension(s.format));
        QCOMPARE(exportFrameTotal(d.scene(), s), 1);
        QCOMPARE(exportFormatSupportsAlpha(s.format), webp);
        QString error;
        if (webp && !animatedWebpAvailable()) {
            QVERIFY(!exportScene(d.scene(), s, {}, &error));
            QVERIFY(!error.isEmpty());
            return;
        }
        QVERIFY2(exportScene(d.scene(), s, {}, &error), qPrintable(error));
        QFile file(s.path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray bytes = file.readAll();
        file.close();
        if (webp) {
            QCOMPARE(bytes.left(4), QByteArray("RIFF"));
            QCOMPARE(bytes.mid(8, 8), QByteArray("WEBPVP8L"));
        } else {
            const QImage bmp(s.path);
            QCOMPARE(bmp.size(), QSize(33, 25));
            QCOMPARE(bmp.pixelColor(0, 0), QColor(Qt::green));
            QCOMPARE(bmp.pixelColor(16, 12), QColor(128, 127, 0));
        }
        if (qEnvironmentVariableIsSet("WP_SAMPLE_DIR"))
            QVERIFY(file.copy(QDir(qEnvironmentVariable("WP_SAMPLE_DIR")).filePath(QFileInfo(file).fileName())));
        bool cancelled = false;
        s.scale = 1;
        QVERIFY(!exportScene(d.scene(), s, [](int, int) { return false; }, &error, &cancelled));
        QVERIFY(cancelled);
        QVERIFY(error.isEmpty());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), bytes);
        file.close();
        s.path = dir.filePath(QStringLiteral("cancelled.") + exportFormatExtension(s.format));
        std::atomic<bool> cancel { false };
        const auto outcome = runChunkedExport(d.scene(), s, 1, cancel,
            [&](int done, int total) { cancel.store(done == total); });
        QVERIFY(!outcome.ok && outcome.cancelled);
        QVERIFY(!QFileInfo::exists(s.path));
        s.scale = 1000;
        QVERIFY(!exportScene(d.scene(), s, {}, &error));
        QVERIFY(!error.isEmpty());
        s.scale = 1;
        s.path = dir.path();
        QVERIFY(!exportScene(d.scene(), s, {}, &error));
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden).size(), 1);
    }
};

QTEST_MAIN(StillExportTest)
#include "tst_still_export.moc"
