// What a connected client can draw, change, look at and save.

#include "PerfSupport.h"

#include "agent/Mcp.h"
#include "agent/Output.h"
#include "app/Preferences.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "render/Renderer.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

#include <algorithm>
#include <cmath>

using namespace wp;

namespace {

struct Client {
    Document doc;
    agent::McpSession session { AppContext { &doc } };

    explicit Client(int width = 1000, int height = 1000)
    {
        doc.resetScene(Scene::createDefault());
        doc.setSceneSettings(width, height, 24, 48, Qt::white);
        doc.undoStack()->clear();
        get("scene"); // Has seen the project
    }
    static QString text(const QJsonObject &r) { return r["content"].toArray().at(0).toObject()["text"].toString(); }
    QJsonObject call(const QString &script, const QString &id = {})
    {
        QJsonObject args { { "script", script } };
        if (!id.isEmpty())
            args["id"] = id;
        return session.call("wp_do", args);
    }
    // The answer; an error shows up as "ERROR ...".
    QString run(const QString &script)
    {
        const QJsonObject r = call(script);
        return (r["isError"].toBool() ? "ERROR " : "") + text(r);
    }
    QString get(const QString &what) { return text(session.call("wp_get", { { "what", what } })); }
    QImage see(QJsonObject args)
    {
        const auto r = session.call("wp_see", args);
        const auto list = r["content"].toArray();
        if (list.size() < 2)
            qWarning() << text(r);
        return QImage::fromData(QByteArray::fromBase64(list.last().toObject()["data"].toString().toLatin1()));
    }
    QImage page(double scale = 1) { return Renderer::renderFrame(doc.scene(), doc.currentFrame(), scale); }
    // The numbers after "ids" in an answer.
    static QString ids(const QString &answer) { return answer.section(" ids ", 1).section(' ', 0, 0); }
};

int darkness(const QColor &c)
{
    return 255 - (c.red() + c.green() + c.blue()) / 3;
}

// How wide the ink is along a column or row, in pixels.
double inkAcross(const QImage &img, int x, int y0, int y1)
{
    double sum = 0;
    for (int y = y0; y < y1; ++y)
        sum += darkness(img.pixelColor(x, y)) / 255.0;
    return sum;
}

#define RUN(client, script)                                                                        \
    [&] {                                                                                          \
        const QString answer = (client).run(script);                                               \
        if (!answer.startsWith("ok"))                                                              \
            QTest::qFail(qPrintable(answer), __FILE__, __LINE__);                                  \
        return answer;                                                                             \
    }()

} // namespace

class TestAgentArt : public QObject {
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QVERIFY(m_folder.isValid());
        agent::setFilesFolder(m_folder.path());
        Preferences::instance()->setValue("mcp/files", true);
    }
    void cleanupTestCase() { agent::setFilesFolder({}); }

    // ---- Lines ----

    void taperedLash_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::newRow("vector") << "vec";
        QTest::newRow("bitmap") << "ras";
    }
    void taperedLash()
    {
        QFETCH(QString, mode);
        Client c;
        RUN(c, "ly+ Lash " + mode + "\ncol #000000\nsz 24 0\nS 200 600 0 500 500 9 800 600 0");
        for (const double scale : { 1.0, 4.0 }) {
            const QImage img = c.page(scale);
            const auto width = [&](double x) { return inkAcross(img, int(x * scale), 0, img.height()) / scale; };
            QVERIFY2(width(500) > 20 && width(500) < 27, qPrintable(QString::number(width(500))));
            QVERIFY2(width(215) < 4 && width(785) < 4, qPrintable(QString("%1 %2").arg(width(215)).arg(width(785))));
            // Grows and shrinks evenly, without steps.
            for (int x = 220; x < 480; x += 20)
                QVERIFY2(width(x + 20) > width(x) - 0.3, qPrintable(QString::number(x)));
        }
    }

    void twoPointsAndTightTurn()
    {
        for (const QString mode : { "vec", "ras" }) {
            Client c;
            RUN(c, "ly+ A " + mode + "\ncol #000000\nsz 10\nP 100 100 900 100\nP 200 800 500 300 530 800");
            const QImage img = c.page();
            for (int x = 110; x < 890; x += 5) // One piece, no gaps
                QVERIFY(darkness(img.pixelColor(x, 100)) > 200);
            QVERIFY(darkness(img.pixelColor(500, 303)) > 150); // Goes through its corner
            QVERIFY(darkness(img.pixelColor(500, 200)) < 10); // and does not shoot far beyond
            // Nothing is lost next to the turn.
            QVERIFY(inkAcross(img.transformed(QTransform().rotate(90)), 1000 - 360, 0, 1000) > 15);
        }
    }

    void bezierLine()
    {
        Client c;
        RUN(c, "ly+ A vec\ncol #000000\nsz 6\nC 100 500 9 100 100 900 100 900 500 9");
        // The middle of a cubic from these points is at y = 200.
        const QImage img = c.page();
        QVERIFY(darkness(img.pixelColor(500, 200)) > 200);
    }

    // ---- Shapes ----

    void hairWithHole()
    {
        Client c;
        const QString answer = RUN(c,
            "ly+ Hair vec\nfill odd\ncol #3040a0\n"
            "D M200 800C200 300 350 150 500 150C650 150 800 300 800 800ZM400 500C400 400 600 400 600 500C600 600 400 600 400 500Z");
        QVERIFY(answer.startsWith("ok 1 L"));
        const auto &art = c.doc.currentDrawing()->layer(ArtLayer::Line);
        QCOMPARE(art.fills.size(), 1); // One object with curves, not a polygon
        QVERIFY(art.fills[0].path.elementCount() < 25);
        const QImage img = c.page();
        QCOMPARE(img.pixelColor(500, 300), QColor("#3040a0"));
        QCOMPARE(img.pixelColor(500, 500), QColor(Qt::white)); // The hole
        QCOMPARE(img.pixelColor(210, 200), QColor(Qt::white));
        const QString shown = c.get("obj " + Client::ids(answer));
        QVERIFY2(shown.contains("fill L") && shown.contains("D M200 800C200 300 350 150 500 150"), qPrintable(shown));
    }

    void neighboursLeaveNoCrack_data() { taperedLash_data(); }
    void neighboursLeaveNoCrack()
    {
        QFETCH(QString, mode);
        Client c;
        RUN(c, "ly+ A " + mode + "\ncol #204060\nR 100 100 400.3 800\nR 500.3 100 300 800");
        for (const double scale : { 1.0, 4.0 }) {
            const QImage img = c.page(scale);
            for (int x = int(480 * scale); x < 520 * scale; ++x)
                QVERIFY2(darkness(img.pixelColor(x, img.height() / 2)) > 180, // 191 inside
                    qPrintable(QString("%1 at %2: %3").arg(x).arg(scale).arg(darkness(img.pixelColor(x, img.height() / 2)))));
        }
    }

    void metal()
    {
        for (const QString mode : { "vec", "ras" }) {
            Client c;
            RUN(c, "ly+ Metal " + mode + "\nfill lin 0 200 0 800 0 #101820 .45 #f0f8ff .55 #405060 1 #101820\nR 200 200 600 600");
            const QImage img = c.page();
            QVERIFY(darkness(img.pixelColor(500, 210)) > 200);
            QVERIFY(darkness(img.pixelColor(500, 470)) < 30);
            QVERIFY(darkness(img.pixelColor(500, 540)) > 120);
            QVERIFY(darkness(img.pixelColor(500, 790)) > 200);
            QCOMPARE(img.pixelColor(300, 470), img.pixelColor(700, 470));
        }
    }

    // ---- Shading ----

    void shadowStaysOnTheCheek()
    {
        Client c;
        RUN(c, "ly+ Face vec\ncol #ffd0b0\nO 300 300 700 700");
        RUN(c, "ly+ Shade ras clip blend=multiply op=80\ncol #d06070\nsoft 40\nO 550 350 950 750");
        const QImage img = c.page();
        QCOMPARE(img.pixelColor(850, 550), QColor(Qt::white)); // Outside the face
        QCOMPARE(img.pixelColor(350, 500), QColor("#ffd0b0")); // Not reached
        const int full = darkness(img.pixelColor(680, 520)), edge = darkness(img.pixelColor(555, 540)),
                  none = darkness(img.pixelColor(480, 500));
        QVERIFY2(full > edge + 8 && edge > none + 4, qPrintable(QString("%1 %2 %3").arg(full).arg(edge).arg(none)));
    }

    void smoke()
    {
        Client c;
        RUN(c, "ly+ Smoke ras\ncol #808080\nop 40\nsoft 30\nO 200 300 600 700\nO 400 300 800 700");
        const QImage img = c.page();
        const int one = darkness(img.pixelColor(300, 500)), both = darkness(img.pixelColor(500, 500));
        QVERIFY2(one > 35 && one < 65 && both > one + 15, qPrintable(QString("%1 %2").arg(one).arg(both)));
    }

    void brushOnlyForThisScript()
    {
        Client c;
        const QString soft = RUN(c, "ly+ A ras\nbr airbrush flow=.4\nsz 120\ncol #000000\nP 200 500 800 500");
        const QImage img = c.page();
        const int middle = darkness(img.pixelColor(500, 500)), side = darkness(img.pixelColor(500, 540));
        QVERIFY2(middle > 30 && side > 4 && side < middle, qPrintable(QString("%1 %2").arg(middle).arg(side)));
        QVERIFY(!c.get("brush").contains("flow=0.4"));
        QVERIFY(c.run("br airbrush floww=1\nP 1 1 2 2").startsWith("ERROR E1"));
    }

    void insideAPathAndErase()
    {
        Client c;
        RUN(c, "ly+ A ras\ncol #000000\nin M300 300H700V700H300Z\nR 0 0 1000 500\nin none\nmode erase\nO 450 350 550 450");
        const QImage img = c.page();
        QCOMPARE(img.pixelColor(100, 100), QColor(Qt::white));
        QCOMPARE(img.pixelColor(350, 400), QColor(Qt::black));
        QCOMPARE(img.pixelColor(500, 400), QColor(Qt::white));
        QCOMPARE(img.pixelColor(350, 600), QColor(Qt::white));
    }

    void maskHides()
    {
        Client c;
        RUN(c, "ly+ A vec\ncol #000000\nR 200 200 600 600\nmask hide\nR 200 200 300 600\nmask end");
        const QImage img = c.page();
        QCOMPARE(img.pixelColor(300, 500), QColor(Qt::white));
        QCOMPARE(img.pixelColor(700, 500), QColor(Qt::black));
    }

    // ---- Changing single objects ----

    void editByNumber()
    {
        Client c;
        const QString made = RUN(c, "ly+ A vec\ncol #ff0000\nR 100 100 100 100\ncol #00ff00\nR 300 100 100 100\ncol #0000ff\nR 500 100 100 100");
        const QStringList range = Client::ids(made).split('-');
        QCOMPARE(range.size(), 2); // "2-4": short, and in the order drawn
        const int first = range[0].toInt();
        QCOMPARE(range[1].toInt(), first + 2);
        QVERIFY(first < 20);
        const auto at = [&](int x, int y) { return c.page().pixelColor(x, y); };
        RUN(c, QString("move %1 0 400").arg(first + 1));
        QCOMPARE(at(350, 150), QColor(Qt::white));
        QCOMPARE(at(350, 550), QColor("#00ff00"));
        QCOMPARE(at(150, 150), QColor("#ff0000")); // The others stay
        QCOMPARE(at(550, 150), QColor("#0000ff"));
        RUN(c, QString("paint %1 #123456").arg(first));
        QCOMPARE(at(150, 150), QColor("#123456"));
        RUN(c, QString("rm %1").arg(first + 2));
        QCOMPARE(at(550, 150), QColor(Qt::white));
        QVERIFY(c.run(QString("rm %1").arg(first + 2)).startsWith("ERROR"));
        RUN(c, QString("rep %1 D M100 100H200V300H100Z").arg(first));
        QCOMPARE(at(150, 280), QColor("#123456"));
        RUN(c, QString("size %1 50").arg(first));
        QCOMPARE(at(110, 110), QColor(Qt::white));
        QCOMPARE(at(150, 200), QColor("#123456"));
        const QString copy = RUN(c, QString("cp %1 500 0").arg(first));
        QCOMPARE(at(650, 200), QColor("#123456"));
        QVERIFY(!Client::ids(copy).isEmpty());
        QVERIFY2(c.get("objs").contains("3 fills"), qPrintable(c.get("objs")));
        // Every change is one step.
        const int steps = c.doc.undoStack()->count();
        QCOMPARE(steps, 7);
        c.doc.undoStack()->undo();
        QCOMPARE(at(650, 200), QColor(Qt::white));
    }

    void orderAndTags()
    {
        Client c;
        RUN(c, "ly+ A vec\ncol #ff0000\ntag red\nR 100 100 200 200\ntag -\ncol #0000ff\nR 200 200 200 200");
        QCOMPARE(c.page().pixelColor(250, 250), QColor("#0000ff"));
        RUN(c, "z red top");
        QCOMPARE(c.page().pixelColor(250, 250), QColor("#ff0000"));
        RUN(c, "z red bottom\nmove red 500 0");
        QCOMPARE(c.page().pixelColor(650, 150), QColor("#ff0000"));
        RUN(c, "turn last 45");
    }

    void failedScriptLeavesNothing()
    {
        Client c;
        const QImage before = c.page();
        const auto layers = c.doc.scene().layersInOrder().size();
        // Each fails after something was drawn already.
        for (const QString bad : { "rm 4711", "lay 4711 op=5", "fx+ nosuch", "key 1 nosuch 5" }) {
            const QString answer = c.run("ly+ A ras\nR 0 0 500 500\n" + bad);
            QVERIFY2(answer.startsWith("ERROR E3: ") && answer.contains("Nothing was changed"), qPrintable(answer));
            QCOMPARE(c.doc.scene().layersInOrder().size(), layers);
            QVERIFY(!c.doc.undoStack()->canUndo() && !c.doc.undoStack()->canRedo());
            QCOMPARE(c.page(), before);
        }
        // `check` reads only.
        QVERIFY(c.run("check\nly+ A ras\nR 0 0 500 500").startsWith("fine"));
        QCOMPARE(c.page(), before);
    }

    void effectsByName()
    {
        Client c;
        RUN(c, "ly+ A vec\ncol #000000\nR 400 400 200 200\nfx+ blur");
        const QImage soft = c.page();
        QVERIFY(darkness(soft.pixelColor(398, 500)) > 10);
        QVERIFY(c.run("fx 0 nosuch=1").contains("Keys:"));
        RUN(c, "fx- 0");
        QCOMPARE(c.page().pixelColor(396, 500), QColor(Qt::white));
    }

    // ---- Requests ----

    void retriesAndCheckpoints()
    {
        Client c;
        const QString script = "ly+ A ras\nR 0 0 500 500";
        const QString first = Client::text(c.call(script, "job-1"));
        QVERIFY(first.startsWith("ok"));
        QVERIFY(Client::text(c.call(script, "job-1")).contains("not repeated"));
        QCOMPARE(c.doc.undoStack()->count(), 1);
        // Also when the client had to connect again.
        agent::McpSession again { AppContext { &c.doc } };
        const auto r = again.call("wp_do", { { "script", script }, { "id", "job-1" } });
        QVERIFY(Client::text(r).contains("not repeated"));
        QCOMPARE(c.doc.undoStack()->count(), 1);

        RUN(c, "checkpoint clean");
        const QImage before = c.page();
        RUN(c, "col #ff0000\nR 500 500 100 100");
        RUN(c, "col #ff0000\nR 700 500 100 100");
        QVERIFY(c.page() != before);
        RUN(c, "restore clean");
        QCOMPARE(c.page(), before);
        QVERIFY(c.run("restore nosuch").startsWith("ERROR"));
    }

    void startsAndOpensProjects()
    {
        Client c;
        RUN(c, "ly+ A ras\nR 0 0 500 500");
        QVERIFY(c.run("new webtoon").startsWith("ERROR"));
        QCOMPARE(c.doc.scene().kind, ProjectKind::Animation);
        const QString said = RUN(c, "new webtoon 900x3000 discard");
        QVERIFY2(said.contains("900x3000"), qPrintable(said));
        QCOMPARE(c.doc.scene().kind, ProjectKind::Webtoon);
        QCOMPARE(c.doc.scene().frameCount, 1);
        RUN(c, "ly+ A ras\nR 0 0 500 500"); // Goes on without looking first
        QVERIFY(c.run("new film").startsWith("ERROR"));
        QVERIFY(c.run("new animation 9x9 discard").startsWith("ERROR"));
        QVERIFY(c.run("open nothing.wpro discard").contains("no project"));
        QVERIFY(c.run("open /etc/passwd discard").contains("no project"));
    }

    void anotherProject()
    {
        Client c;
        const QString rev = c.get("scene").section(' ', 5, 5);
        c.doc.resetScene(Scene::createDefault());
        QVERIFY(c.run("ly+ A ras\nR 0 0 500 500").contains("another project"));
        QVERIFY(!c.doc.undoStack()->canUndo());
        QVERIFY(c.get("scene").section(' ', 5, 5).section('.', 0, 0) != rev.section('.', 0, 0));
        RUN(c, "ly+ A ras\nR 0 0 500 500");
    }

    // ---- Looking ----

    void looksAtOneLayerAndExactPixels()
    {
        Client c(1920, 1080);
        RUN(c, "ly+ Back vec\ncol #808080\nR 0 0 1000 1000");
        const QString front = RUN(c, "ly+ Front vec\ncol #ff0000\nR 500 500 100 100");
        const QString layer = front.section(' ', 2, 2);
        const QImage alone = c.see({ { "layer", layer }, { "size", 960 } });
        QCOMPARE(alone.size(), QSize(960, 540));
        QCOMPARE(alone.pixelColor(10, 10).alpha(), 0);
        QCOMPARE(alone.pixelColor(500, 290), QColor("#ff0000"));
        // One picture pixel for one page pixel.
        const QImage part = c.see({ { "region", "950 530 100 100 px" }, { "size", 100 } });
        QCOMPARE(part.size(), QSize(100, 100));
        QCOMPARE(part, c.page().copy(950, 530, 100, 100).convertToFormat(part.format()));
    }

    void rendersAtFullSize()
    {
        Client c(1920, 1080);
        RUN(c, "ly+ A vec\ncol #ff0000\nO 400 400 600 600");
        const QString said = c.run("render big.png x4");
        QVERIFY2(said.startsWith("rendered ") && said.contains("7680x4320"), qPrintable(said));
        const QImage big(m_folder.filePath("big.png"));
        QCOMPARE(big.size(), QSize(7680, 4320));
        QCOMPARE(big.pixelColor(3840, 2160), QColor("#ff0000"));
        // Never over a file that is there, never outside the folder.
        QVERIFY(c.run("render big.png").contains("big-2.png"));
        QCOMPARE(QImage(m_folder.filePath("big.png")).size(), QSize(7680, 4320));
        c.run("render ../../outside.png");
        QVERIFY(!QFile::exists(QDir(m_folder.path()).filePath("../../outside.png")));
        QVERIFY(c.run("render huge.png x40").startsWith("ERROR"));
        QVERIFY(c.run("render cut.png alpha").startsWith("rendered"));
        QCOMPARE(QImage(m_folder.filePath("cut.png")).pixelColor(5, 5).alpha(), 0);
        Preferences::instance()->setValue("mcp/files", false);
        QVERIFY(c.run("render no.png").contains("switched files off"));
        Preferences::instance()->setValue("mcp/files", true);
    }

    void referencePicture()
    {
        Client c;
        QImage photo(300, 600, QImage::Format_RGB32);
        photo.fill(QColor("#00a000"));
        QVERIFY(photo.save(m_folder.filePath("photo.png")));
        const QImage before = c.page();
        const QString said = RUN(c, "ref photo.png op=50");
        QVERIFY2(said.contains("0.50:1") && said.contains("1.00:1"), qPrintable(said));
        QCOMPARE(c.page(), before); // Not in the output
        QCOMPARE(c.see({ { "size", 200 }, { "ref", "photo.png side" } }).size(), QSize(308, 200));
        QCOMPARE(c.see({ { "size", 200 }, { "ref", "photo.png diff" } }).pixelColor(100, 100), QColor(255, 95, 255));
        QVERIFY(c.run("ref ../photo.png").startsWith("ERROR"));
    }

    void savedCopyIsTheSame()
    {
        Client c;
        RUN(c, "ly+ A vec\ncol #ff0000\nfill rad 500 500 200 0 #ffffff 1 #ff0000\nO 300 300 700 700\nfill on\nP 1 1 900 900");
        RUN(c, "ly+ B ras op=50 blend=multiply clip\ncol #00ff00\nsoft 10\nO 400 400 900 900\nhold 12");
        RUN(c, "lay . hide");
        RUN(c, "lay . show");
        const QString said = c.run("save copy");
        QVERIFY2(said.startsWith("saved "), qPrintable(said));
        QString why;
        const auto back = io::loadScene(m_folder.filePath("copy.wpro"), &why);
        QVERIFY2(back, qPrintable(why));
        const auto was = c.doc.scene().layersInOrder(), is = back->layersInOrder();
        QCOMPARE(is.size(), was.size());
        for (int i = 0; i < was.size(); ++i) {
            QCOMPARE(is[i]->uid, was[i]->uid);
            QCOMPARE(is[i]->name, was[i]->name);
            QCOMPARE(is[i]->visible, was[i]->visible);
            QCOMPARE(is[i]->clipToBelow, was[i]->clipToBelow);
            QCOMPARE(is[i]->exposure, was[i]->exposure);
            QCOMPARE(is[i]->drawings.size(), was[i]->drawings.size());
            for (const auto &[name, d] : was[i]->drawings) {
                const auto &a = d.layer(ArtLayer::Line), &b = is[i]->findDrawing(name)->layer(ArtLayer::Line);
                QCOMPARE(b.fills.size(), a.fills.size());
                QCOMPARE(b.strokes.size(), a.strokes.size());
            }
        }
        for (const int frame : { 0, 5 })
            QCOMPARE(Renderer::renderFrame(*back, frame), Renderer::renderFrame(c.doc.scene(), frame));
    }

    // ---- What it costs ----

    void shortTexts()
    {
        Client c;
        c.session.receive(R"({"jsonrpc":"2.0","id":1,"method":"initialize"})");
        const QByteArray tools = c.session.receive(R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})");
        const QString help = Client::text(c.session.call("wp_help", {}));
        const QString answer = RUN(c, "ly+ A vec\nP 1 1 900 900");
        qInfo() << "letters: tools" << tools.size() << "help" << help.size() << "answer" << answer.size() << answer;
        QVERIFY(tools.size() < 2600);
        QVERIFY(help.size() < 2200);
        QVERIFY(answer.size() < 60);
    }

    // A large script must not hold up the window.
    void windowStaysAlive()
    {
        Client c(3840, 2160);
        QString script = "ly+ A ras\nsz 30\n";
        for (int i = 0; i < 1500; ++i)
            script += QString("S %1 %2 2 %3 %4 9 %5 %6 2\n").arg(i % 900).arg(i * 7 % 900).arg((i * 3) % 900 + 50).arg(i % 700 + 100).arg((i * 5) % 900).arg(i * 11 % 900);
        QJsonObject message { { "jsonrpc", "2.0" }, { "id", 7 }, { "method", "tools/call" },
            { "params", QJsonObject { { "name", "wp_do" }, { "arguments", QJsonObject { { "script", script } } } } } };
        c.session.receive(R"({"jsonrpc":"2.0","id":1,"method":"initialize"})");
        QByteArray reply;
        QElapsedTimer all, last;
        all.start();
        last.start();
        qint64 longest = 0;
        QTimer heart;
        connect(&heart, &QTimer::timeout, this, [&]() { longest = std::max(longest, last.restart()); });
        heart.start(0);
        c.session.receive(QJsonDocument(message).toJson(QJsonDocument::Compact), [&](const QByteArray &r) { reply = r; });
        QVERIFY(c.session.isBusy());
        QByteArray meanwhile;
        c.session.receive(R"({"jsonrpc":"2.0","id":8,"method":"tools/call","params":{"name":"wp_get"}})",
            [&](const QByteArray &r) { meanwhile = r; });
        QVERIFY(meanwhile.contains("busy"));
        QTRY_VERIFY_WITH_TIMEOUT(!reply.isEmpty(), 60000);
        qInfo() << "1500 strokes on 4K:" << all.elapsed() << "ms, longest pause" << longest << "ms";
        QVERIFY2(reply.contains("ok 1500 L"), reply.left(300));
        QVERIFY2(longest < wptest::perfLimitMs(250), qPrintable(QString::number(longest)));
        QCOMPARE(c.doc.undoStack()->count(), 1);
    }

private:
    QTemporaryDir m_folder;
};

QTEST_MAIN(TestAgentArt)
#include "tst_agent_art.moc"
