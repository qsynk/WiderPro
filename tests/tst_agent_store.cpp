#include "agent/Controls.h"
#include "agent/Dataset.h"
#include "agent/Wpl.h"
#include "agent/replay/ReplayVideo.h"
#include "agent/replay/Steps.h"
#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "io/export/ExportWriters.h"
#include "render/Renderer.h"

#include <QApplication>
#include <QDialog>
#include <QMainWindow>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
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
        VideoOptions options;
        options.path = dir.filePath("test.mkv");
        options.size = VideoOptions::Size::Project;
        options.lossless = true;
        options.pen = false;
        options.seconds = 1;
        options.hold = 0;
        options.fps = 12;
        QVERIFY(exportReplayVideo(db, options, [](double) { return false; }).cancelled);
        QVERIFY(!QFileInfo::exists(options.path));
        const auto result = exportReplayVideo(db, options);
        QVERIFY2(result.ok, qPrintable(result.error));
        QProcess process;
        process.start(io::findFfmpeg(),
            { "-v", "error", "-i", options.path, "-pix_fmt", "rgba", "-f", "rawvideo", "pipe:1" });
        QVERIFY(process.waitForFinished());
        QCOMPARE(process.exitCode(), 0);
        auto bytes = process.readAllStandardOutput();
        auto final = Renderer::renderFrame(doc.scene(), doc.currentFrame())
                         .convertToFormat(QImage::Format_RGBA8888);
        QCOMPARE(bytes.size(), final.sizeInBytes() * 12);
        QCOMPARE(bytes.right(final.sizeInBytes()),
            QByteArray(reinterpret_cast<const char *>(final.constBits()), final.sizeInBytes()));
    }
    void datasetPrivacy()
    {
        qputenv("USER", "art");
        QTemporaryDir dir;
        Document doc;
        doc.setSceneSettings(320, 180, 24, 48, Qt::white);
        auto &scene = doc.scene();
        auto *layer = scene.drawingLayers().first();
        const Uid uid = layer->uid;
        for (int i = 0; i < 2; ++i) {
            const auto name = doc.createDrawing(uid, i);
            doc.renameDrawing(uid, name, i ? "1/b" : "1/a");
        }
        layer->name = "art by Jane Roe, party";
        layer->cellNotes.insert(0, "call Jane");
        scene.cut.artist = "Jane Roe";
        scene.cut.memo = "private memo";
        scene.timesheet.memos.insert(1, "sheet memo");
        Store db(dir.filePath("session.db"), true);
        Journal log({ &doc }, [&](const Step &s) { return db.append(s, doc.scene(), "line"); });
        log.note("note see C:\\Users\\John Smith\\a.png");
        log.note("note Jane Roe starts");
        log.checkpoint("end");
        QVERIFY(db.flush());

        const auto out = dir.filePath("dataset");
        QVERIFY(!exportDataset(db, out, "lesson", 4, [](double) { return false; }));
        QVERIFY(!QFileInfo::exists(out));
        // As the desktop does it: a worker thread with its own connection.
        bool ok = false;
        std::unique_ptr<QThread> worker(QThread::create([&] {
            Store own(dir.filePath("session.db"), false);
            ok = exportDataset(own, out, "art of Jane Roe", 4);
        }));
        worker->start();
        QVERIFY(worker->wait());
        QVERIFY(ok);

        auto start = io::loadScene(out + "/start.wpro");
        QVERIFY(start);
        auto *copy = start->drawingLayers().first();
        QCOMPARE(copy->name, "[private] by [private], party");
        QCOMPARE(copy->drawings.size(), layer->drawings.size());
        QVERIFY(copy->drawings.contains("1/a") && copy->drawings.contains("1/b"));
        QVERIFY(copy->cellNotes.isEmpty());
        QVERIFY(start->cut.artist.isEmpty() && start->cut.memo.isEmpty());
        QVERIFY(start->timesheet.memos.isEmpty());
        QFile notes(out + "/notes.wpl");
        QVERIFY(notes.open(QIODevice::ReadOnly));
        const auto text = notes.readAll();
        QVERIFY(text.contains("see [path]") && text.contains("[private] starts"));
        QVERIFY(!text.contains("Smith"));
    }
    void idleGaps()
    {
        // Long breaks are cut; without waiting only drawing takes time.
        QVector<StepInfo> steps(3);
        steps[0].ms = 3600000;
        steps[1].ms = 700;
        steps[2].changes = true;
        QCOMPARE(Playtime(steps, false).length(), 5700);
        QCOMPARE(Playtime(steps, true).length(), 150);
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
