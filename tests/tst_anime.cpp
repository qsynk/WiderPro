// Tests for the anime-production model: cel sub-layers, timesheet columns,
// cut information, in-between charts.

#include "core/Document.h"
#include "io/ProjectIO.h"
#include "render/Renderer.h"
#include "tools/ToolSupport.h"

#include <QTemporaryDir>
#include <QTest>

using namespace wp;

namespace {

VectorStroke bigStroke(ColorId color)
{
    VectorStroke s;
    s.uid = newUid();
    s.type = StrokeType::Pencil;
    s.width = 40;
    s.minWidth = 40;
    s.color = color;
    for (const QPointF &p : { QPointF(-300, 0), QPointF(300, 0) }) {
        StrokePoint sp;
        sp.pos = p;
        s.points.push_back(sp);
    }
    return s;
}

} // namespace

class TestAnime : public QObject {
    Q_OBJECT

private slots:
    void subLayerUndo()
    {
        Document doc;
        Layer *l = doc.currentLayer();
        const Uid rough = doc.addSubLayer(
            l->uid, "Rough", SubLayerDef::Role::Rough, ArtLayer::Line, ArtMode::Bitmap);
        QVERIFY(rough);
        QCOMPARE(l->subLayers.size(), 1);
        QCOMPARE(l->subLayer(rough)->mode, ArtMode::Bitmap);
        doc.modifySubLayer(l->uid, rough, "hide", [](SubLayerDef &d) { d.visible = false; });
        QVERIFY(!l->subLayer(rough)->visible);
        doc.undoStack()->undo();
        QVERIFY(l->subLayer(rough)->visible);
        doc.removeSubLayer(l->uid, rough);
        QCOMPARE(l->subLayers.size(), 0);
        doc.undoStack()->undo();
        QCOMPARE(l->subLayers.size(), 1);
    }

    void drawingEditTargetsSubLayer()
    {
        Document doc;
        Layer *l = doc.currentLayer();
        const Uid clean = doc.addSubLayer(
            l->uid, "Clean", SubLayerDef::Role::Normal, ArtLayer::Line, ArtMode::Vector);
        doc.setCurrentSubLayer(clean);
        QCOMPARE(doc.currentSubLayer(), clean);

        DrawingEdit edit(&doc);
        QVERIFY(edit.begin());
        QCOMPARE(edit.subLayer(), clean);
        edit.art().strokes.push_back(bigStroke(doc.currentColor()));
        edit.commit("stroke");

        const Drawing *d = doc.currentDrawing();
        QVERIFY(d);
        QCOMPARE(d->layer(ArtLayer::Line).strokes.size(), 0);
        QCOMPARE(d->subArt.at(clean).strokes.size(), 1);

        // Switching art layer leaves the sub-layer.
        doc.setCurrentArtLayer(ArtLayer::Colour);
        QCOMPARE(doc.currentSubLayer(), Uid(0));

        // Locked sub-layers can't be edited.
        doc.modifySubLayer(l->uid, clean, "lock", [](SubLayerDef &s) { s.locked = true; });
        doc.setCurrentSubLayer(clean);
        DrawingEdit locked(&doc);
        QString error;
        QVERIFY(!locked.begin(&error));
        QVERIFY(!error.isEmpty());
    }

    void notesAndRoughsLeftOutOfRenders()
    {
        Document doc;
        Layer *l = doc.currentLayer();
        const Uid notes = doc.addSubLayer(
            l->uid, "Notes", SubLayerDef::Role::Notes, ArtLayer::Overlay, ArtMode::Vector);
        const Uid rough = doc.addSubLayer(
            l->uid, "Rough", SubLayerDef::Role::Rough, ArtLayer::Underlay, ArtMode::Vector);
        Drawing *d = doc.editableDrawing();
        QVERIFY(d);
        d->subArt[notes].strokes.push_back(bigStroke(doc.currentColor()));
        QImage img = Renderer::renderFrame(doc.scene(), 0, 0.25);
        QCOMPARE(img.pixelColor(img.width() / 2, img.height() / 2), QColor(Qt::white));

        d->subArt.clear();
        d->subArt[rough].strokes.push_back(bigStroke(doc.currentColor()));
        img = Renderer::renderFrame(doc.scene(), 0, 0.25);
        QCOMPARE(img.pixelColor(img.width() / 2, img.height() / 2), QColor(Qt::white));

        // A normal sub-layer does render.
        const Uid clean = doc.addSubLayer(
            l->uid, "Clean", SubLayerDef::Role::Normal, ArtLayer::Line, ArtMode::Vector);
        d = doc.currentDrawing();
        d->subArt[clean].strokes.push_back(bigStroke(doc.currentColor()));
        img = Renderer::renderFrame(doc.scene(), 0, 0.25);
        QVERIFY(img.pixelColor(img.width() / 2, img.height() / 2).lightness() < 60);
    }

    void timesheetAndCutUndo()
    {
        Document doc;
        doc.modifyTimesheet("dialogue", [](Timesheet &ts) {
            DialogueEntry e;
            e.uid = newUid();
            e.start = 10;
            e.end = 30;
            e.speaker = "Kozue";
            e.text = "Are you quitting?";
            ts.dialogue.push_back(e);
            ts.cameraNotes.insert(0, "PAN →");
            ts.memos.insert(5, "BG pan + T.B.");
        });
        QVERIFY(doc.scene().timesheet.dialogueAt(20));
        QVERIFY(!doc.scene().timesheet.dialogueAt(40));
        CutInfo cut;
        cut.title = "Test";
        cut.cut = "068";
        cut.part = "A";
        doc.setCutInfo(cut);
        QCOMPARE(doc.scene().cut.cut, QString("068"));
        doc.undoStack()->undo();
        QVERIFY(doc.scene().cut.cut.isEmpty());
        doc.undoStack()->undo();
        QVERIFY(doc.scene().timesheet.dialogue.isEmpty());
        QCOMPARE(secondsPlusFrames(84, 24), QString("3+12"));
    }

    void persistence()
    {
        Document doc;
        Layer *l = doc.currentLayer();
        const Uid trace = doc.addSubLayer(l->uid, "Colour trace", SubLayerDef::Role::ColourTrace,
            ArtLayer::Colour, ArtMode::Vector);
        Drawing *d = doc.editableDrawing();
        d->subArt[trace].strokes.push_back(bigStroke(doc.currentColor()));
        doc.modifyLayer(l->uid, "notes", [&](Layer &layer) {
            layer.cellNotes.insert(3, "閉");
            InbetweenChart c;
            c.fromDrawing = "1";
            c.toDrawing = "2";
            c.ticks = { 0.25, 0.5, 0.75 };
            layer.charts.push_back(c);
        });
        doc.modifyTimesheet("ts", [](Timesheet &ts) {
            DialogueEntry e;
            e.uid = newUid();
            e.start = 2;
            e.end = 9;
            e.text = "Ah";
            ts.dialogue.push_back(e);
            ts.cameraNotes.insert(4, "T.U.");
        });
        CutInfo cut;
        cut.cut = "12";
        cut.artist = "Me";
        doc.setCutInfo(cut);

        QTemporaryDir dir;
        const QString path = dir.filePath("anime.wpro");
        QString error;
        QVERIFY2(io::saveScene(doc.scene(), path, &error), qPrintable(error));
        std::unique_ptr<Scene> s = io::loadScene(path, &error);
        QVERIFY2(s, qPrintable(error));
        Layer *ll = s->findLayer(l->uid);
        QVERIFY(ll);
        QCOMPARE(ll->subLayers.size(), 1);
        QCOMPARE(ll->subLayers[0].role, SubLayerDef::Role::ColourTrace);
        QCOMPARE(ll->subLayers[0].anchor, ArtLayer::Colour);
        QCOMPARE(ll->drawingAt(0)->subArt.at(trace).strokes.size(), 1);
        QCOMPARE(ll->cellNotes.value(3), QString("閉"));
        QCOMPARE(ll->charts.size(), 1);
        QCOMPARE(ll->charts[0].ticks.size(), 3);
        QCOMPARE(s->timesheet.dialogue.size(), 1);
        QCOMPARE(s->timesheet.dialogue[0].text, QString("Ah"));
        QCOMPARE(s->timesheet.cameraNotes.value(4), QString("T.U."));
        QCOMPARE(s->cut.cut, QString("12"));
        QCOMPARE(s->cut.artist, QString("Me"));
    }
};

QTEST_MAIN(TestAnime)
#include "tst_anime.moc"
