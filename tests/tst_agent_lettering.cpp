#include "agent/Mcp.h"
#include "agent/Wpl.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "lettering/Lettering.h"
#include "lettering/TextList.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTest>
#include <QUndoStack>

using namespace wp;
using namespace wp::lettering;

namespace {

const ArtContent &art(Document &doc) { return doc.currentDrawing()->layer(ArtLayer::Line); }

QString id(const agent::Reply &reply)
{
    static const QRegularExpression ids(QStringLiteral("ids (\\d+)"));
    return ids.match(reply.text).captured(1);
}

} // namespace

class TestAgentLettering : public QObject {
    Q_OBJECT
private slots:
    void balloonsAndTextInAScript()
    {
        Document doc;
        const auto r = agent::draw(doc,
            "ly+ Words vec\n"
            "bal 100 100 500 300 \"Two  spaces stay, \\\"quoted\\\"\\nand a line\" shape=cloud tail=300,500\n"
            "txt 100 700 40 \"A sign\" bold align=centre width=600 col=#ff0000\n"
            "txt 500 800 60 \"BOOM\" out=#ffffff,5");
        QVERIFY2(!r.error, qPrintable(r.text));
        QCOMPARE(doc.undoStack()->count(), 1);
        const auto all = lines(doc, true);
        QCOMPARE(all.size(), 3);
        QCOMPARE(all[0].text, QString("Two  spaces stay, \"quoted\"\nand a line"));
        QCOMPARE(all[0].kind, QString("cloud"));
        QCOMPARE(all[1].text, QString("A sign"));
        QCOMPARE(art(doc).fills.last().textSource.value("text").toString(), QString("BOOM"));
        const auto b = balloonOf(art(doc), balloons(art(doc)).first());
        QCOMPARE(b->tails.size(), 1);
        // Places are grid units: the box is 40 % of the page wide.
        QVERIFY(std::abs(b->size.width() - 0.4 * doc.scene().width) < 1);
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().layersInOrder().size(), 1);
    }

    void aWrongLineTakesEverythingBack()
    {
        Document doc;
        const auto r = agent::draw(doc, "ly+ Words vec\nbal 0 0 400 300 \"Fine\"\nbal 0 0 400 300 \"x\" shape=star");
        QVERIFY(r.error);
        QVERIFY(r.text.startsWith("E3: shape="));
        QCOMPARE(doc.scene().layersInOrder().size(), 1);
        QCOMPARE(doc.undoStack()->count(), 0);
        const auto glyph = agent::draw(doc, QString("ly+ Words vec\ntxt 0 0 30 \"a %1\"").arg(QString::fromUcs4(U"\U000FFFF0")));
        QVERIFY(glyph.error);
        QVERIFY2(glyph.text.contains("U+FFFF0"), qPrintable(glyph.text));
        // Paint layers take no words.
        QVERIFY(agent::draw(doc, "txt 0 0 30 \"no\"").text.contains("vec layer"));
        QVERIFY(agent::draw(doc, "ly+ W vec\nbal 0 0 400 300 \"open").error);
    }

    void changedByNumber()
    {
        Document doc;
        agent::McpSession session(AppContext { &doc, nullptr, nullptr, nullptr, nullptr });
        session.receive(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18"}})");
        const auto call = [&session](const QString &tool, const QString &key, const QString &value) {
            const auto result = session.call(tool, value.isEmpty() ? QJsonObject() : QJsonObject { { key, value } });
            return result.value("content").toArray().at(0).toObject().value("text").toString();
        };
        const auto run = [&](const QString &script) { return call("wp_do", "script", script); };
        const QString made = run("ly+ Words vec\nbal 100 100 500 300 \"Hello\"");
        QVERIFY2(made.startsWith("ok"), qPrintable(made));
        const QString n = id({ made });
        QVERIFY(!n.isEmpty());
        const QRectF before = bounds(art(doc), balloons(art(doc)).first());

        QVERIFY(run("say " + n + " \"Good evening\"").startsWith("ok"));
        QCOMPARE(lines(doc, true).first().text, QString("Good evening"));
        QVERIFY(call("wp_get", "what", "texts").contains(n + " 1 oval \"Good evening\""));
        const QString described = call("wp_get", "what", "obj " + n);
        QVERIFY2(described.contains("balloon 100 100 500 300 \"Good evening\" shape=oval tail="), qPrintable(described));
        // The list has one row for it.
        QCOMPARE(call("wp_get", "what", "objs").count("balloon"), 1);
        QVERIFY(!call("wp_get", "what", "objs").contains(" fill "));

        QVERIFY(run("move " + n + " 100 50").startsWith("ok"));
        const QRectF moved = bounds(art(doc), balloons(art(doc)).first());
        QVERIFY(std::abs(moved.left() - before.left() - 0.1 * doc.scene().width) < 1);
        QVERIFY(run("say " + n + " \"Moved\"").startsWith("ok")); // Stays where it was moved to
        QVERIFY(std::abs(bounds(art(doc), balloons(art(doc)).first()).left() - moved.left()) < 1);

        QVERIFY(run("cp " + n + " 0 400").startsWith("ok"));
        QCOMPARE(balloons(art(doc)).size(), 2);
        QVERIFY(run("rm " + n).startsWith("ok"));
        QCOMPARE(balloons(art(doc)).size(), 1);
        QCOMPARE(art(doc).fills.size(), 3);
        QVERIFY(run("say " + n + " \"gone\"").contains("no text"));

        // Another page, without leafing there.
        const QString other = run("pg+\nly+ Words vec\ntxt 100 100 30 \"Page two\"\npg 1");
        QVERIFY2(other.startsWith("ok"), qPrintable(other));
        QVERIFY(run("say " + id({ other }) + " \"Second page\"").startsWith("ok"));
        QCOMPARE(doc.currentPage(), 0);
        QVERIFY(call("wp_get", "what", "texts 2").contains("Second page"));
        QVERIFY(call("wp_help", "topic", "lettering").contains("bal X1 Y1 X2 Y2"));
    }
};
QTEST_MAIN(TestAgentLettering)
#include "tst_agent_lettering.moc"
