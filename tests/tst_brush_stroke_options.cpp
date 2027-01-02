#include "core/Document.h"
#include "tools/BrushTool.h"
#include "tools/ToolSupport.h"
#include "tools/inkpaint/PaintOps.h"

#include <QPainterPath>

#include <QTest>
#include <QUndoStack>

using namespace wp;

class TestBrushStrokeOptions : public QObject {
    Q_OBJECT

private slots:
    void aStabilisedLineCanCatchUp()
    {
        for (bool catchUp : { false, true }) {
            Stabilizer s;
            s.setMode(Stabilizer::Mode::PullString);
            s.setAmount(0.5);
            s.setCatchUp(catchUp);
            StrokePoint p;
            s.begin(p, 1.0);
            p.pos = { 100, 0 };
            const auto drawn = s.add(p);
            QCOMPARE(drawn.last().pos.x(), 70.0);
            const auto tail = s.finish();
            if (catchUp)
                QCOMPARE(tail.last().pos.x(), 100.0);
            else
                QVERIFY(tail.isEmpty());
        }
    }

    void catchUpIsKeptWithTheBrush()
    {
        BrushPreset p = BrushPreset::defaultPen();
        p.stabilizerCatchUp = false;
        const auto back = BrushPreset::fromJson(p.toJson());
        QVERIFY(back);
        QVERIFY(!back->stabilizerCatchUp);
    }

    void whatTheStrokeEnclosesIsFilled_data()
    {
        QTest::addColumn<int>("mode");
        QTest::newRow("vector") << int(ArtMode::Vector);
        QTest::newRow("bitmap") << int(ArtMode::Bitmap);
    }
    void whatTheStrokeEnclosesIsFilled()
    {
        QFETCH(int, mode);
        Document d;
        d.setSceneSettings(320, 240, 24, 20, Qt::white);
        Layer *layer = d.currentLayer();
        d.setCurrentArtLayer(ArtLayer::Line);
        layer->artMode[int(ArtLayer::Line)] = ArtMode(mode);
        layer->artMode[int(ArtLayer::Colour)] = ArtMode(mode);
        d.exposeDrawing(layer->uid, 0, 20, d.createDrawing(layer->uid, 0));
        ArtContent &line = d.currentDrawing()->layer(ArtLayer::Line);
        QPainterPath faint;
        faint.addRect(-140, -110, 20, 20);
        if (ArtMode(mode) == ArtMode::Bitmap)
            paintops::paintPathIntoBitmap(line, faint, QColor(0, 0, 0, 100));
        d.undoStack()->clear();
        BrushTool tool;
        tool.setContext(&d, nullptr, nullptr);
        tool.settings().fillEnclosed = true;
        tool.settings().holdShape = false;
        ToolEvent e;
        e.stagePos = { -60, -60 };
        tool.press(e);
        for (const QPointF &p : { QPointF(60, -60), QPointF(60, 60), QPointF(-60, 60), QPointF(-60, -50) })
            for (int i = 0; i < 20; ++i) { // Let an averaging stabiliser arrive
                e.stagePos = p;
                tool.move(e);
            }
        tool.release(e);
        QCOMPARE(d.undoStack()->count(), 1);
        bool inside = false;
        for (int i = 0; i < kArtLayerCount; ++i) {
            const ArtContent &art = d.currentDrawing()->layer(ArtLayer(i));
            for (const FillRegion &f : art.fills)
                inside |= f.path.contains(QPointF(0, 0));
            if (!art.bitmap.isNull())
                inside |= qAlpha(art.bitmap.image().pixel(art.bitmap.toPixel({ 0, 0 }).toPoint())) > 128;
        }
        QVERIFY(inside);
        // Art that was there before, away from the stroke, is left exactly as it was.
        if (ArtMode(mode) == ArtMode::Bitmap) {
            const BitmapCanvas &now = d.currentDrawing()->layer(ArtLayer::Line).bitmap;
            QCOMPARE(qAlpha(now.image().pixel(now.toPixel({ -130, -100 }).toPoint())), 100);
        }
    }
};

QTEST_MAIN(TestBrushStrokeOptions)
#include "tst_brush_stroke_options.moc"
