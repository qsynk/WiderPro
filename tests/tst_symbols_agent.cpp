#include "agent/Mcp.h"
#include "core/Document.h"
#include "core/Symbols.h"
#include "panels/PanelRegistry.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QtTest>

using namespace wp;

class TestSymbolsAgent : public QObject {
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

private slots:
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

    void makesPlacesAndLists()
    {
        bool error = false;
        const QString said = run("ly+ Wing vec\nD M400 400L600 400L500 600Z\nsym+ Butterfly\n"
                                 "sym Butterfly at 200 200 scale=0.5 once from=1\nsym mouths at 800 800 hold=4",
            &error);
        QVERIFY2(!error, qPrintable(said));
        QCOMPARE(symbols::all(m_doc->scene()).size(), 2);
        const Layer *mouth = m_doc->currentLayer();
        QCOMPARE(mouth->type, LayerType::Instance);
        QVERIFY(mouth->instance.play == SymbolInstance::Play::Single);
        QCOMPARE(mouth->instance.frame, 3);
        const QString list = call("wp_get", { { "what", "symbols" } });
        QVERIFY2(list.startsWith("2 symbols") && list.contains("\"Butterfly\" 1f uses=2"), qPrintable(list));
        QVERIFY(list.contains("leaves"));
        // The whole script is one step.
        m_doc->undoStack()->undo();
        QVERIFY(symbols::all(m_doc->scene()).isEmpty());
        QCOMPARE(m_doc->scene().layersInOrder().size(), 1);
    }

    void aFailingLineTakesEverythingBack()
    {
        bool error = false;
        const QString said
            = run("ly+ Wing vec\nD M400 400L600 400L500 600Z\nsym+ Butterfly\nsym Nothing at 1 1", &error);
        QVERIFY(error);
        QVERIFY2(said.contains("no symbol"), qPrintable(said));
        QVERIFY(symbols::all(m_doc->scene()).isEmpty());
        QCOMPARE(m_doc->scene().layersInOrder().size(), 1);
    }
};

QTEST_MAIN(TestSymbolsAgent)
#include "tst_symbols_agent.moc"
