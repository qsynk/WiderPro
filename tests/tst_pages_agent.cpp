// Connected clients and pages: going there, adding, changing, looking, and that
// a failing script leaves no trace.

#include "agent/Mcp.h"
#include "core/Document.h"
#include "core/Pages.h"
#include "core/Scene.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QTest>
#include <QUndoStack>

using namespace wp;

namespace {

void webtoon(Document &doc)
{
    auto scene = Scene::createDefault();
    scene->kind = ProjectKind::Webtoon;
    scene->width = 400;
    scene->height = 600;
    doc.resetScene(std::move(scene));
}

} // namespace

class TestPagesAgent : public QObject {
    Q_OBJECT
    Document *m_doc = nullptr;
    agent::McpSession *m_session = nullptr;

    QString call(const QString &tool, const QJsonObject &args, bool *error = nullptr, bool *image = nullptr)
    {
        const QJsonObject out = m_session->call(tool, args);
        if (error)
            *error = out.value("isError").toBool();
        if (image)
            *image = out.value("content").toArray().size() > 1
                && out.value("content").toArray().at(1).toObject().value("type").toString() == "image";
        return out.value("content").toArray().at(0).toObject().value("text").toString();
    }
    QString run(const QString &script, bool *error = nullptr)
    {
        return call("wp_do", { { "script", script } }, error);
    }

private slots:
    void init()
    {
        m_doc = new Document;
        webtoon(*m_doc);
        AppContext ctx;
        ctx.doc = m_doc;
        m_session = new agent::McpSession(ctx);
    }
    void cleanup()
    {
        delete m_session;
        delete m_doc;
    }

    void operationsAlone()
    {
        bool error = false;
        const QString added = run("pg+ Eyes", &error);
        QVERIFY2(added.startsWith("ok pg 2/2 \"Eyes\" 400x600"), qPrintable(added));
        QVERIFY(!error);
        run("pg height 900");
        QCOMPARE(m_doc->scene().height, 900);
        run("pg notes Big eyes\\nthen lashes");
        QCOMPARE(m_doc->scene().pageNotes, QString("Big eyes\nthen lashes"));
        run("pg name Face");
        QCOMPARE(m_doc->scene().timelineName, QString("Face"));
        run("pg 1");
        QCOMPARE(m_doc->currentPage(), 0);
        const QString list = call("wp_get", { { "what", "pages" } });
        QVERIFY2(list.startsWith("webtoon 2 pages\n1* "), qPrintable(list));
        QVERIFY2(list.contains("\n2 \"Face\" 400x900 notes: Big eyes then lashes"), qPrintable(list));
        run("pg 5", &error);
        QVERIFY(error);
        run("pg 2");
        run("pg-");
        QCOMPARE(m_doc->pages().size(), 1);
        run("pg-", &error);
        QVERIFY(error);
        bool image = false;
        run("pg+");
        const QString said = call("wp_see", { { "strip", true }, { "size", 300 } }, &error, &image);
        QVERIFY2(!error && image, qPrintable(said));
        QVERIFY(said.startsWith("strip pg 1..2 of 2, current 2"));
        QVERIFY(call("wp_help", { { "topic", "layers" } }).contains("pg+"));
    }

    void aScriptIsOneStep()
    {
        const int steps = m_doc->undoStack()->index();
        bool error = false;
        const auto strokes = [](const Scene &s) {
            int n = 0;
            for (const Layer *l : s.drawingLayers())
                for (const auto &[name, d] : l->drawings)
                    n += int(d.layer(ArtLayer::Line).strokes.size() + d.layer(ArtLayer::Line).fills.size());
            return n;
        };
        const auto painted = [](const Scene &s) {
            for (const Layer *l : s.drawingLayers())
                for (const auto &[name, d] : l->drawings)
                    if (!d.bounds().isEmpty())
                        return true;
            return false;
        };
        const QString reply = run("ly+ One vec\nD M100 100L900 100\npg+ Two\npg height 800\nly+ Ink vec\n"
                                  "D M100 500L900 500\nD M100 600L900 600\npg+ Three\nD M100 100L200 200",
            &error);
        QVERIFY2(!error, qPrintable(reply));
        QCOMPARE(m_doc->pages(), QStringList({ m_doc->pages()[0], "Two", "Three" }));
        QCOMPARE(strokes(*pages::find(m_doc->scene(), m_doc->pages()[0])), 1);
        QCOMPARE(strokes(*pages::find(m_doc->scene(), "Two")), 2);
        QVERIFY(painted(*pages::find(m_doc->scene(), "Three"))); // On that page's current layer
        QCOMPARE(pages::find(m_doc->scene(), "Two")->height, 800);
        QCOMPARE(m_doc->undoStack()->index(), steps + 1);
        m_doc->undoStack()->undo();
        QCOMPARE(m_doc->pages().size(), 1);
        QVERIFY(!painted(m_doc->scene()));
    }

    void aFailingScriptChangesNothing()
    {
        run("D M100 100L900 100");
        const int steps = m_doc->undoStack()->index();
        const QStringList before = m_doc->pages();
        bool error = false;
        const QString reply = run("pg+ Two\nD M100 500L900 500\npg height 900\npg 9", &error);
        QVERIFY2(error && reply.contains("E4") && reply.contains("Nothing was changed"), qPrintable(reply));
        QCOMPARE(m_doc->pages(), before);
        QCOMPARE(m_doc->scene().height, 600);
        QCOMPARE(m_doc->undoStack()->index(), steps);
        QVERIFY(!m_doc->undoStack()->canRedo());
    }
};

QTEST_MAIN(TestPagesAgent)
#include "tst_pages_agent.moc"
