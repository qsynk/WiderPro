#include "agent/Controls.h"
#include "agent/Dataset.h"
#include "agent/Wpl.h"
#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "io/export/ExportWriters.h"
#include "render/Renderer.h"

#include <QApplication>
#include <QDialog>
#include <QMainWindow>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
using namespace wp;
using namespace wp::agent;
class TestStore : public QObject {
    Q_OBJECT
private slots:
    void consent()
    {
        QStandardPaths::setTestModeEnabled(true);
        Document doc;
        QMainWindow window;
        AppContext ctx { &doc, nullptr, nullptr, nullptr, &window };
        QVERIFY(control(ctx, "run training.manage")->error);
        QVERIFY(!Journal::active(&doc));
        bool opened = false;
        for (const auto &cmd : CommandRegistry::commands()) {
            if (cmd.id != "training.manage")
                continue;
            QTimer::singleShot(0, &window, [&] {
                if (auto *dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                    opened = true;
                    dlg->reject();
                }
            });
            cmd.run(ctx);
        }
        QVERIFY(opened);
        QVERIFY(!Journal::active(&doc));
    }

    void dataset()
    {
        QTemporaryDir dir;
        auto path = dir.filePath("session.db");
        Document doc;
        doc.setSceneSettings(320, 180, 24, 48, Qt::white);
        doc.scene().name = "/tmp/hidden.txt";
        Store db(path, true);
        Journal log({ &doc }, [&](const Step &s) { return db.append(s, doc.scene(), "line"); });
        log.note("note C:\\secret\\private");
        QVERIFY(!draw(doc, "ly+ Dog\nP 20 50 700 800").error);
        log.checkpoint("end");
        const auto out = dir.filePath("dataset");
        QVERIFY(exportDataset(db, out, "lesson", 4));
        QVERIFY(validateDataset(out));
        QVERIFY(!exportDataset(db, out, "lesson", 4));
        QFile project(out + "/start.wpro");
        QVERIFY(project.open(QIODevice::ReadOnly));
        QVERIFY(!project.readAll().contains("hidden.txt"));
        QFile notes(out + "/notes.wpl");
        QVERIFY(notes.open(QIODevice::ReadWrite));
        QVERIFY(!notes.readAll().contains("secret"));
        notes.write("x");
        notes.close();
        QVERIFY(!validateDataset(out));
        if (io::findFfmpeg().isEmpty())
            QSKIP("ffmpeg unavailable");
        auto video = dir.filePath("test.mkv");
        QVERIFY(exportReplay(db, video, 2));
        QProcess process;
        process.start(io::findFfmpeg(),
            { "-v", "error", "-i", video, "-pix_fmt", "rgba", "-f", "rawvideo", "pipe:1" });
        QVERIFY(process.waitForFinished());
        QCOMPARE(process.exitCode(), 0);
        auto bytes = process.readAllStandardOutput();
        auto final = Renderer::renderFrame(doc.scene(), doc.currentFrame())
                         .convertToFormat(QImage::Format_RGBA8888);
        QCOMPARE(bytes.size(), final.sizeInBytes() * (1 + 3 * (db.count() - 1)));
        QCOMPARE(bytes.right(final.sizeInBytes()),
            QByteArray(reinterpret_cast<const char *>(final.constBits()), final.sizeInBytes()));
    }
    void reopen()
    {
        QTemporaryDir dir;
        auto path = dir.filePath("画.db");
        Document doc;
        {
            Store missing(path, false);
            QVERIFY(!missing.good());
            QVERIFY(!QFile::exists(path));
        }
        int count;
        {
            Store store(path, true);
            QVERIFY(store.good());
            Journal log(
                { &doc }, [&](const Step &s) { return store.append(s, doc.scene(), "rough"); });
            QVERIFY(log.good());
            QVERIFY(!draw(doc, "ly+ Pen\nP 1 2 10 50\n* 3 10 0").error);
            QVERIFY(log.good());
            QVERIFY(store.flush());
            Store concurrent(path, false);
            QCOMPARE(concurrent.count(), store.count());
            log.checkpoint("end");
            count = store.count();
            QVERIFY(count > 4);
        }
        Store store(path, false);
        QCOMPARE(store.count(), count);
        QCOMPARE(store.checkpoint(count - 1), 1);
        QCOMPARE(store.checkpoint(count), count);
        Replay replay;
        int strokes = 0;
        for (int i = 1; i <= count; ++i) {
            QString phase;
            auto step = store.read(i, &phase);
            QCOMPARE(phase, "rough");
            QVERIFY(replay.apply(step));
            if (!step.pen.isEmpty()) {
                ++strokes;
                auto image = store.snapshot(i);
                QVERIFY(image.startsWith("RIFF") || image.startsWith("\x89PNG"));
            }
        }
        QCOMPARE(strokes, 4);
        QCOMPARE(QImage::fromData(store.snapshot(count)).width(), doc.scene().width);
        auto end = replay.project();
        QVERIFY(store.seek(replay, 1));
        QVERIFY(end != replay.project());
        QVERIFY(store.seek(replay, count - 1));
        QCOMPARE(end, replay.project());
        QVERIFY(!store.seek(replay, count + 1));
        Store overwrite(path, true);
        QVERIFY(!overwrite.good());
    }
};
QTEST_MAIN(TestStore)
#include "tst_agent_store.moc"
