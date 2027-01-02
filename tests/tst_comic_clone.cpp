#include "core/Document.h"
#include "core/Scene.h"
#include "render/Renderer.h"
#include "tools/comic/CloneTool.h"

#include <QPainter>
#include <QTest>
#include <QUndoStack>

using namespace wp;

namespace {

// White left, with a black square; a plain blue-grey right.
void prepare(Document &doc)
{
    doc.setSceneSettings(400, 200, 24, 1, Qt::white);
    const Uid layer = doc.currentLayerUid();
    Drawing d;
    d.name = "1";
    BitmapCanvas &bc = d.layer(ArtLayer::Line).bitmap;
    bc.setImage(QImage(400, 200, QImage::Format_ARGB32_Premultiplied));
    bc.edit().fill(Qt::white);
    QPainter p(&bc.edit());
    p.fillRect(80, 80, 40, 40, Qt::black);
    p.fillRect(200, 0, 200, 200, QColor(100, 100, 140));
    p.end();
    bc.origin = { -200, -100 };
    doc.setDrawing(layer, d, "Picture");
    doc.exposeDrawing(layer, 0, 0, "1");
    doc.undoStack()->clear();
}

void stroke(CloneTool &tool, QPointF from, QPointF to, Qt::KeyboardModifiers keys = {})
{
    ToolEvent e;
    e.modifiers = keys;
    e.stagePos = from;
    tool.press(e);
    e.stagePos = to;
    tool.move(e);
    tool.release(e);
}

QColor seen(const Document &doc, int x, int y) { return Renderer::renderFrame(doc.scene(), 0).pixelColor(x, y); }

} // namespace

class TestComicClone : public QObject {
    Q_OBJECT
private slots:
    void altClickThenPaintCopiesThatPlace()
    {
        Document doc;
        prepare(doc);
        CloneTool tool;
        tool.setContext(&doc, nullptr, nullptr);
        tool.settings().size = 60;
        tool.settings().hardness = 0.9;
        stroke(tool, { -100, 0 }, { -100, 0 }, Qt::AltModifier); // The black square
        QCOMPARE(doc.undoStack()->count(), 0);
        stroke(tool, { -10, 0 }, { 10, 0 });
        QCOMPARE(doc.undoStack()->count(), 1);
        QCOMPARE(seen(doc, 190, 100), QColor(Qt::black));
        QCOMPARE(seen(doc, 190, 160), QColor(Qt::white));
        doc.undoStack()->undo();
        QCOMPARE(seen(doc, 190, 100), QColor(Qt::white));
    }

    void healingKeepsTheColourOfThePlace()
    {
        Document doc;
        prepare(doc);
        CloneTool tool;
        tool.setContext(&doc, nullptr, nullptr);
        tool.settings().size = 30;
        tool.settings().hardness = 0.9;
        tool.settings().heal = true;
        tool.setSource({ -150, -50 }); // Plain white
        stroke(tool, { 100, 0 }, { 110, 0 }); // Onto the blue-grey
        const QColor c = seen(doc, 300, 100);
        QVERIFY2(std::abs(c.red() - 100) <= 3 && std::abs(c.blue() - 140) <= 3, qPrintable(c.name()));
        tool.settings().heal = false;
        tool.setSource({ -150, -50 });
        stroke(tool, { 100, 0 }, { 110, 0 });
        QCOMPARE(seen(doc, 300, 100), QColor(Qt::white));
    }

    void allLayersAreCopiedOntoAnEmptyOne()
    {
        Document doc;
        prepare(doc);
        const Uid empty = doc.addLayer(LayerType::Drawing)->uid;
        CloneTool tool;
        tool.setContext(&doc, nullptr, nullptr);
        tool.settings().size = 40;
        tool.settings().allLayers = true;
        tool.setSource({ -100, 0 });
        stroke(tool, { 0, 60 }, { 0, 60 });
        QCOMPARE(seen(doc, 200, 160), QColor(Qt::black));
        QVERIFY(!doc.layer(empty)->drawings.empty());
        doc.undoStack()->undo();
        QCOMPARE(seen(doc, 200, 160), QColor(100, 100, 140));
    }
};

QTEST_MAIN(TestComicClone)
#include "tst_comic_clone.moc"
