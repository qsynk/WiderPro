#include "core/Document.h"
#include "tools/drawing/EraserTool.h"
#include "tools/shapes/ShapeTool.h"

#include <QTest>
#include <QUndoStack>

using namespace wp;

namespace {

ToolEvent at(double x, double y)
{
    ToolEvent e;
    e.stagePos = QPointF(x, y);
    return e;
}

} // namespace

class TestEraserModes : public QObject {
    Q_OBJECT

private slots:
    void wholeStrokeGoesWithOneTouch()
    {
        Document d;
        d.setSceneSettings(320, 240, 24, 20, Qt::white);
        Layer *layer = d.currentLayer();
        d.setCurrentArtLayer(ArtLayer::Line);
        layer->artMode[int(ArtLayer::Line)] = ArtMode::Vector;
        d.exposeDrawing(layer->uid, 0, 20, d.createDrawing(layer->uid, 0));
        ShapeTool::settings() = ShapeSettings();
        LineTool line;
        line.setContext(&d, nullptr, nullptr);
        for (double y : { -40.0, 40.0 }) {
            line.press(at(-100, y));
            line.release(at(100, y));
        }
        d.undoStack()->clear();
        EraserTool eraser;
        eraser.setContext(&d, nullptr, nullptr);
        eraser.settings().eraseMode = EraserTool::WholeStroke;
        eraser.settings().applyTo = 0;
        eraser.settings().eraseOnly = 0;
        eraser.press(at(20, -60));
        eraser.move(at(20, -30));
        eraser.release(at(20, -30));
        const auto &strokes = d.currentDrawing()->layer(ArtLayer::Line).strokes;
        QCOMPARE(strokes.size(), 1); // The other line is untouched, nothing is left of this one
        QCOMPARE(strokes.first().points.first().pos.y(), 40.0);
        QCOMPARE(d.undoStack()->count(), 1);
        d.undoStack()->undo();
        QCOMPARE(d.currentDrawing()->layer(ArtLayer::Line).strokes.size(), 2);
    }

    void wholeStrokeLeavesPaintedPixelsAlone()
    {
        Document d;
        d.setSceneSettings(320, 240, 24, 20, Qt::white);
        Layer *layer = d.currentLayer();
        d.setCurrentArtLayer(ArtLayer::Line);
        layer->artMode[int(ArtLayer::Line)] = ArtMode::Bitmap;
        d.exposeDrawing(layer->uid, 0, 20, d.createDrawing(layer->uid, 0));
        ShapeTool::settings() = ShapeSettings();
        LineTool line;
        line.setContext(&d, nullptr, nullptr);
        line.press(at(-100, 0));
        line.release(at(100, 0));
        const QImage drawn = d.currentDrawing()->layer(ArtLayer::Line).bitmap.image().copy();
        d.undoStack()->clear();
        EraserTool eraser;
        eraser.setContext(&d, nullptr, nullptr);
        eraser.settings().eraseMode = EraserTool::WholeStroke;
        eraser.settings().applyTo = 0;
        eraser.press(at(0, -30));
        eraser.move(at(0, 30));
        eraser.release(at(0, 30));
        QCOMPARE(d.undoStack()->count(), 0);
        QCOMPARE(d.currentDrawing()->layer(ArtLayer::Line).bitmap.image(), drawn);
    }
};

QTEST_MAIN(TestEraserModes)
#include "tst_eraser_modes.moc"
