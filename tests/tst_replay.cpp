// Watching a recording and making a video of it, also without FFmpeg.
#include "agent/Wpl.h"
#include "agent/replay/Player.h"
#include "agent/replay/Library.h"
#include "agent/replay/RecordingsWindow.h"
#include "agent/replay/ReplayVideo.h"
#include "agent/replay/ReplayWindow.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "io/export/BackgroundExport.h"
#include "io/export/ExportWriters.h"
#include "io/export/QtVideo.h"
#include "render/Renderer.h"

#include <QDir>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

using namespace wp;
using namespace wp::agent;

namespace {
// A few drawings with long breaks between them, and notes in between.
void record(const QString &path, Document &doc)
{
    doc.setSceneSettings(321, 181, 24, 48, Qt::white); // Odd sizes on purpose
    Store store(path, true);
    Journal log({ &doc }, [&](const Step &s) { return store.append(s, s.picture.get(), "line"); });
    for (int i = 0; i < 12; ++i) {
        QVERIFY(!draw(doc, QStringLiteral("ly+ L%1\nR %2 %3 150 150\nP 1 2 %2 500")
                               .arg(i)
                               .arg(50 + i * 60)
                               .arg(100 + i * 50))
                     .error);
        for (int n = 0; n < 40; ++n)
            log.note("view 1 2 1 0 0");
    }
    log.checkpoint("end");
    QVERIFY(log.good());
}

QString probe(const QString &file, const QString &ffprobe)
{
    QProcess p;
    p.start(ffprobe, { "-v", "error", "-count_frames", "-select_streams", "v:0", "-show_entries",
                         "stream=width,height,nb_read_frames", "-of", "csv=p=0", file });
    p.waitForFinished(30000);
    return QString::fromLatin1(p.readAllStandardOutput()).trimmed();
}
}

class TestReplay : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    Document m_doc;
    QString m_path;
private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        m_path = m_dir.filePath("s.db");
        record(m_path, m_doc);
    }

    // The reader used to begin before anyone listened to it: a window could
    // stay empty for good.
    void nothingIsReadBeforeItIsAskedFor()
    {
        Player player(m_path);
        QTest::qSleep(300); // Long enough to read this recording
        int steps = -1;
        connect(&player, &Player::opened, this, [&](const QVector<StepInfo> &all) { steps = int(all.size()); });
        QTest::qWait(50);
        QCOMPARE(steps, -1);
        player.open();
        QTRY_VERIFY(steps > 400);
    }

    // Finished, it is one file: nothing is missing when only that is copied.
    void oneFileHoldsEverything()
    {
        QVERIFY(!QFileInfo::exists(m_path + "-wal"));
        QVERIFY(!QFileInfo::exists(m_path + "-shm"));
        const QString copy = m_dir.filePath("copy.db");
        QVERIFY(QFile::copy(m_path, copy));
        Store before(m_path, false), after(copy, false);
        QVERIFY2(after.good(), qPrintable(after.error()));
        QVERIFY(after.count() > 400);
        QCOMPARE(after.count(), before.count());
    }

    void playsAndSeeks()
    {
        auto *window = new ReplayWindow(m_path);
        window->setAttribute(Qt::WA_DeleteOnClose, false);
        std::unique_ptr<ReplayWindow> owner(window);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        // It opens on the finished picture.
        QTRY_VERIFY_WITH_TIMEOUT(window->stepCount() > 400, 30000);
        QTRY_COMPARE(window->shownStep(), window->stepCount());
        window->seek(1);
        QTRY_COMPARE(window->shownStep(), 1);
        // A step in which something happens, not one of the many looks around.
        window->stepBy(1);
        QVERIFY(window->wantedStep() > 1);
        const int first = window->wantedStep();
        window->stepBy(1);
        QVERIFY(window->wantedStep() > first);

        window->seek(1);
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(window->isPlaying());
        // Twelve short drawings: a second or two at normal speed, and the
        // breaks and looks around take nothing.
        QTRY_COMPARE_WITH_TIMEOUT(window->shownStep(), window->stepCount(), 8000);
        QTRY_VERIFY(!window->isPlaying());
        QTest::keyClick(window, Qt::Key_Space); // From the start again
        QVERIFY(window->isPlaying());
        QTRY_VERIFY(window->shownStep() < window->stepCount());
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(!window->isPlaying());
    }

    // The list opens at once, fills in by itself, and notices new recordings.
    void listOfRecordings()
    {
        QTemporaryDir home;
        qputenv("HOME", home.path().toUtf8());
        const QString root = recordingsRoot();
        QVERIFY(QDir().mkpath(root));
        std::unique_ptr<RecordingsWindow> window(new RecordingsWindow({}));
        window->setAttribute(Qt::WA_DeleteOnClose, false);
        window->show();
        QCOMPARE(window->list()->count(), 0);
        QVERIFY(QFile::copy(m_path, root + "/one.db"));
        QTRY_COMPARE(window->list()->count(), 1);
        QVERIFY(setRecordingName(root + "/two.db", "Hands, second try"));
        QVERIFY(QFile::copy(m_path, root + "/two.db"));
        QTRY_COMPARE(window->list()->count(), 2);
        const auto named = [&](const QString &name) {
            for (int i = 0; i < window->list()->count(); ++i)
                if (window->list()->item(i)->data(Qt::UserRole + 1).toString() == name)
                    return window->list()->item(i);
            return static_cast<QListWidgetItem *>(nullptr);
        };
        QTRY_VERIFY(named("Hands, second try"));
        QTRY_VERIFY(named("Untitled"));
        const auto info = recordingInfo(root + "/two.db");
        QVERIFY(info.steps > 400 && info.bytes > 0 && !info.picture.isNull());
        window->findChild<QLineEdit *>()->setText("hands");
        QVERIFY(named("Untitled")->isHidden());
        QVERIFY(!named("Hands, second try")->isHidden());
        window->rename(root + "/one.db", "Feet");
        QCOMPARE(recordingName(root + "/one.db"), "Feet");
        QVERIFY(window->remove({ root + "/two.db" }));
        QTRY_COMPARE(window->list()->count(), 1);
        QVERIFY(!QFileInfo::exists(root + "/two.db") && !QFileInfo::exists(root + "/two.json"));
    }

    void videoWithoutFfmpeg_data()
    {
        QTest::addColumn<int>("size");
        QTest::addColumn<QString>("expected");
        QTest::newRow("odd project size") << int(VideoOptions::Size::Project) << "322,182";
        QTest::newRow("1080p") << int(VideoOptions::Size::FullHd) << "1920,1080";
        QTest::newRow("vertical") << int(VideoOptions::Size::Vertical) << "1080,1920";
    }
    void videoWithoutFfmpeg()
    {
        QFETCH(int, size);
        QFETCH(QString, expected);
        const QString ffprobe = QStandardPaths::findExecutable("ffprobe");
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", "/nowhere");
        QVERIFY(io::findFfmpeg().isEmpty());
        if (!io::qtVideoAvailable()) {
            qputenv("PATH", path);
            QSKIP("no video encoder in this Qt");
        }
        VideoOptions o;
        o.path = m_dir.filePath(QStringLiteral("v%1.mp4").arg(size));
        o.size = VideoOptions::Size(size);
        o.fps = 12;
        o.seconds = 1;
        o.hold = .5;
        Store store(m_path, false);
        const auto result = exportReplayVideo(store, o);
        qputenv("PATH", path);
        QVERIFY2(result.ok && !result.pictures, qPrintable(result.error));
        if (ffprobe.isEmpty())
            QSKIP("no ffprobe to check with");
        QCOMPARE(probe(o.path, ffprobe), expected + ",18");
    }

    // The ordinary MP4 export of the program, on a computer without FFmpeg.
    void ordinaryExportWithoutFfmpeg()
    {
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", "/nowhere");
        if (!io::qtVideoAvailable()) {
            qputenv("PATH", path);
            QSKIP("no video encoder in this Qt");
        }
        Document doc;
        doc.setSceneSettings(320, 180, 12, 6, Qt::white);
        io::ExportSettings s;
        s.format = io::ExportFormat::VideoMp4;
        s.to = 5;
        s.path = m_dir.filePath("direct.mp4");
        QString error;
        const bool direct = io::exportScene(doc.scene(), s, {}, &error);
        s.path = m_dir.filePath("background.mp4");
        const std::atomic<bool> cancel { false };
        const auto chunked = io::runChunkedExport(doc.scene(), s, 4, cancel, [](int, int) {});
        qputenv("PATH", path);
        QVERIFY2(direct, qPrintable(error));
        QVERIFY2(chunked.ok, qPrintable(chunked.error));
        const QString ffprobe = QStandardPaths::findExecutable("ffprobe");
        if (ffprobe.isEmpty())
            QSKIP("no ffprobe to check with");
        QCOMPARE(probe(m_dir.filePath("direct.mp4"), ffprobe), "320,180,6");
        QCOMPARE(probe(s.path, ffprobe), "320,180,6");
        QProcess codec;
        codec.start(ffprobe, { "-v", "error", "-show_entries", "stream=codec_name", "-of", "csv=p=0", s.path });
        codec.waitForFinished(30000);
        qInfo("codec without FFmpeg here: %s", codec.readAllStandardOutput().trimmed().constData());
    }

    // Where no video can be written there is a folder of pictures, and it says so.
    void picturesWhenNothingElseWorks()
    {
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", "/nowhere");
        qputenv("WIDERPRO_NO_QT_VIDEO", "1");
        VideoOptions o;
        o.path = m_dir.filePath("none.mp4");
        o.size = VideoOptions::Size::Project;
        o.fps = 10;
        o.seconds = 1;
        o.hold = 0;
        Store store(m_path, false);
        const auto result = exportReplayVideo(store, o);
        o.lossless = true;
        const auto lossless = exportReplayVideo(store, o);
        qputenv("PATH", path);
        qunsetenv("WIDERPRO_NO_QT_VIDEO");
        QVERIFY(result.ok && result.pictures);
        QVERIFY2(result.error.contains("FFmpeg"), qPrintable(result.error));
        QCOMPARE(QDir(result.written).entryList({ "*.png" }).size(), 10);
        QVERIFY(!lossless.ok);
        QVERIFY2(lossless.error.contains("FFmpeg"), qPrintable(lossless.error));
        QVERIFY(!QFileInfo::exists(m_dir.filePath("none.mp4")));
    }
};

QTEST_MAIN(TestReplay)
#include "tst_replay.moc"
