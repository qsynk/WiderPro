#include "app/PlaybackController.h"
#include "app/sound/Mouth.h"
#include "app/sound/SoundFiles.h"
#include "app/sound/SoundPlayer.h"
#include "core/Document.h"
#include "io/ProjectContainer.h"
#include "io/ProjectIO.h"
#include "io/export/ExportWriters.h"
#include "io/export/QtVideo.h"
#include "panels/timeline/TimelinePanel.h"

#include <QAction>
#include <QContextMenuEvent>
#include <QDataStream>
#include <QFile>
#include <QMenu>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>

using namespace wp;

class TestSound : public QObject {
    Q_OBJECT

    static QByteArray wave()
    {
        QByteArray bytes;
        QDataStream stream(&bytes, QIODevice::WriteOnly);
        stream.setByteOrder(QDataStream::LittleEndian);
        stream.writeRawData("RIFF", 4);
        stream << quint32(36 + 96000);
        stream.writeRawData("WAVEfmt ", 8);
        stream << quint32(16) << quint16(1) << quint16(1) << quint32(48000) << quint32(96000)
               << quint16(2) << quint16(16);
        stream.writeRawData("data", 4);
        stream << quint32(96000);
        for (int i = 0; i < 48000; ++i)
            stream << qint16(1000);
        return bytes;
    }
    static QByteArray read(const QString &path)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return { };
        return file.readAll();
    }
private slots:
    void clock()
    {
        for (double fps : { 24., 25., 24000. / 1001., 30000. / 1001. }) {
            SoundClock c { fps, 1, 0, 20000, 0, false };
            for (int i = 1; i <= int(600 * fps); ++i) {
                const auto sample = qRound64(double(i) * 48000 / fps);
                QCOMPARE(c.frame(sample), i);
                QCOMPARE(c.frame(sample - 1), i - 1);
            }
        }
        SoundClock loop { 24, 1, 5, 7, 6, true };
        QCOMPARE(loop.frame(3999), 7);
        QCOMPARE(loop.frame(4000), 5);
        QCOMPARE(loop.frame(6000 * 4000 + 4000), 5);
        loop.speed = 0.5;
        QCOMPARE(loop.frame(8000), 5);
    }
    void importAndEdit()
    {
        QTemporaryDir dir;
        QFile file(dir.filePath("voice.wav"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(wave()), 96044);
        file.close();
        Document doc;
        PlaybackController playback(&doc);
        TimelineView view(&doc, &playback);
        view.resize(1000, 340);
        view.show();
        importSound(&doc, nullptr, file.fileName(), 0);
        QTRY_COMPARE(doc.scene().sound.size(), 1);
        const auto &tracks = doc.scene().sound;
        QCOMPARE(tracks[0].name, QString("voice"));
        QCOMPARE(doc.undoStack()->count(), 1);
        const auto cell = view.cellRect(view.rowCount(), 4);
        const auto delta = QPoint(view.frameWidth() * 2, 0);
        QTest::mousePress(&view, Qt::LeftButton, { }, cell.center());
        QTest::mouseMove(&view, cell.center() + delta);
        QTest::mouseRelease(&view, Qt::LeftButton, { }, cell.center() + delta);
        QCOMPARE(tracks[0].clips[0].start, 4000);
        QCOMPARE(doc.undoStack()->count(), 2);
        doc.undoStack()->undo();
        QCOMPARE(tracks[0].clips[0].start, 0);
        const auto edge
            = view.cellRect(view.rowCount(), 0).center() - QPoint(view.frameWidth() / 2 - 1, 0);
        QTest::mousePress(&view, Qt::LeftButton, { }, edge);
        QTest::mouseMove(&view, edge + delta);
        QTest::mouseRelease(&view, Qt::LeftButton, { }, edge + delta);
        QCOMPARE(tracks[0].clips[0].in, 4000);
        QCOMPARE(tracks[0].clips[0].end(), 48000);
        const auto path = dir.filePath("mix.wav");
        QVERIFY(writeSound(path, tracks, 3000, 5000).isEmpty());
        QString error;
        auto saved = SoundSource::decode(read(path), &error);
        QVERIFY2(saved, qPrintable(error));
        QCOMPARE(saved->samples, 5000);
        const SoundTracks reloaded { { "Mix", { { saved, 0, 0, 5000 } } } };
        int16_t samples[4] { };
        QVERIFY(mixSound(reloaded, 999, 2, samples));
        QCOMPARE(samples[0], 0);
        QCOMPARE(samples[2], 1000);
        playback.play();
        QTRY_VERIFY(doc.currentFrame() > 0);
        playback.stop();
    }
    void splitInFade()
    {
        Document doc;
        const auto file = SoundSource::decode(wave(), nullptr);
        QVERIFY(file);
        SoundClip clip { file, 0, 0, 48000, 36000, 32000, 1000, { { 0, 500 }, { 47000, 1250 } } };
        doc.setSound({ { "Voice", { clip } } }, "Import");
        QVector<int16_t> before(96000), after(96000);
        QVERIFY(mixSound(doc.scene().sound, 0, 48000, before.data()));
        PlaybackController playback(&doc);
        TimelineView view(&doc, &playback);
        view.resize(1000, 380);
        view.show();
        doc.setCurrentFrame(12);
        const QPoint pos = view.cellCenter(view.rowCount(), 12);
        QTest::mouseClick(&view, Qt::LeftButton, { }, pos);
        QContextMenuEvent context(QContextMenuEvent::Mouse, pos, view.mapToGlobal(pos));
        QCoreApplication::sendEvent(&view, &context);
        auto *menu = view.findChild<QMenu *>("soundMenu");
        QVERIFY(menu);
        QVERIFY(!menu->actions().isEmpty());
        menu->actions().first()->trigger();
        QCOMPARE(doc.scene().sound.first().clips.size(), 2);
        QVERIFY(mixSound(doc.scene().sound, 0, 48000, after.data()));
        QCOMPARE(after, before);
        QString error;
        auto copy = io::sceneFromJson(io::sceneToJson(doc.scene()), &error);
        QVERIFY2(copy, qPrintable(error));
        QVERIFY(mixSound(copy->sound, 0, 48000, after.data()));
        QCOMPARE(after, before);
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().sound.first().clips.size(), 1);
    }
    void oneRecordingPerProject()
    {
        QTemporaryDir dir;
        Document doc;
        auto a = SoundSource::decode(wave(), nullptr);
        auto b = SoundSource::decode(wave(), nullptr);
        QVERIFY(a && b && a != b);
        SoundTracks tracks { { "Voice", { { a, 0, 0, 48000 } } } };
        doc.setSound(tracks, "Import");
        const auto path = dir.filePath("project.wpro");
        io::SaveStats stats;
        io::SaveCache cache;
        QString error;
        QVERIFY2(io::saveProject(doc.scene(), path, { &cache, false, &stats }, &error),
            qPrintable(error));
        const int one = stats.encoded;
        tracks.append(SoundTrack { "Copy", { { b, 48000, 100, 12000 } } });
        doc.setSound(tracks, "Copy");
        QVERIFY2(io::saveProject(doc.scene(), path, { &cache, false, &stats }, &error),
            qPrintable(error));
        QCOMPARE(stats.encoded, 1);
        QCOMPARE(stats.copied, one - 1);
        auto copy = io::loadProject(path, nullptr, nullptr, &error);
        QVERIFY2(copy, qPrintable(error));
        QCOMPARE(copy->sound.size(), 2);
        QVERIFY(copy->sound[0].clips[0].source == copy->sound[1].clips[0].source);
        auto json = io::sceneToJson(*copy);
        auto scene = json["scene"].toObject();
        auto sound = scene["sound"].toObject();
        sound["files"] = QJsonObject { };
        scene["sound"] = sound;
        json["scene"] = scene;
        QVERIFY(!io::sceneFromJson(json, &error));
        QVERIFY(!error.isEmpty());
    }
    void mouth()
    {
        Document doc;
        auto *layer = doc.currentLayer();
        QVERIFY(layer);
        const auto name = doc.createDrawing(layer->uid, 40);
        const auto before = layer->exposure;
        SoundTrack track { "Voice", { { SoundSource::decode(wave(), nullptr), 2000, 0, 8000 } } };
        const auto plan = analyseMouth(track, 24, 48);
        QCOMPARE(plan.first, 1);
        QCOMPARE(plan.shapes.size(), 4);
        QCOMPARE(plan.shapes[0], 1);
        const int n = doc.undoStack()->count();
        QVERIFY(applyMouth(doc, layer->uid, plan, QStringList(6, name), track.name));
        QCOMPARE(doc.undoStack()->count(), n + 1);
        QCOMPARE(layer->exposure[2], name);
        QVERIFY(doc.scene().timesheet.dialogueAt(2));
        doc.undoStack()->undo();
        QCOMPARE(layer->exposure, before);
        QVERIFY(!doc.scene().timesheet.dialogueAt(2));
    }
    void video_data()
    {
        QTest::addColumn<bool>("qt");
        QTest::newRow("ffmpeg") << false;
        QTest::newRow("qt") << true;
    }

    void video()
    {
        QFETCH(bool, qt);
        const auto ffmpeg = QStandardPaths::findExecutable("ffmpeg");
        if (ffmpeg.isEmpty() || (qt && !io::qtVideoAvailable()))
            QSKIP("Requires a video encoder and FFmpeg to inspect the result");
        QTemporaryDir dir;
        auto s = Scene::createDefault();
        s->width = s->height = 64;
        s->sound = { { "Voice", { { SoundSource::decode(wave(), nullptr), 16000, 0, 48000 } } } };
        io::ExportSettings settings;
        settings.from = 6;
        settings.to = 17;
        settings.path = dir.filePath("test.mp4");
        settings.format = io::ExportFormat::VideoMp4;
        if (qt) {
            auto result = io::encodeWithQt(
                settings.path, QSize(64, 64), 24, 12,
                [](int) {
                    QImage picture(64, 64, QImage::Format_RGB32);
                    picture.fill(Qt::red);
                    return picture;
                },
                { }, { }, s->sound, 6);
            QVERIFY2(result.ok, qPrintable(result.error));
        } else {
            QString error;
            QVERIFY2(io::exportScene(*s, settings, { }, &error), qPrintable(error));
        }
        QProcess process;
        process.start(ffmpeg,
            { "-v", "error", "-i", settings.path, "-map", "0:a:0", "-f", "s16le", "-ac", "1", "-ar",
                "48000", "-" });
        QVERIFY(process.waitForFinished());
        QCOMPARE(process.exitCode(), 0);
        auto audio = process.readAllStandardOutput();
        QVERIFY(audio.size() >= 46000 && audio.size() < 51000);
        // The selected picture range starts 4000 samples before the clip.
        auto energy = [&](int from) {
            qint64 sum = 0;
            for (int i = from; i < from + 1000; ++i)
                sum += std::abs(int(qFromLittleEndian<qint16>(audio.constData() + 2 * i)));
            return sum;
        };
        QVERIFY(energy(1000) < 50000);
        QVERIFY(energy(5000) > 200000);
    }
    void roundTrip()
    {
        QTemporaryDir dir;
        Document doc;
        QString error;
        const auto file = SoundSource::decode(wave(), &error);
        QVERIFY2(file, qPrintable(error));
        SoundClip clip { file, 20, 100, 300, 10, 5, 500, { { 10, 1000 } } };
        SoundTracks tracks { { "Voice", { clip, clip } } };
        const auto before = io::sceneToJson(doc.scene());
        QVERIFY(!before.value("scene").toObject().contains("sound"));
        const auto path = dir.filePath("sound.wpro");
        QVERIFY(io::saveProject(doc.scene(), path, { }, &error));
        const auto original = read(path);
        doc.setSound(tracks, "Import");
        doc.undoStack()->undo();
        QCOMPARE(io::sceneToJson(doc.scene()), before);
        QVERIFY(io::saveProject(doc.scene(), path, { }, &error));
        QCOMPARE(read(path), original);
        doc.undoStack()->redo();
        QCOMPARE(doc.scene().sound.size(), 1);
        auto snapshot = doc.scene().snapshot();
        QCOMPARE(snapshot->sound.size(), 1);
        io::SaveCache cache;
        io::SaveStats stats;
        QVERIFY2(
            io::saveProject(*snapshot, path, { &cache, false, &stats }, &error), qPrintable(error));
        const int encoded = stats.encoded;
        auto restored = io::loadProject(path, &cache, nullptr, &error);
        QVERIFY2(restored, qPrintable(error));
        const auto &clips = restored->sound.first().clips;
        QCOMPARE(clips.size(), 2);
        QVERIFY(clips[0].source == clips[1].source);
        QCOMPARE(clips[0].source->bytes, wave());
        int16_t samples[80] { };
        QVERIFY(mixSound(restored->sound, 0, 40, samples));
        QCOMPARE(samples[40], 0);
        QCOMPARE(samples[50], 500);
        QCOMPARE(samples[60], 1000);
        restored->name = "Other";
        QVERIFY2(
            io::saveProject(*restored, path, { &cache, false, &stats }, &error), qPrintable(error));
        QCOMPARE(stats.encoded, 1);
        QCOMPARE(stats.copied, encoded - 1);
        auto text = io::sceneToJson(*restored);
        auto plain = io::sceneFromJson(text, &error);
        QVERIFY2(plain, qPrintable(error));
        QCOMPARE(io::sceneToJson(*plain), text);
    }
};
QTEST_MAIN(TestSound)
#include "tst_sound.moc"
