// What a client can reach: workspaces, questions among the edits, the report of
// usual faults, and errors that say what would be right.

#include "agent/Journal.h"
#include "agent/Mcp.h"
#include "agent/Output.h"
#include "app/MainWindow.h"
#include "app/shell/PageManager.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "render/Renderer.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

using namespace wp;

class TestClients : public QObject {
    Q_OBJECT
    std::unique_ptr<MainWindow> m_window;
    std::unique_ptr<agent::McpSession> m_session;

    QString call(const QString &tool, const QJsonObject &args, bool *error = nullptr)
    {
        const QJsonObject out = m_session->call(tool, args);
        if (error)
            *error = out.value("isError").toBool();
        return out.value("content").toArray().at(0).toObject().value("text").toString();
    }
    QString run(const QString &script, bool *error = nullptr)
    {
        return call("wp_do", { { "script", script } }, error);
    }
    QString get(const QString &what) { return call("wp_get", { { "what", what } }); }

    // A red square painted on a bitmap layer, which stays the current one.
    const QImage &painted()
    {
        return m_window->document()->currentDrawing()->layer(m_window->document()->currentArtLayer()).bitmap.image();
    }

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }
    void init()
    {
        m_window = std::make_unique<MainWindow>();
        m_window->resize(1400, 900);
        m_window->show();
        m_window->leaveStart();
        m_session = std::make_unique<agent::McpSession>(m_window->context());
        run("new animation 1920x1080 frames=24 discard");
    }
    void cleanup()
    {
        m_session.reset();
        m_window.reset();
    }

    void workspacesByName()
    {
        bool error = false;
        QString said = run("workspace composite", &error);
        QVERIFY2(!error, qPrintable(said));
        QCOMPARE(m_window->pages()->currentPage(), QString("composite"));
        QVERIFY(get("view").contains("workspace=composite of draw "));
        said = run("workspace nowhere", &error);
        QVERIFY(error);
        QVERIFY2(said.contains("draw|animate"), qPrintable(said));
        run("workspace draw\nworkspace reset", &error);
        QCOMPARE(m_window->pages()->currentPage(), QString("draw"));
    }

    void errorsSayWhatWouldBeRight()
    {
        bool error = false;
        QString said = run("run page.composite", &error);
        QVERIFY(error);
        QVERIFY2(said.contains("no command page.composite") && said.contains("shell.page.composite"), qPrintable(said));
        said = run("panel layer", &error);
        QVERIFY2(said.contains("layers"), qPrintable(said));
        said = run("set view.gird 1", &error);
        QVERIFY2(said.contains("showGrid"), qPrintable(said));
        said = run("undo 3", &error);
        QVERIFY2(said.contains("one step a line"), qPrintable(said));
    }

    void severalQuestionsAtOnce()
    {
        const QString said = get("scene; layers; cam");
        QVERIFY2(said.startsWith("1920x1080") && said.contains("\nL") && said.count('\n') >= 2, qPrintable(said));
        bool error = false;
        const QString script = run("ly+ Line vec\ntag a\nO 100 100 300 300\nget layers\nmove a 10 0\nget objs", &error);
        QVERIFY2(!error, qPrintable(script));
        QVERIFY2(script.contains("Line") && script.contains("1 fill"), qPrintable(script));
    }

    void filtersAndColoursWithoutCards()
    {
        bool error = false;
        QString said = run("ly+ Paint ras\ncol #ff0000\nR 300 300 400 400", &error);
        QVERIFY2(!error, qPrintable(said));
        const QImage before = painted();
        for (const char *line : { "filter sharpen radius=2", "filter twirl amount=50", "filter invert",
                 "filter threshold 100", "filter map 0 #000 1 #0f0", "colours clear #00ff00", "filter smooth" }) {
            said = run(line, &error);
            QVERIFY2(!error, qPrintable(QString(line) + ": " + said));
        }
        QVERIFY(painted() != before);
        const int layers = int(m_window->document()->scene().layersInOrder().size());
        run("new animation 1920x1080 frames=24 discard");
        run("ly+ Paint ras\ncol #808080\nR 300 300 400 400");
        said = run("colours shade steps=2 soft", &error);
        QVERIFY2(!error, qPrintable(said));
        QCOMPARE(int(m_window->document()->scene().layersInOrder().size()), layers + 2);
        said = run("filter blur", &error);
        QVERIFY(error);
        QVERIFY2(said.contains("sharpen|"), qPrintable(said));
    }

    void tracesPaintIntoLines()
    {
        bool error = false;
        run("ly+ Paint ras\ncol #000000\nR 300 300 400 400");
        const QString said = run("trace", &error);
        QVERIFY2(!error, qPrintable(said));
        QVERIFY(get("layers").contains("vec"));
    }

    void canvasAndDrawings()
    {
        bool error = false;
        QString said = run("canvas 1000 800 top-left", &error);
        QVERIFY2(!error, qPrintable(said));
        QCOMPARE(m_window->document()->scene().width, 1000);
        run("canvas turn right", &error);
        QCOMPARE(m_window->document()->scene().width, 800);
        said = run("resolution 400", &error);
        QVERIFY2(!error, qPrintable(said));
        QCOMPARE(m_window->document()->scene().height, 500);
        said = run("ly+ A vec\nO 100 100 200 200\ncel 1 A\nrepeat 1 2 2\nly+ B vec\nO 500 500 600 600",
            &error);
        QVERIFY2(!error, qPrintable(said));
        // The two layers that were made, by the ids the list gives.
        QStringList two;
        for (const QString &row : get("layers").split('\n'))
            if (row.contains(" vec "))
                two << row.section(' ', 0, 0);
        said = run("align left " + two.join(','), &error);
        QVERIFY2(!error, qPrintable(said));
        QVERIFY(m_window->document()->currentLayer()->drawings.size() >= 1);
        said = run("canvas 4 4", &error);
        QVERIFY(error);
        QVERIFY2(said.contains("canvas W H"), qPrintable(said));
    }

    void everyExportFormatAndBackIn()
    {
        QTemporaryDir dir;
        agent::setFilesFolder(dir.path());
        bool error = false;
        run("len 24\nly+ Ball vec\nO 100 100 300 300\nly+ Paint ras\nR 500 500 200 200");
        for (const char *line : { "render a.jpg", "render a.bmp", "render a.psd", "render a.svg", "render a.xdts",
                 "render a.csv", "render a.pdf", "render a.wpkg", "render a.tga 1-2",
                 "render a.tif 1-2", "render a.exr 1-2", "render a.cels", "render b.png", "render s.png strip",
                 "render t.pdf strip", "render u.pdf slides", "render v.png slides", "render w.pdf storyboard" }) {
            const QString said = run(line, &error);
            QVERIFY2(!error && said.startsWith("rendered"), qPrintable(QString(line) + ": " + said));
        }
        for (const char *line : { "import b.png", "import a.psd", "import a.xdts", "import a.wpkg" }) {
            const QString said = run(line, &error);
            QVERIFY2(!error && said.startsWith("ok"), qPrintable(QString(line) + ": " + said));
        }
        for (const char *format : { "tnz", "oca" }) {
            const QString said = run(QString("render again.") + format, &error);
            QVERIFY2(!error, qPrintable(said));
            const QString file = QDir(dir.path()).relativeFilePath(said.section(' ', 1, 1));
            const QString back = run("import " + file, &error);
            QVERIFY2(!error && back.startsWith("ok"), qPrintable(file + ": " + back));
        }
                // Only the folder is reached.
        QString said = run("import ../b.png", &error);
        QVERIFY(error);
        said = run("import a.csv", &error);
        QVERIFY2(error && said.contains("psd"), qPrintable(said));
        agent::setFilesFolder({});
    }

    void seeMarksWhatChanged()
    {
        const auto see = [&](const QString &ref) {
            return m_session->call("wp_see", { { "size", 256 }, { "ref", ref } }).value("content").toArray();
        };
        run("ly+ Line vec\nO 100 100 200 200");
        see({});
        const QString same = see("last").at(0).toObject().value("text").toString();
        QVERIFY2(same.contains("unchanged"), qPrintable(same));
        run("O 700 700 800 800");
        const QString changed = see("last").at(0).toObject().value("text").toString();
        QVERIFY2(changed.contains("changed: "), qPrintable(changed));
        const QStringList box = changed.section("changed: ", 1).split(' ');
        QVERIFY2(box.value(0).toInt() > 600 && box.value(0).toInt() <= 700, qPrintable(changed));
        // The same question again gets the same picture, until something changes.
        const QJsonArray one = see({}), two = see({});
        QCOMPARE(one, two);
        run("O 400 400 500 500");
        QVERIFY(see({}) != one);
    }

    // A recording of a client that used the new verbs ends with the same project.
    void newVerbsAreRecordedAndReplayTheSame()
    {
        Document &doc = *m_window->document();
        QVector<agent::Step> log;
        agent::Journal journal({ &doc }, [&](const agent::Step &step) {
            log << step;
            return true;
        });
        const QByteArray first = "timeline show " + doc.scene().timelineName.toUtf8();
        for (const char *line : { "ly+ Paint ras\ncol #884422\nR 300 300 300 300", "filter sharpen radius=2",
                 "colours shade steps=2", "ly+ Line vec\ntag a\nO 100 100 300 300", "modify a boil=2", "simplify a 3",
                 "cel 1 A\nrepeat 1 2 2", "flag 3 Start", "cut cut 068", "ease 1 4 40 40\nbackground #eeeeff",
                 "correction director AB", "stretch 1 4 6", "celmove 1 2 10 10", "timeline add Second",
                 "timeline show Second", first.constData(), "canvas 1600 900", "resolution 800", "flatten" }) {
            bool error = false;
            const QString said = run(line, &error);
            // Without keys there is nothing to ease.
            QVERIFY2(!error || QByteArray(line).startsWith("ease"), qPrintable(QString(line) + ": " + said));
        }
        agent::Replay replay;
        for (const agent::Step &step : std::as_const(log))
            QVERIFY(replay.apply(step));
        const auto scene = io::sceneFromJson(QJsonDocument::fromJson(replay.project()).object());
        QVERIFY(scene);
        QCOMPARE(scene->width, doc.scene().width);
        QCOMPARE(Renderer::renderFrame(*scene, 0, .25), Renderer::renderFrame(doc.scene(), 0, .25));
    }

    void checkFindsUsualFaults()
    {
        bool error = false;
        QString said = run("ly+ Line vec\nsz 4\nP 100 100 500 100 500 500 100 500 104 110\nP 1500 1500 1600 1600\n"
                           "bal 600 600 700 640 \"far too many words for a very small balloon like this one here\" fit=off\n"
                           "ly+ Hidden vec\nO 100 100 200 200\nlay . hide",
            &error);
        QVERIFY2(!error, qPrintable(said));
        said = run("check");
        QVERIFY2(said.contains("nearly closes"), qPrintable(said));
        QVERIFY2(said.contains("outside the page"), qPrintable(said));
        QVERIFY2(said.contains("words do not fit"), qPrintable(said));
        QVERIFY2(said.contains("is not seen"), qPrintable(said));
        QCOMPARE(get("check"), said);
        run("new animation 1920x1080 frames=24 discard");
        run("ly+ Line vec\nO 100 100 300 300");
        said = run("check");
        QVERIFY2(!said.contains("stroke") && !said.contains("outside"), qPrintable(said));
        // Among other lines it still only reads the script.
        const int before = m_window->document()->undoStack()->count();
        run("check\nO 500 500 600 600");
        QCOMPARE(m_window->document()->undoStack()->count(), before);
    }
};

QTEST_MAIN(TestClients)
#include "tst_agent_clients.moc"
