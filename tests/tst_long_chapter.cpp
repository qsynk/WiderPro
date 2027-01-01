// A whole illustrated chapter drawn by a connected client: 800 x 3200 pixels,
// 4800 frames, ten layers and about 200,000 paths, in requests of some 450
// paths, with the window open and training recording on or off.
//
// Every run prints how long the client waits for each request, the longest
// pause of the window meanwhile, and the memory. WIDERPRO_CHAPTER=full builds
// all 103 sections; otherwise a quarter of them.

#include "PerfSupport.h"

#include "agent/Mcp.h"
#include "agent/Store.h"
#include "agent/replay/Library.h"
#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/Preferences.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "render/Renderer.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUndoStack>

#include <algorithm>

using namespace wp;

namespace {

constexpr int kHold = 42; // Frames that a section stands

double memoryMb()
{
    QFile f("/proc/self/statm");
    if (!f.open(QIODevice::ReadOnly))
        return 0;
    return f.readAll().split(' ').value(1).toDouble() * 4096 / 1e6;
}

struct Kind {
    const char *name;
    int fills, lines;
};
// From the bottom to the top, as many paths as such a section has.
const Kind kinds[] = { { "Background", 90, 0 }, { "Forms", 456, 0 }, { "Local colour", 454, 0 },
    { "Silhouette", 60, 130 }, { "Features", 20, 170 }, { "Shade", 80, 0 }, { "Light", 40, 0 },
    { "Lettering", 90, 0 }, { "Atmosphere", 6, 0 } };

// The same numbers on every computer.
struct Dice {
    quint32 state;
    int next(int below)
    {
        state = state * 1664525u + 1013904223u;
        return int((state >> 8) % quint32(below));
    }
};

// One section of the chapter on one layer, as a client sends it.
QString section(const QString &layer, int frame, const Kind &kind, int seed)
{
    Dice dice { quint32(seed * 977 + 13) };
    QString s = QStringLiteral("ly %1\nfr %2\n").arg(layer).arg(frame);
    for (int i = 0; i < kind.fills + kind.lines; ++i) {
        const bool fill = i < kind.fills;
        if (i % 4 == 0)
            s += QStringLiteral("col #%1\n").arg(dice.next(0xffffff), 6, 16, QLatin1Char('0'));
        const int x = 20 + dice.next(900), y = 20 + dice.next(900), n = fill ? 5 + dice.next(3) : 4;
        s += QLatin1Char(fill ? 'F' : 'S');
        for (int k = 0; k < n; ++k) {
            s += QStringLiteral(" %1 %2").arg(x + dice.next(60)).arg(y + dice.next(40));
            if (!fill)
                s += QStringLiteral(" %1").arg(1 + dice.next(8));
        }
        s += QLatin1Char('\n');
    }
    return s;
}

// The sections that are drawn already, put in directly.
std::unique_ptr<Scene> chapter(int sections, QStringList *layers)
{
    auto scene = Scene::createDefault();
    while (!scene->root->children.empty())
        scene->root->takeChild(0);
    scene->width = 800;
    scene->height = 3200;
    scene->fps = 12;
    scene->setFrameCount(4800);
    const auto colour = scene->palettes.palettes.first().swatches.first().id;
    int seed = 1;
    for (const Kind &kind : kinds) {
        auto l = std::make_unique<Layer>(LayerType::Drawing, QString::fromLatin1(kind.name));
        l->uid = newUid();
        l->artMode.fill(ArtMode::Vector);
        l->exposure.resize(4800);
        for (int s = 0; s < sections; ++s) {
            Dice dice { quint32(++seed * 977) };
            Drawing d;
            d.name = QString::number(s + 1);
            ArtContent &art = d.layer(ArtLayer::Line);
            for (int i = 0; i < kind.fills + kind.lines; ++i) {
                const QPointF at(dice.next(760) - 390, dice.next(3100) - 1590);
                if (i < kind.fills) {
                    FillRegion f;
                    f.uid = newUid();
                    f.color = freeColor(QColor::fromRgb(QRgb(dice.next(0xffffff))));
                    QPolygonF p;
                    for (int k = 5 + dice.next(3); k > 0; --k)
                        p << at + QPointF(dice.next(48), dice.next(120));
                    f.path.addPolygon(p);
                    f.path.closeSubpath();
                    art.fills << f;
                } else {
                    VectorStroke v;
                    v.uid = newUid();
                    v.color = colour;
                    for (int k = 0; k < 4; ++k)
                        v.points.append({ at + QPointF(dice.next(48), dice.next(120)), .2f + .1f * dice.next(8) });
                    art.strokes << v;
                }
            }
            for (int f = s * kHold; f < (s + 1) * kHold; ++f)
                l->exposure[f] = d.name;
            l->drawings[d.name] = std::move(d);
        }
        layers->append(QString::number(l->uid));
        scene->root->addChild(std::move(l), 0);
    }
    return scene;
}

void startRecording(MainWindow &w)
{
    // The agreement is given once; from then on one command starts recording.
    Preferences::instance()->setValue("training/consent", "2027-01-01T00:00:00");
    for (const auto &cmd : CommandRegistry::commands())
        if (cmd.id == QLatin1String("training.record"))
            cmd.run(w.context());
}

double part(QVector<double> v, double p)
{
    std::sort(v.begin(), v.end());
    return v.isEmpty() ? 0 : v[qBound<qsizetype>(0, qsizetype(std::ceil(p * v.size())) - 1, v.size() - 1)];
}

} // namespace

class TestLongChapter : public QObject {
    Q_OBJECT
    QTemporaryDir m_home;
    double m_plainMedian = 0, m_plainAdded = 0;

private slots:
    void initTestCase()
    {
        qputenv("HOME", m_home.path().toUtf8()); // Recordings of its own
        QStandardPaths::setTestModeEnabled(true);
    }

    void drawsOneMoreSection_data()
    {
        QTest::addColumn<bool>("recording");
        QTest::newRow("plain") << false;
        QTest::newRow("recording") << true;
    }
    void drawsOneMoreSection()
    {
        QFETCH(bool, recording);
        const int sections = qgetenv("WIDERPRO_CHAPTER") == "full" ? 103 : 26;
        const double bare = memoryMb();
        MainWindow w;
        w.resize(1600, 900);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        Document &doc = *w.document();
        const double window = memoryMb();
        double started = 0;
        QStringList layers;
        {
            auto scene = chapter(sections, &layers);
            QElapsedTimer t;
            t.start();
            doc.resetScene(std::move(scene));
            QTest::qWait(300);
            qInfo("open %d sections: %lld ms; memory: program %.0f, window %.0f, project %.0f MB", sections,
                t.elapsed(), bare, window - bare, memoryMb() - window);
        }
        agent::McpSession session(w.context());
        session.receive(R"({"jsonrpc":"2.0","id":1,"method":"initialize"})");
        session.call("wp_get", {});

        started = memoryMb(); // Before the recording and the drawing
        if (recording) {
            QElapsedTimer t;
            t.start();
            startRecording(w);
            QTest::qWait(1500);
            qInfo("start recording: %lld ms", t.elapsed() - 1500);
        }

        double pause = 0;
        QElapsedTimer beat;
        beat.start();
        QTimer heart;
        connect(&heart, &QTimer::timeout, this, [&]() { pause = std::max(pause, beat.nsecsElapsed() / 1e6); beat.restart(); });
        heart.start(0);

        const auto ask = [&](const QString &script) {
            QByteArray reply;
            const QJsonObject message { { "jsonrpc", "2.0" }, { "id", 2 }, { "method", "tools/call" },
                { "params", QJsonObject { { "name", "wp_do" }, { "arguments", QJsonObject { { "script", script } } } } } };
            QElapsedTimer t;
            t.start();
            session.receive(QJsonDocument(message).toJson(QJsonDocument::Compact), [&](const QByteArray &r) { reply = r; });
            while (reply.isEmpty() && t.elapsed() < 60000)
                QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 20);
            const double ms = t.nsecsElapsed() / 1e6;
            if (!reply.contains("\"isError\":false"))
                QTest::qFail(reply.left(400).constData(), __FILE__, __LINE__);
            return ms;
        };

        QVector<double> large, small, holds, frames;
        const double before = memoryMb();
        for (int s = 0; s < 3; ++s) {
            const int first = (sections + s) * kHold + 1;
            frames << ask(QStringLiteral("fr %1").arg(first));
            for (int l = 0; l < layers.size(); ++l) {
                const Kind &kind = kinds[l];
                const double ms = ask(section(layers[l], first, kind, s * 31 + l));
                (kind.fills + kind.lines > 300 ? large : small) << ms;
                holds << ask(QStringLiteral("hold %1").arg(first + kHold - 1));
            }
        }
        QTest::qWait(200);
        qInfo("450 paths: median %.0f ms, worst %.0f ms; up to 200 paths: median %.0f, worst %.0f", part(large, .5),
            part(large, 1), part(small, .5), part(small, 1));
        qInfo("extend a hold: median %.0f, worst %.0f ms; choose a frame: worst %.0f ms", part(holds, .5),
            part(holds, 1), part(frames, 1));
        qInfo("longest pause of the window %.0f ms; %d undo steps, %.0f MB more", pause, doc.undoStack()->count(),
            memoryMb() - before);
        const double added = memoryMb() - started;
        const double median = part(large, .5);
        qInfo("memory for recording and drawing together: %.0f MB", added);
        if (!recording) {
            m_plainMedian = median;
            m_plainAdded = added;
        } else if (m_plainMedian > 0) {
            // Recording may cost a fifth more time and 100 MB, no more. Some
            // milliseconds of a busy machine are not a fifth of anything (it
            // once cost 200 ms).
            QVERIFY2(median < m_plainMedian * 1.2 + wptest::perfLimitMs(30),
                qPrintable(QStringLiteral("%1 ms, %2 without recording").arg(median).arg(m_plainMedian)));
#ifdef Q_OS_LINUX
            QVERIFY2(added - m_plainAdded < 100,
                qPrintable(QStringLiteral("%1 MB, %2 without recording").arg(added).arg(m_plainAdded)));
#endif
        }
        // The goal is 2 s and 100 ms on a desktop; busy test machines get more (all
        // tests side by side have measured over 500 ms on a loaded machine).
        QVERIFY2(part(large, .95) < wptest::perfLimitMs(2000), qPrintable(QString::number(part(large, .95))));
        QVERIFY2(pause < wptest::perfLimitMs(800), qPrintable(QString::number(pause)));
        if (recording) {
            // Nothing the client drew may be missing from what was recorded.
            QElapsedTimer t;
            t.start();
            startRecording(w); // The same command stops it
            const QDir dir(agent::recordingsRoot());
            const auto files = dir.entryList({ "*.db" }, QDir::Files, QDir::Time);
            QVERIFY(!files.isEmpty());
            const QString path = dir.filePath(files.first());
            const auto complete = [&] {
                agent::Store store(path, false);
                return store.count() > 0 && store.read(store.count()).action == "end";
            };
            QTRY_VERIFY_WITH_TIMEOUT(complete(), 60000);
            qInfo("the last steps were written %lld ms after stopping; the recording is %.0f MB", t.elapsed(),
                QFileInfo(path).size() / 1e6);
            agent::Store store(path, false);
            agent::Replay replay;
            QVERIFY(store.seek(replay, store.count()));
            const auto recorded = replay.scene(doc.currentFrame());
            QVERIFY(recorded);
            QCOMPARE(Renderer::renderFrame(*recorded, doc.currentFrame(), .5),
                Renderer::renderFrame(doc.scene(), doc.currentFrame(), .5));
            QDir(agent::recordingsRoot()).removeRecursively();
        }
        doc.undoStack()->setClean(); // Closing must not ask to save
    }
};

QTEST_MAIN(TestLongChapter)
#include "tst_long_chapter.moc"
