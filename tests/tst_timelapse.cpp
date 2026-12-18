#include "app/CommandRegistry.h"
#include "io/timelapse/Timelapse.h"

#include <QDialog>
#include <QImageReader>
#include <QMainWindow>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTest>

using namespace wp;
using namespace wp::io;
using Format = TimelapseFrames::Format;
class TimelapseTest : public QObject {
    Q_OBJECT
    static void background(Document &doc, QColor colour, int width = 64, int height = 48)
    {
        doc.setSceneSettings(width, height, 24, 3, colour);
    }
private slots:
    void optIn()
    {
        QMainWindow window;
        Document doc;
        background(doc, Qt::white);
        AppContext c;
        c.window = &window;
        c.doc = &doc;
        CommandInfo command;
        for (auto &cmd : CommandRegistry::commands())
            if (cmd.id == "file.timelapse")
                command = cmd;
        QVERIFY(command.run);
        QVERIFY(!doc.findChild<Timelapse *>());
        command.run(c);
        auto *dialog = window.findChild<QDialog *>("timelapseDialog");
        auto *take = doc.findChild<Timelapse *>();
        QVERIFY(dialog && take);
        QVERIFY(!take->recording());
        background(doc, Qt::blue);
        QCOMPARE(take->frames().count(), 0);
        auto *button = dialog->findChild<QPushButton *>("toggleTimelapse");
        QVERIFY(button);
        int steps = doc.undoStack()->count();
        button->click();
        QVERIFY(take->recording());
        QCOMPARE(take->frames().count(), 1);
        dialog->close();
        QVERIFY(!take->recording());
        QCOMPARE(doc.undoStack()->count(), steps);
        command.run(c);
        QVERIFY(!take->recording());
        QCOMPARE(take->frames().count(), 1);
        button->click();
        doc.resetScene(std::make_unique<Scene>());
        QVERIFY(!take->recording());
        QCOMPARE(take->frames().count(), 0);
        QCOMPARE(take->frames().bytes(), 0);
    }
    void sampleChanges()
    {
        Document doc;
        background(doc, Qt::white);
        Timelapse take(doc);
        QVERIFY(take.start(250));
        QCOMPARE(take.frames().count(), 1);
        doc.setCurrentFrame(1);
        doc.notifyCameraChanged();
        QTest::qWait(330);
        QCOMPARE(take.frames().count(), 1);
        background(doc, Qt::red);
        background(doc, Qt::green);
        QTRY_COMPARE_WITH_TIMEOUT(take.frames().count(), 2, 3000);
        doc.undoStack()->undo();
        take.pause();
        QCOMPARE(take.frames().count(), 3);
        doc.undoStack()->redo();
        QTest::qWait(310);
        QCOMPARE(take.frames().count(), 3);
        QVERIFY(take.start());
        QCOMPARE(take.frames().count(), 4);
        take.discard();
        QVERIFY(!take.recording());
        QCOMPARE(take.frames().count(), 0);
        QCOMPARE(take.frames().bytes(), 0);
    }
    void limits()
    {
        Document doc;
        background(doc, Qt::red, 1920, 1080);
        Timelapse take(doc);
        QVERIFY(!take.start(0));
        QVERIFY(!take.start(1000, Timelapse::maxBytes + 1));
        QVERIFY(!take.start(1000, 1));
        QCOMPARE(take.frames().bytes(), 0);
        QVERIFY(!take.error().isEmpty());
        QVERIFY(take.start(250, Timelapse::maxBytes, 2));
        QCOMPARE(take.frames().size(), QSize(960, 540));
        background(doc, Qt::yellow, 100, 200);
        QTRY_VERIFY_WITH_TIMEOUT(!take.recording(), 3000);
        QCOMPARE(take.frames().count(), 2);
        QCOMPARE(take.frames().size(), QSize(960, 540));
        QVERIFY(take.frames().bytes() <= Timelapse::maxBytes);
        QVERIFY(!take.error().isEmpty());
        take.discard();
        QVERIFY(take.start());
        auto bytes = take.frames().bytes();
        take.pause();
        QVERIFY(take.start(250, bytes + 1));
        background(doc, Qt::black, 100, 200);
        take.pause();
        QCOMPARE(take.frames().count(), 1);
        QCOMPARE(take.frames().bytes(), bytes);
        QVERIFY(!take.error().isEmpty());
    }
    void exportTake()
    {
        Document doc;
        background(doc, Qt::red);
        Timelapse take(doc);
        QVERIFY(take.start());
        background(doc, Qt::blue);
        take.pause();
        auto frames = take.frames();
        take.discard();
        QCOMPARE(frames.count(), 2);
        QTemporaryDir dir;
        QVERIFY(!frames.write(dir.path(), Format::Apng, 12).isEmpty());
        QVERIFY(!frames.write(dir.filePath("bad.gif"), Format::Gif, 0).isEmpty());
        for (auto format : { Format::Apng, Format::Gif }) {
            auto name
                = format == Format::Apng ? QStringLiteral("記録.apng") : QStringLiteral("記録.gif");
            QFile file(dir.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("old");
            file.close();
            auto err
                = frames.write(file.fileName(), format, 10, [](int done, int) { return done < 2; });
            QVERIFY(!err.isEmpty());
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), QByteArray("old"));
            file.close();
            int progress = 0;
            err = frames.write(file.fileName(), format, 10,
                [&](int done, int total) { return done == ++progress && total == 2; });
            QVERIFY2(err.isEmpty(), qPrintable(err));
            QCOMPARE(progress, 2);
            QVERIFY(file.open(QIODevice::ReadOnly));
            auto data = file.readAll();
            file.close();
            if (format == Format::Apng) {
                QCOMPARE(data.count("fcTL"), 2);
                auto first = QImage::fromData(data, "PNG");
                QCOMPARE(first.pixelColor(10, 10), QColor(Qt::red));
            } else {
                QVERIFY(data.startsWith("GIF89a"));
                if (QImageReader::supportedImageFormats().contains("gif")) {
                    QImageReader r(file.fileName(), "gif");
                    QCOMPARE(r.imageCount(), 2);
                    QCOMPARE(r.read().pixelColor(10, 10), QColor(Qt::red));
                    QCOMPARE(r.read().pixelColor(10, 10), QColor(Qt::blue));
                }
            }
            if (qEnvironmentVariableIsSet("WP_TIMELAPSE_DIR"))
                QVERIFY(file.copy(QDir(qEnvironmentVariable("WP_TIMELAPSE_DIR")).filePath(name)));
        }
    }
};
QTEST_MAIN(TimelapseTest)
#include "tst_timelapse.moc"
