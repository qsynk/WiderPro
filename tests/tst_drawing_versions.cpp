#include "agent/Mcp.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "io/ProjectContainer.h"
#include "panels/history/DrawingVersionsPanel.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QListWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

using namespace wp;

namespace {

Drawing *firstCel(Document &doc, Uid *layer)
{
    doc.resetScene(Scene::createDefault());
    Layer *l = doc.currentLayer();
    *layer = l->uid;
    doc.createDrawing(l->uid, 0);
    return doc.currentDrawing();
}

// One stroke more, as one edit.
void draw(Document &doc, int times = 1)
{
    for (int i = 0; i < times; ++i) {
        Drawing d = *doc.currentDrawing();
        VectorStroke s;
        s.uid = newUid();
        s.color = freeColor(Qt::black);
        const double y = 10.0 * d.art[int(ArtLayer::Line)].strokes.size();
        s.points = { { QPointF(0, y) }, { QPointF(100, y + 5) } };
        d.art[int(ArtLayer::Line)].strokes << s;
        doc.setDrawing(doc.currentLayerUid(), d, "Stroke");
    }
}

int strokes(const Drawing &d) { return int(d.art[int(ArtLayer::Line)].strokes.size()); }

QString reply(agent::McpSession &session, const QString &tool, const QJsonObject &args)
{
    return session.call(tool, args)["content"].toArray().first().toObject()["text"].toString();
}

} // namespace

class TestDrawingVersions : public QObject {
    Q_OBJECT
private slots:
    void init() { DrawingHistory::setLimit(20 << 20); }

    void keepsAStateNowAndThenAndPutsItBack()
    {
        Document doc;
        Uid layer = 0;
        QVERIFY(firstCel(doc, &layer));
        draw(doc, 1 + DrawingHistory::kEdits + 1);
        const auto list = doc.scene().history.of(layer, doc.currentDrawing()->name);
        // Not one for every stroke.
        QCOMPARE(list.size(), 2);
        QCOMPARE(strokes(*list.last()->drawing()), 1);

        const int before = strokes(*doc.currentDrawing());
        const int steps = doc.undoStack()->index();
        QVERIFY(history::putBack(doc, list.last()->id));
        QCOMPARE(strokes(*doc.currentDrawing()), 1);
        QCOMPARE(doc.undoStack()->index(), steps + 1); // One step
        // What was there is kept, and undo brings it back.
        QCOMPARE(strokes(*doc.scene().history.of(layer, doc.currentDrawing()->name).first()->drawing()), before);
        doc.undoStack()->undo();
        QCOMPARE(strokes(*doc.currentDrawing()), before);
    }

    void survivesSavingAndRenaming()
    {
        Document doc;
        Uid layer = 0;
        QVERIFY(firstCel(doc, &layer));
        draw(doc, 2);
        const QString name = doc.currentDrawing()->name;
        doc.renameDrawing(layer, name, "Z");
        QCOMPARE(doc.scene().history.of(layer, "Z").size(), 1);
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().history.of(layer, name).size(), 1);
        doc.undoStack()->redo();

        QTemporaryDir dir;
        const QString path = dir.filePath("a.wpro");
        QString error;
        QVERIFY2(io::saveProject(doc.scene(), path, {}, &error), qPrintable(error));
        QStringList missing;
        auto loaded = io::loadProject(path, nullptr, &missing, &error);
        QVERIFY2(loaded, qPrintable(error));
        QVERIFY(missing.isEmpty());
        const auto list = loaded->history.of(layer, "Z");
        QCOMPARE(list.size(), 1);
        QCOMPARE(strokes(*list.first()->drawing()), 1);
        // The artwork itself is untouched by the history.
        QCOMPARE(strokes(*loaded->findLayer(layer)->findDrawing("Z")), 2);
    }

    void staysInsideTheLimit()
    {
        Document doc;
        Uid layer = 0;
        QVERIFY(firstCel(doc, &layer));
        draw(doc);
        for (int i = 0; i < 8; ++i) {
            draw(doc);
            history::keepCurrent(doc);
        }
        const qint64 all = history::bytes(doc.scene());
        QVERIFY(all > 0);
        DrawingHistory::setLimit(all / 2);
        history::trim(doc.scene());
        QVERIFY(history::bytes(doc.scene()) <= all / 2);
        const auto list = doc.scene().history.of(layer, doc.currentDrawing()->name);
        QVERIFY(!list.isEmpty());
        QCOMPARE(strokes(*list.first()->drawing()), 9); // The newest stay
        DrawingHistory::setLimit(0);
        history::trim(doc.scene());
        QVERIFY(doc.scene().history.states.isEmpty());
        draw(doc, 3);
        QVERIFY(doc.scene().history.states.isEmpty());
    }

    void panelListsAndPutsBack()
    {
        Document doc;
        Uid layer = 0;
        QVERIFY(firstCel(doc, &layer));
        draw(doc);
        DrawingVersionsPanel panel(AppContext { &doc });
        panel.resize(260, 500);
        panel.show();
        panel.keepNow();
        draw(doc);
        panel.refresh();
        QCOMPARE(panel.list()->count(), 1);
        panel.keepNow();
        QCOMPARE(panel.list()->count(), 2);
        panel.keepNow(); // Nothing new
        QCOMPARE(panel.list()->count(), 2);
        panel.list()->setCurrentRow(1);
        panel.putBack();
        QCOMPARE(strokes(*doc.currentDrawing()), 1);
    }

    void connectedAppsListSeeAndPutBack()
    {
        Document doc;
        Uid layer = 0;
        QVERIFY(firstCel(doc, &layer));
        draw(doc);
        agent::McpSession session(AppContext { &doc });
        reply(session, "wp_get", { { "what", "scene" } });
        QVERIFY(reply(session, "wp_do", { { "script", "version keep" } }).startsWith("ok"));
        draw(doc, 2);
        const QString list = reply(session, "wp_get", { { "what", "versions" } });
        QVERIFY2(list.contains("1 versions") && list.contains("\n1 "), qPrintable(list));
        const auto seen = session.call("wp_see", { { "version", 1 }, { "size", 256 } });
        QCOMPARE(seen["content"].toArray().first().toObject()["type"].toString(), "image");
        QVERIFY(reply(session, "wp_do", { { "script", "version back 1" } }).startsWith("ok"));
        QCOMPARE(strokes(*doc.currentDrawing()), 1);
        QVERIFY(reply(session, "wp_do", { { "script", "version back 9" } }).startsWith("no version"));
    }
};

QTEST_MAIN(TestDrawingVersions)
#include "tst_drawing_versions.moc"
