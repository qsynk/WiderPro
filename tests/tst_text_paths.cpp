#include "agent/Mcp.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "lettering/Lettering.h"
#include "tools/ToolManager.h"
#include "tools/inkpaint/TextTool.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QTest>

using namespace wp;
using lettering::setType;
using lettering::TextStyle;

class TestTextPaths : public QObject {
    Q_OBJECT
private slots:
    void wordsRunAlongACurve()
    {
        TextStyle style;
        style.size = 40;
        style.align = 0;
        const auto flat = setType("Round and round", style).letters.boundingRect();
        // A half circle, upwards.
        style.curve = "M0 0C0 -300 400 -300 400 0";
        const auto bent = setType("Round and round", style);
        QVERIFY(!bent.overflow);
        QVERIFY(bent.letters.boundingRect().height() > flat.height() * 2);
        QVERIFY(bent.letters.boundingRect().left() < 10);
        style.curve = "M0 0L50 0";
        QVERIFY(setType("Round and round", style).overflow);
    }

    void wordsFillAShape()
    {
        TextStyle style;
        style.size = 20;
        const QString words = "one two three four five six seven eight nine ten eleven twelve thirteen";
        style.shape = "M0 0L300 0L150 260Z"; // A triangle: lines get shorter downwards
        const auto set = setType(words, style);
        QVERIFY(!set.overflow);
        QVERIFY(set.lines.size() >= 3);
        QVERIFY(set.lines.first().size() > set.lines.last().size());
        const QRectF box = set.letters.boundingRect();
        QVERIFY(QRectF(0, 0, 300, 260).contains(box));
        style.shape = "M0 0L60 0L60 30L0 30Z";
        QVERIFY(setType(words, style).overflow);
    }

    void featuresAreKeptAndUsed()
    {
        TextStyle style;
        style.size = 100;
        const double kerned = setType("AVAVAV", style).letters.boundingRect().width();
        style.features = "kern=0";
        const double loose = setType("AVAVAV", style).letters.boundingRect().width();
        QVERIFY2(loose > kerned + 2, qPrintable(QString("%1 %2").arg(kerned).arg(loose)));
        QJsonObject o;
        style.curve = "M0 0L900 0";
        lettering::writeStyle(style, o);
        QCOMPARE(lettering::readStyle(o).features, "kern=0");
        QCOMPARE(lettering::readStyle(o).curve, style.curve);
    }

    void theTextToolFollowsALine()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        Layer *l = doc.currentLayer();
        l->artMode[int(ArtLayer::Line)] = ArtMode::Vector;
        doc.createDrawing(l->uid, 0);
        Drawing d = *doc.currentDrawing();
        VectorStroke s;
        s.uid = newUid();
        s.width = 2;
        s.points = { { QPointF(-400, 0) }, { QPointF(0, -250) }, { QPointF(400, 0) } };
        d.layer(ArtLayer::Line).strokes << s;
        doc.setDrawing(l->uid, d, "line");
        ToolManager tools(&doc, nullptr);
        auto *text = qobject_cast<TextTool *>(tools.tool("text"));
        tools.setCurrentTool(text);
        text->settings().align = 0;
        text->settings().follow = true;
        QVERIFY(text->commitText("Over the hill and far away", QPointF(-395, -3)));
        const auto &fills = doc.currentDrawing()->layer(ArtLayer::Line).fills;
        QCOMPARE(fills.size(), 1);
        const QRectF box = fills[0].path.boundingRect();
        QVERIFY2(box.height() > 90, qPrintable(QString::number(box.height())));
        // New words keep the line.
        ArtContent art = doc.currentDrawing()->layer(ArtLayer::Line);
        QVERIFY(lettering::setWords(art, "t" + QString::number(fills[0].uid, 36), "Down again"));
        QVERIFY(art.fills[0].path.boundingRect().height() > 30);
        QVERIFY(art.fills[0].textSource.contains("curve"));
    }

    void connectedAppsWriteAlongAndInside()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        agent::McpSession session(AppContext { &doc });
        const auto run = [&](const QString &line) {
            return session.call("wp_do", { { "script", line } })["content"].toArray().first().toObject()["text"].toString();
        };
        session.call("wp_get", { { "what", "scene" } });
        QVERIFY2(run("ly+ T vec\ntxt 100 500 40 \"Along a wave\" along=\"M100 500C300 300 600 700 900 500\"").startsWith("ok"),
            "along");
        const QString filled = run("txt 500 100 30 \"words inside a diamond that wraps them\" "
                                   "inside=\"M500 100L800 450L500 800L200 450Z\" features=liga=0,smcp");
        QVERIFY2(filled.startsWith("ok"), qPrintable(filled));
        const auto &fills = doc.currentDrawing()->layer(ArtLayer::Line).fills;
        QCOMPARE(fills.size(), 2);
        QVERIFY(fills[0].textSource.contains("curve"));
        QCOMPARE(fills[1].textSource.value("features").toString(), "liga=0 smcp");
        QVERIFY(run("txt 0 0 30 \"x\" along=\"nonsense\"").contains("along/inside"));
    }
};

QTEST_MAIN(TestTextPaths)
#include "tst_text_paths.moc"
