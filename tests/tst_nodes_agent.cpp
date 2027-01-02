// The node graph for connected clients (wp_do, wp_get nodes).
#include "agent/Mcp.h"
#include "core/Document.h"
#include "panels/PanelRegistry.h"
#include "render/Renderer.h"

#include <QElapsedTimer>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QStandardPaths>
#include <QtTest>

using namespace wp;

class TestNodesAgent : public QObject {
    Q_OBJECT
    Document *m_doc = nullptr;
    agent::McpSession *m_session = nullptr;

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
    int idOf(const std::function<bool(const Node &)> &which) const
    {
        for (const Node &n : m_doc->scene().nodes.nodes)
            if (which(n))
                return n.id;
        return 0;
    }

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }
    void init()
    {
        m_doc = new Document;
        AppContext ctx;
        ctx.doc = m_doc;
        m_session = new agent::McpSession(ctx);
    }
    void cleanup()
    {
        delete m_session;
        delete m_doc;
    }

    void buildsAGlowByWords()
    {
        bool error = false;
        run("ly+ Eyes vec\ncol #40c0ff\nfill on\nR 400 400 600 500", &error);
        QVERIFY(!error);
        const QImage before = Renderer::renderFrame(m_doc->scene(), 0, 0.25);
        const QString made = run("nodes make", &error);
        QVERIFY2(!error, qPrintable(made));
        QCOMPARE(Renderer::renderFrame(m_doc->scene(), 0, 0.25), before);

        const QString list = call("wp_get", { { "what", "nodes" } });
        QVERIFY2(list.contains("output"), qPrintable(list));
        const Uid eyes = m_doc->scene().layersInOrder().first()->uid;
        const int out = m_doc->scene().nodes.mainOutput()->id;
        const int top = m_doc->scene().nodes.source(out, 0);
        const int nodes = m_doc->scene().nodes.nodes.size();

        const QString added = run("node+ glow radius=40 \"Eye light\"", &error);
        QVERIFY2(!error, qPrintable(added));
        const int glow = idOf([](const Node &n) { return n.name == "Eye light"; });
        QVERIFY(glow);
        QCOMPARE(m_doc->scene().nodes.node(glow)->fx.params.value("radius").toDouble(), 40.0);
        const int source = idOf([eyes](const Node &n) { return n.layer == eyes; });
        const QString script = QStringLiteral("link n%1 n%2\nnode+ blend mode=screen strength=70\n")
                                   .arg(source)
                                   .arg(glow);
        QVERIFY(!run(script, &error).isEmpty());
        QVERIFY2(!error, qPrintable(script));
        const int over = m_doc->scene().nodes.nodes.last().id;
        const QString said = run(QStringLiteral("link n%1 n%2 below\nlink n%3 n%2 above\nlink n%2 n%4").arg(top).arg(over).arg(glow).arg(out), &error);
        QVERIFY2(!error, qPrintable(said));
        QVERIFY(Renderer::renderFrame(m_doc->scene(), 0, 0.25) != before);
        QVERIFY(m_doc->scene().nodes.nodes.size() > nodes);
        const QString now = call("wp_get", { { "what", "nodes" } });
        QVERIFY2(now.contains(QStringLiteral("glow \"Eye light\" picture=n%1 radius=40").arg(source)), qPrintable(now));
        QVERIFY2(now.contains("mode=screen strength=70"), qPrintable(now));

        // A key, then off, then gone: the picture is the layers' again.
        run(QStringLiteral("node n%1 radius=0 @1").arg(glow), &error);
        QVERIFY(!error);
        QVERIFY(m_doc->scene().nodes.node(glow)->fx.isAnimated("radius"));
        run(QStringLiteral("node n%1 strength=0\nnode n%2 off").arg(over).arg(glow), &error);
        QVERIFY(!error);
        QCOMPARE(Renderer::renderFrame(m_doc->scene(), 0, 0.25), before);
        run(QStringLiteral("unlink n%1 above\nnode n%2 delete").arg(over).arg(glow), &error);
        QVERIFY(!error);
        QVERIFY(!m_doc->scene().nodes.node(glow));
    }

    // What a connected program says to light one layer, and how much it is.
    void aTypicalScriptIsShortAndQuick()
    {
        bool error = false;
        run("ly+ Face vec\nfill on\nR 100 100 900 900\nly+ Eyes vec\ncol #40c0ff\nR 400 400 600 500", &error);
        QVERIFY(!error);
        const Uid eyes = m_doc->scene().layersInOrder().first()->uid;
        QElapsedTimer timer;
        qint64 sent = 0, got = 0;
        timer.start();
        const auto say = [&](const QString &script) {
            const QString reply = run(script, &error);
            sent += script.size();
            got += reply.size();
            return reply;
        };
        say("nodes make");
        const QString list = call("wp_get", { { "what", "nodes" } });
        got += list.size();
        const int out = m_doc->scene().nodes.mainOutput()->id;
        const int top = m_doc->scene().nodes.source(out, 0);
        // The layer's id as the client reads it in the list.
        const int source = idOf([eyes](const Node &n) { return n.layer == eyes; });
        QVERIFY(list.contains(QStringLiteral("n%1 layer L").arg(source)));
        const int next = m_doc->scene().nodes.nextId;
        say(QStringLiteral("node+ glow picture=n%1 radius=30\nnode+ blend mode=screen below=n%2 above=n%3 into=n%4")
                .arg(source)
                .arg(top)
                .arg(next)
                .arg(out));
        QVERIFY(!error);
        say(QStringLiteral("node n%1 radius=0 @12").arg(next));
        QVERIFY(!error);
        const double ms = timer.nsecsElapsed() / 1e6;
        QCOMPARE(m_doc->scene().nodes.source(out, 0), next + 1);
        QCOMPARE(m_doc->scene().nodes.source(next + 1, 0), top);
        QCOMPARE(m_doc->scene().nodes.source(next + 1, 1), next);
        qInfo("light one layer: %.1f ms, %lld characters asked, %lld answered", ms, sent, got);
        QVERIFY(sent < 250 && got < 900);

        // One node alone, as a picture.
        const QJsonObject seen = m_session->call("wp_see", { { "node", QStringLiteral("n%1").arg(next) }, { "size", 128 } });
        QVERIFY2(!seen.value("isError").toBool(), qPrintable(seen.value("content").toArray().at(0).toObject().value("text").toString()));
        const QImage img = QImage::fromData(QByteArray::fromBase64(
            seen.value("content").toArray().at(1).toObject().value("data").toString().toLatin1()));
        QCOMPARE(qAlpha(img.pixel(2, 2)), 0);
        QVERIFY(qAlpha(img.pixel(64, 31)) > 200);

        // A wrong line takes the whole script back, and says why.
        const int nodes = int(m_doc->scene().nodes.nodes.size());
        const QString why = run("node+ glow\nnode+ blur into=n999", &error);
        QVERIFY(error);
        QVERIFY2(why.contains("into=n999: no such node"), qPrintable(why));
        QCOMPARE(int(m_doc->scene().nodes.nodes.size()), nodes);
    }

    void mistakesChangeNothing()
    {
        bool error = false;
        run("nodes make", &error);
        QVERIFY(!error);
        const int count = int(m_doc->scene().nodes.nodes.size());
        const int steps = m_doc->undoStack()->index();
        for (const char *line : { "node+ nonsense", "node n999 off", "link n1 n999", "node+ glow radius=abc",
                 "node+ blend mode=purple", "nodes look nothing", "node+ glow\nlink n999 n1" }) {
            run(line, &error);
            QVERIFY2(error, line);
        }
        QCOMPARE(int(m_doc->scene().nodes.nodes.size()), count);
        QCOMPARE(m_doc->undoStack()->index(), steps);
        run("nodes look Soft glow", &error);
        QVERIFY(!error);
        run("nodes remove", &error);
        QVERIFY(m_doc->scene().nodes.isEmpty());
        const QString help = call("wp_help", { { "topic", "nodes" } });
        QVERIFY(help.contains("node+"));
    }
};

QTEST_MAIN(TestNodesAgent)
#include "tst_nodes_agent.moc"
