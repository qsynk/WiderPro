// Connected apps work with sound and with the shots of a storyboard, and write
// films.

#include "agent/Mcp.h"
#include "agent/Output.h"
#include "core/Document.h"
#include "core/SoundTrack.h"
#include "core/Storyboard.h"
#include "io/export/ExportWriters.h"

#include <QDataStream>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QUndoStack>
#include <QtTest>

#include <cmath>

using namespace wp;

namespace {

// Two seconds: loud and silent in turn, a third of a second each.
QByteArray voice()
{
    QByteArray data;
    for (int i = 0; i < 96000; ++i) {
        const int v = (i / 16000) % 2 == 0 ? int(9000 * std::sin(i * 0.02) + 5000 * std::sin(i * 0.05)) : 0;
        data += char(v & 255);
        data += char((v >> 8) & 255);
    }
    QByteArray out;
    QDataStream s(&out, QIODevice::WriteOnly);
    s.setByteOrder(QDataStream::LittleEndian);
    s.writeRawData("RIFF", 4);
    s << quint32(36 + data.size());
    s.writeRawData("WAVEfmt ", 8);
    s << quint32(16) << quint16(1) << quint16(1) << quint32(48000) << quint32(96000) << quint16(2) << quint16(16);
    s.writeRawData("data", 4);
    s << quint32(data.size());
    return out + data;
}

} // namespace

class TestAgentSound : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

    struct Client {
        Document doc;
        agent::McpSession session { AppContext { &doc } };
        QString call(const char *tool, const QJsonObject &args)
        {
            const QJsonObject r = session.call(QString::fromLatin1(tool), args);
            // Without the revision, which is another each time.
            static const QRegularExpression revision(QStringLiteral(" r[0-9a-z]+\\.\\d+"));
            const QString text = r.value("content").toArray().at(0).toObject().value("text").toString().remove(revision);
            return r.value("isError").toBool() ? QStringLiteral("ERROR ") + text : text;
        }
        QString run(const QString &script) { return call("wp_do", { { "script", script } }); }
        QString get(const QString &what) { return call("wp_get", { { "what", what } }); }
    };

private slots:
    void initTestCase()
    {
        agent::setFilesFolder(m_dir.path());
        QFile f(m_dir.filePath("my voice.wav"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(voice());
    }

    void soundIsBroughtInChangedAndListed()
    {
        Client c;
        QCOMPARE(c.get("sound"), QString("no sound"));
        QCOMPARE(c.run("snd+ my voice.wav at=5"), QString("ok snd 1 F5-52 on trk 1 \"my voice\""));
        QCOMPARE(c.run("snd 1 at=1 len=24 gain=80 fade=4,12").section('\n', 1), QString("snd 1 F1-24 gain=80 fade=4,12"));
        QCOMPARE(c.run("snd 1 split=13").section('\n', 1),
            QString("snd 1 F1-12 gain=80 fade=4,0, snd 2 F13-24 from=13 gain=80 fade=0,12"));
        QCOMPARE(c.run("snd+ my voice.wav at=30 track=my voice"), QString("ok snd 3 F30-77 on trk 1 \"my voice\""));
        QCOMPARE(c.get("sound"),
            QString("trk 1 \"my voice\"\n snd 1 F1-12 gain=80 fade=4,0\n snd 2 F13-24 from=13 gain=80 fade=0,12\n snd 3 F30-77"));
        QCOMPARE(c.doc.scene().sound.size(), 1);
        // The file is in the project once.
        QCOMPARE(c.doc.scene().sound[0].clips[0].source, c.doc.scene().sound[0].clips[2].source);
        QVERIFY(c.run("trk my").startsWith("ERROR"));
        QVERIFY(c.run("trk 1 mute gain=50 name=Hero says").contains("trk 1 \"Hero says\" gain=50 mute"));
        c.doc.undoStack()->undo();
        QVERIFY(c.get("sound").startsWith("trk 1 \"my voice\"\n"));
        QVERIFY(c.run("snd 3 del").startsWith("ok"));
        QVERIFY(!c.get("sound").contains("snd 3"));
        QVERIFY(c.run("trk 1 del").startsWith("ok"));
        QCOMPARE(c.get("sound"), QString("no sound"));
        // What cannot be, with a reason and without a change.
        const int steps = c.doc.undoStack()->count();
        QVERIFY(c.run("snd+ none.wav").startsWith("ERROR no sound of this name"));
        QVERIFY(c.run("snd+ ../voice.wav").startsWith("ERROR"));
        QVERIFY(c.run("snd 9 gain=3").startsWith("ERROR"));
        QCOMPARE(c.doc.undoStack()->count(), steps);
    }

    void mouthsFollowWhatIsSaid()
    {
        Client c;
        QVERIFY(c.run("snd+ my voice.wav").startsWith("ok"));
        c.doc.setCurrentLayer(c.doc.scene().drawingLayers().first()->uid);
        const Uid mouth = c.doc.currentLayerUid();
        QStringList names;
        for (int i = 0; i < 6; ++i)
            names << c.doc.createDrawing(mouth, i);
        const QString layer = c.get("layers").section(QLatin1Char(' '), 0, 0);
        const QString said = c.run(QString("mouths my voice on=%1 to=%2").arg(layer, names.join(',')));
        QVERIFY2(said.startsWith("ok mouths F1-48 on"), qPrintable(said));
        const auto &exposure = c.doc.layer(mouth)->exposure;
        QCOMPARE(exposure[12], names[0]); // Silent there
        QVERIFY(exposure[4] != names[0]);
        QVERIFY(c.run(QString("mouths my voice on=%1 to=a,b,c,d,e,f").arg(layer)).startsWith("ERROR"));
    }

    void shotsAreCutJoinedAndDescribed()
    {
        Client c;
        QVERIFY(c.run("snd+ my voice.wav").startsWith("ok"));
        // Inside a script, as one step.
        const QString made = c.run("ly+ Ball vec\nO 100 100 300 300\nshot split 21\nshot does 1 The ball waits\nshot says Hop!\nshot len 30");
        QVERIFY2(made.startsWith("ok"), qPrintable(made));
        QCOMPARE(c.get("shots"),
            QString("1 \"Timeline 1\" 20f does: The ball waits\n2* \"%1\" 30f says: Hop!").arg(c.doc.scene().timelineName));
        QVERIFY(c.get("sound").contains("F1-28 from=21"));
        c.doc.undoStack()->undo();
        QCOMPARE(c.get("shots"), QString("1* \"Timeline 1\" 48f"));
        c.doc.undoStack()->redo();
        QVERIFY(c.run("shot len 2 28").startsWith("ok"));
        const QString joined = c.run("shot join 1");
        QVERIFY2(joined.startsWith("ok"), qPrintable(joined));
        QVERIFY(c.get("shots").contains("48f does: The ball waits says: Hop!"));
        // A wrong line takes the whole script back.
        const int steps = c.doc.undoStack()->count();
        QVERIFY(c.run("shot says 1 One\nshot split 900").startsWith("ERROR"));
        QVERIFY(c.get("shots").contains("says: Hop!"));
        QCOMPARE(c.doc.undoStack()->count(), steps);
    }

    void filmsAreWritten()
    {
        Client c;
        QVERIFY(c.run("new animation 320x180 frames=12 discard").startsWith("ok"));
        QVERIFY(c.run("ly+ Ball vec\ncol #d05030\nO 100 100 300 500").startsWith("ok"));
        QVERIFY(c.run("render sound.wav").startsWith("ERROR there is no sound"));
        QVERIFY(c.run("snd+ my voice.wav").startsWith("ok"));
        const QString sound = c.run("render said.wav");
        QVERIFY2(sound.startsWith("rendered"), qPrintable(sound));
        QCOMPARE(QFileInfo(m_dir.filePath("said.wav")).size(), qint64(44 + 4 * 24000));
        const QString gif = c.run("render ball.gif 1-6 x0.5");
        QVERIFY2(gif.contains("6 frames 160x90"), qPrintable(gif));
        QCOMPARE(QImageReader(m_dir.filePath("ball.gif")).size(), QSize(160, 90));
        QVERIFY(c.run("render ball.gif 1-99").startsWith("ERROR frames 1-12"));
        if (io::findFfmpeg().isEmpty())
            QSKIP("no FFmpeg here");
        const QString film = c.run("render ball.mp4");
        QVERIFY2(film.contains("12 frames 320x180"), qPrintable(film));
        QVERIFY(QFileInfo(m_dir.filePath("ball.mp4")).size() > 1000);
    }
};

QTEST_MAIN(TestAgentSound)
#include "tst_agent_sound.moc"
