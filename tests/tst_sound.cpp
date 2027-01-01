#include "core/Document.h"
#include "io/ProjectContainer.h"
#include "io/ProjectIO.h"

#include <QDataStream>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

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
