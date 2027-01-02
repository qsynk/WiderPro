#include "core/Document.h"
#include "io/export/AnimatedImage.h"
#include "io/export/ExportWriters.h"

#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>

using namespace wp;
using namespace wp::io;

class AnimatedImagesTest : public QObject {
    Q_OBJECT
private slots:
    void exportFrames_data()
    {
        QTest::addColumn<bool>("webp");
        QTest::addColumn<bool>("loop");
        QTest::newRow("apng") << false << false;
        QTest::newRow("webp") << true << false;
        QTest::newRow("loop apng") << false << true;
        QTest::newRow("loop webp") << true << true;
    }
    void exportFrames()
    {
        QFETCH(bool, webp);
        QFETCH(bool, loop);
        Document d;
        d.setSceneSettings(64, 48, 24, 7, Qt::white);
        auto *l = d.currentLayer();
        auto paint = [&](int frame, QColor colour) {
            auto name = d.createDrawing(l->uid, frame);
            auto &b = l->drawingAt(frame)->layer(ArtLayer::Colour).bitmap;
            b.origin = { -8, -8 };
            b.setImage(QImage(16, 16, QImage::Format_ARGB32_Premultiplied));
            b.edit().fill(colour);
            return name;
        };
        auto a = paint(1, QColor(255, 0, 0, 128));
        auto b = paint(4, Qt::blue);
        d.setExposure(l->uid, { "", a, a, "", b, "", a }, "timing");
        ExportSettings s;
        s.format = webp ? ExportFormat::AnimatedWebp : ExportFormat::Apng;
        s.from = 1;
        s.to = 5;
        s.gifLoop = loop;
        s.transparent = true;
        QVERIFY(exportFormatSupportsAlpha(s.format));
        QVERIFY(!exportFormatIsSequence(s.format));
        QTemporaryDir dir;
        const auto name = (loop ? QStringLiteral("動画-loop.") : QStringLiteral("動画."))
            + exportFormatExtension(s.format);
        s.path = dir.filePath(name);
        QString error;
        if (webp && !animatedWebpAvailable()) {
            QVERIFY2(!qEnvironmentVariableIsSet("WP_REQUIRE_WEBP"),
                "This package must include the lossless WebP encoder");
            QVERIFY(!exportScene(d.scene(), s, { }, &error));
            QVERIFY(error.contains("libwebp"));
            QVERIFY(!QFile::exists(s.path));
            return;
        }
        int done = 0;
        QVERIFY2(
            exportScene(
                d.scene(), s, [&](int n, int total) { return n == ++done && total == 5; }, &error),
            qPrintable(error));
        QCOMPARE(done, 5);
        QFile file(s.path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto bytes = file.readAll();
        file.close();
        if (webp) {
            QCOMPARE(bytes.left(4), QByteArray("RIFF"));
            QCOMPARE(qFromLittleEndian<quint32>(bytes.constData() + 4), bytes.size() - 8);
            QCOMPARE(qFromLittleEndian<quint16>(bytes.constData() + 42), loop ? 0 : 1);
            qsizetype off = 44;
            int ms = 0;
            for (int i = 0; i < 5; ++i) {
                QVERIFY(off + 24 <= bytes.size());
                QCOMPARE(bytes.mid(off, 4), QByteArray("ANMF"));
                ms += qFromLittleEndian<quint32>(bytes.constData() + off + 20) & 0xffffff;
                QCOMPARE(ms, qRound((i + 1) * 1000. / 24));
                off += 8 + qFromLittleEndian<quint32>(bytes.constData() + off + 4);
            }
            QCOMPARE(off, bytes.size());
        } else {
            QCOMPARE(bytes.mid(37, 4), QByteArray("acTL"));
            QCOMPARE(qFromBigEndian<quint32>(bytes.constData() + 41), 5u);
            QCOMPARE(qFromBigEndian<quint32>(bytes.constData() + 45), loop ? 0u : 1u);
            QCOMPARE(bytes.count("fcTL"), 5);
            QCOMPARE(qFromBigEndian<quint16>(bytes.constData() + 81), 1);
            QCOMPARE(qFromBigEndian<quint16>(bytes.constData() + 83), 24);
        }
        if (qEnvironmentVariableIsSet("WP_ANIMATION_DIR"))
            QVERIFY(file.copy(QDir(qEnvironmentVariable("WP_ANIMATION_DIR")).filePath(name)));
        bool cancelled = false;
        QVERIFY(!exportScene(d.scene(), s, [](int n, int) { return n < 3; }, &error, &cancelled));
        QVERIFY(cancelled);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), bytes);
        file.close();
        s.scale = 10000;
        QVERIFY(!exportScene(d.scene(), s, { }, &error));
        s.scale = .5;
        s.to = s.from;
        QVERIFY2(exportScene(d.scene(), s, { }, &error), qPrintable(error));
    }
};
QTEST_MAIN(AnimatedImagesTest)
#include "tst_animated_images.moc"
