// Checker report v2, area "selection, paint/eraser invariants and the brush
// engine": regression tests for the confirmed findings.

#include "core/BrushLibrary.h"
#include "core/Document.h"
#include "core/Selection.h"
#include "app/pen/PressureCalibration.h"
#include "render/brush/RasterBrushStroke.h"
#include "tools/BrushTool.h"
#include "tools/SelectionOps.h"
#include "tools/ToolSupport.h"
#include "tools/drawing/EraserTool.h"
#include "tools/layout/LayoutTemplate.h"
#include "tools/select/EditTools.h"
#include "TestSupport.h"

#include <QPainter>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

#include <cmath>
#include <limits>

using namespace wp;

namespace {

SelectionMask rectMask(int x, int y, int w, int h)
{
    SelectionMask m;
    m.alpha = QImage(w, h, QImage::Format_Alpha8);
    m.alpha.fill(255);
    m.origin = QPointF(x, y);
    return m;
}

int v(const SelectionMask &m, double x, double y)
{
    return m.valueAt(QPointF(x + 0.5, y + 0.5));
}

ToolEvent ev(double x, double y, float pressure = 1.0f, qint64 t = 0)
{
    ToolEvent e;
    e.stagePos = QPointF(x, y);
    e.viewPos = e.stagePos;
    e.pressure = pressure;
    e.rawPressure = pressure;
    e.timestampMs = t;
    return e;
}

// A bitmap drawing layer filled with `fill` over rect (stage == local).
Layer *bitmapLayer(Document &doc, const QRect &rect, const QColor &fill)
{
    doc.resetScene(Scene::createDefault());
    Layer *l = doc.currentLayer();
    const QString name = doc.createDrawing(l->uid, 0);
    doc.exposeDrawing(l->uid, 0, 5, name);
    doc.setCurrentFrame(0);
    doc.setCurrentArtLayer(ArtLayer::Colour);
    l->artMode.fill(ArtMode::Bitmap);
    BitmapCanvas &b = l->findDrawing(name)->layer(ArtLayer::Colour).bitmap;
    b.setImage(QImage(rect.size(), QImage::Format_ARGB32_Premultiplied));
    b.edit().fill(fill);
    b.origin = rect.topLeft();
    b.scale = 1.0;
    return l;
}

} // namespace

class TestAuditV2Tools : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

private slots:
    void initTestCase() { BrushLibrary::instance()->setUserFolder(m_dir.path()); }

    // ---- P0.9: masks on non-drawing layers ---------------------------------
    void maskOfAGroupCanBeEdited()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        Layer *g = doc.addLayer(LayerType::Group);
        QVERIFY(g);
        doc.setCurrentLayer(g->uid);
        doc.modifyLayer(g->uid, QStringLiteral("mask"), [](Layer &l) {
            LayerMask m;
            m.outsideVisible = false;
            l.mask = m;
        });
        doc.setEditingMask(true);
        QVERIFY(doc.editingMask());
        DrawingEdit edit(&doc);
        QString why;
        QVERIFY2(edit.begin(&why), qPrintable(why));
        QVERIFY(edit.isMaskEdit());
        edit.cancel();
        // Without mask editing a group is still not a drawing layer.
        doc.setEditingMask(false);
        QVERIFY(!edit.begin(&why));
    }

    // ---- P0.9: alpha lock on every art layer the tool touched ---------------
    void alphaLockHoldsForOtherArtLayers()
    {
        Document doc;
        Layer *l = bitmapLayer(doc, QRect(0, 0, 20, 20), QColor(200, 0, 0));
        l->lockAlpha = true;
        doc.setCurrentArtLayer(ArtLayer::Line); // The eraser's own art layer is another one
        DrawingEdit edit(&doc);
        QVERIFY(edit.begin());
        BitmapCanvas &b = edit.art(ArtLayer::Colour).bitmap;
        QVERIFY(!b.isNull());
        b.edit().fill(Qt::transparent); // "Erase" everything on the Colour layer
        edit.commit(QStringLiteral("erase"));
        const BitmapCanvas &after = l->drawingAt(0)->layer(ArtLayer::Colour).bitmap;
        QCOMPARE(qAlpha(after.image().pixel(10, 10)), 255);
    }

    void eraserWithAllArtLayersKeepsLockedAlpha()
    {
        Document doc;
        Layer *l = bitmapLayer(doc, QRect(-50, -50, 100, 100), QColor(200, 0, 0));
        l->lockAlpha = true;
        doc.setCurrentArtLayer(ArtLayer::Line);
        EraserTool eraser;
        eraser.setContext(&doc, nullptr, nullptr);
        eraser.settings().allArtLayers = true;
        eraser.press(ev(-20, 0));
        eraser.move(ev(20, 0, 1.0f, 8));
        eraser.release(ev(20, 0, 1.0f, 16));
        const BitmapCanvas &b = l->drawingAt(0)->layer(ArtLayer::Colour).bitmap;
        QCOMPARE(qAlpha(b.image().pixel(50, 50)), 255);
    }

    // ---- P0.9: grow / shrink / feather keep an inverted selection ----------
    void invertedSelectionSurvivesGrowShrinkFeather()
    {
        const SelectionMask inv = rectMask(0, 0, 10, 10).invertedAll(QRectF(-20, -20, 60, 60));
        QVERIFY(inv.outsideSelected);
        QCOMPARE(v(inv, 5, 5), 0);
        QCOMPARE(v(inv, -1, 5), 255);

        const SelectionMask grown = inv.grown(2);
        QVERIFY(grown.outsideSelected);
        QCOMPARE(v(grown, 1, 5), 255); // The hole shrank
        QCOMPARE(v(grown, 5, 5), 0);
        QCOMPARE(v(grown, 100, 100), 255);

        const SelectionMask shrunk = inv.shrunk(2);
        QVERIFY(shrunk.outsideSelected);
        QCOMPARE(v(shrunk, -1, 5), 0); // The hole grew
        QCOMPARE(v(shrunk, 5, 5), 0);
        QCOMPARE(v(shrunk, 100, 100), 255);
        QCOMPARE(v(shrunk, -10, 5), 255);

        const SelectionMask soft = inv.feathered(4);
        QVERIFY(soft.outsideSelected);
        QCOMPARE(v(soft, 100, -100), 255);
        QCOMPARE(v(soft, 5, 5), 0 + v(soft, 5, 5)); // Defined
        QVERIFY(v(soft, 5, 5) < 40);
        const int edge = v(soft, -1, 5);
        QVERIFY(edge > 0 && edge < 255);

        // ...and Select All keeps its full-image outline then, not a 1x1 box.
        const QRectF ob = inv.grown(50).outline().boundingRect();
        QCOMPARE(ob, QRectF(-20, -20, 60, 60));

        // A hole that grows until nothing is selected inside... stays selected outside.
        QCOMPARE(v(inv.grown(50), 5, 5), 255);
        QCOMPARE(v(inv.grown(50), 1000, 1000), 255);
        // Select All (no hole) still shrinks in from the edge of its image.
        const SelectionMask all = SelectionMask().invertedAll(QRectF(0, 0, 50, 50));
        QCOMPARE(v(all.shrunk(3), 25, 25), 255);
        QCOMPARE(v(all.shrunk(3), 1, 1), 0);
    }

    // ---- P1.12: outline ----------------------------------------------------
    void selectAllHasVisibleAnts()
    {
        const SelectionMask all = SelectionMask().invertedAll(QRectF(-100, -50, 200, 100));
        QVERIFY(!all.outline().isEmpty());
        QCOMPARE(all.outline().boundingRect(), QRectF(-100, -50, 200, 100));
    }

    void outlineHandlesHolesAndManyRuns()
    {
        // A ring: the hole must not be inside the outline.
        SelectionMask ring = rectMask(0, 0, 30, 30);
        for (int y = 10; y < 20; ++y)
            for (int x = 10; x < 20; ++x)
                ring.alpha.scanLine(y)[x] = 0;
        const QPainterPath p = ring.outline();
        QVERIFY(p.contains(QPointF(2, 2)));
        QVERIFY(!p.contains(QPointF(15, 15)));
        QCOMPARE(p.boundingRect(), QRectF(0, 0, 30, 30));
        // A comb with thousands of separate runs: a straight edge trace, no
        // quadratic search and no polygon clipping.
        SelectionMask comb;
        comb.alpha = QImage(4000, 3000, QImage::Format_Alpha8);
        comb.alpha.fill(0);
        for (int y = 0; y < 3000; ++y)
            for (int x = (y % 2); x < 4000; x += 2)
                comb.alpha.scanLine(y)[x] = 255;
        QVERIFY(!comb.outline().isEmpty());
    }

    // ---- P1.11: wand gap closing does not cross a 45 degree line -------------
    void wandGapDoesNotLeakAcrossADiagonal()
    {
        QImage img(80, 80, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::white);
        for (int i = 0; i < 80; ++i)
            img.setPixel(i, i, qRgb(0, 0, 0)); // One pixel wide diagonal
        selops::WandOptions o;
        o.tolerance = 10;
        o.antialias = false;
        o.closeGap = 6;
        const SelectionMask m = selops::wandFromImage(img, QPoint(60, 20), o, QPointF(0, 0));
        QVERIFY(v(m, 60, 20) > 0);
        QCOMPARE(v(m, 40, 42), 0); // Just on the other side of the line
        QCOMPARE(v(m, 20, 60), 0);
    }

    // ---- P1.13: allocation guards -------------------------------------------
    void combineRefusesHugeAreas()
    {
        SelectionMask a = rectMask(0, 0, 4, 4);
        SelectionMask b = rectMask(2'000'000'000, 2'000'000'000, 4, 4);
        const SelectionMask r = a.combine(b, SelectionMask::Op::Add);
        QVERIFY(r.isEmpty()); // Neither a crash nor a giant allocation
    }

    // ---- P1.3: colour mixing for painting brushes ----------------------------
    void mixingPicksUpCanvasColour()
    {
        auto strokeRedAt = [](double mixing) {
            BitmapCanvas canvas;
            canvas.setImage(QImage(120, 40, QImage::Format_ARGB32_Premultiplied));
            canvas.edit().fill(QColor(0, 0, 255));
            canvas.origin = QPointF(0, 0);
            canvas.scale = 1.0;
            BrushPreset p = BrushPreset::defaultPen();
            p.blend = BrushBlend::Normal;
            p.size = 12;
            p.tip.hardness = 1.0;
            p.opacity = 1.0;
            p.flow = 1.0;
            p.spacing = 0.1;
            p.sizeDynamic = BrushDynamic();
            p.opacityDynamic = BrushDynamic();
            p.flowDynamic = BrushDynamic();
            p.mixing = mixing;
            RasterBrushStroke stroke(p, QColor(255, 0, 0), 1.0);
            PenSample s;
            s.pos = QPointF(10, 20);
            s.pressure = 1.0f;
            stroke.begin(canvas, s);
            for (int x = 12; x <= 100; x += 2) {
                s.pos = QPointF(x, 20);
                s.timeMs += 8;
                stroke.add(s);
            }
            stroke.end();
            return qRed(canvas.image().pixel(60, 20));
        };
        const int plain = strokeRedAt(0.0);
        const int mixed = strokeRedAt(1.0);
        QVERIFY2(plain >= 250, qPrintable(QString::number(plain)));
        QVERIFY2(mixed < plain - 20, qPrintable(QString::number(mixed)));
    }

    // ---- P1.23: degenerate input to the dab stepping --------------------------
    void strokeSurvivesNonFiniteInput()
    {
        BitmapCanvas canvas;
        canvas.setImage(QImage(50, 50, QImage::Format_ARGB32_Premultiplied));
        canvas.edit().fill(Qt::transparent);
        canvas.scale = 1.0;
        RasterBrushStroke stroke(BrushPreset::defaultPen(), Qt::black, 1.0);
        PenSample s;
        s.pos = QPointF(5, 5);
        s.pressure = 1.0f;
        stroke.begin(canvas, s);
        s.pos = QPointF(std::numeric_limits<double>::infinity(), 5);
        stroke.add(s);
        s.pos = QPointF(1e300, 5);
        stroke.add(s);
        s.pos = QPointF(30, 5);
        stroke.add(s);
        stroke.end();

        BitmapCanvas bad = canvas;
        bad.scale = 0.0;
        RasterBrushStroke s2(BrushPreset::defaultPen(), Qt::black, 1.0);
        s2.begin(bad, s);
        s.pos = QPointF(40, 5);
        s2.add(s);
        s2.end();
    }

    void dabCapUsesSpacingNotRemainder()
    {
        // A segment that leaves a near-zero distance to the next dab must not
        // make the following ordinary segment look like a 20000-dab jump.
        BitmapCanvas canvas;
        canvas.setImage(QImage(40, 20, QImage::Format_ARGB32_Premultiplied));
        canvas.edit().fill(Qt::transparent);
        canvas.scale = 1.0;
        BrushPreset p = BrushPreset::defaultPen();
        p.size = 4;
        p.spacing = 1.0;
        p.tip.hardness = 1.0;
        p.flow = 1.0;
        p.opacity = 1.0;
        p.sizeDynamic = BrushDynamic();
        p.opacityDynamic = BrushDynamic();
        p.flowDynamic = BrushDynamic();
        RasterBrushStroke stroke(p, Qt::black, 1.0);
        PenSample s;
        s.pos = QPointF(0, 10);
        s.pressure = 1.0f;
        stroke.begin(canvas, s);
        const double first = 4.0 - 1e-6; // Leaves a ~1e-6 remainder
        s.pos = QPointF(first, 10);
        stroke.add(s);
        s.pos = QPointF(first + 3.0, 10);
        stroke.add(s);
        stroke.end();
        // The dab due right after the first segment covers x in 2..6; pixel 3
        // is reached by no other dab.
        const QPointF px = canvas.toPixel(QPointF(3.5, 10.5));
        QVERIFY(qAlpha(canvas.image().pixel(int(std::floor(px.x())), int(std::floor(px.y())))) > 0);
    }

    void smudgeClipDoesNotDecayEarlierWork()
    {
        // With a half-selected area a smudge must act like the unclipped one
        // scaled by the coverage, not shrink with every dab (cov^N).
        BitmapCanvas canvas;
        canvas.setImage(QImage(200, 40, QImage::Format_ARGB32_Premultiplied));
        canvas.edit().fill(Qt::transparent);
        QPainter(&canvas.edit()).fillRect(0, 0, 30, 40, QColor(255, 0, 0));
        canvas.scale = 1.0;
        BrushPreset p = BrushPreset::defaultPen();
        p.blend = BrushBlend::Smudge;
        p.size = 20;
        p.tip.hardness = 1.0;
        p.flow = 1.0;
        p.opacity = 1.0;
        p.spacing = 0.05;
        p.sizeDynamic = BrushDynamic();
        p.opacityDynamic = BrushDynamic();
        p.flowDynamic = BrushDynamic();
        RasterBrushStroke stroke(p, Qt::black, 1.0);
        stroke.setClip([](const QPointF &) { return 0.5; });
        PenSample s;
        s.pos = QPointF(25, 20);
        s.pressure = 1.0f;
        stroke.begin(canvas, s);
        for (int x = 27; x <= 120; x += 2) {
            s.pos = QPointF(x, 20);
            s.timeMs += 8;
            stroke.add(s);
        }
        stroke.end();
        // Red was dragged right with half strength per dab: some red must
        // reach well beyond the start (it decays to nothing with cov^N).
        int maxX = 0;
        for (int x = 0; x < 200; ++x)
            if (qRed(canvas.image().pixel(x, 20)) > 40 && qAlpha(canvas.image().pixel(x, 20)) > 40)
                maxX = x;
        QVERIFY2(maxX > 60, qPrintable(QString::number(maxX)));
    }

    // ---- P1.4: preset switching and saving ------------------------------------
    void presetEditsGoToTheirOwnPreset()
    {
        BrushLibrary *lib = BrushLibrary::instance();
        BrushPreset a = BrushPreset::defaultPen();
        a.id = QStringLiteral("test.a");
        a.name = QStringLiteral("A");
        a.size = 5;
        a.builtin = false;
        BrushPreset b = a;
        b.id = QStringLiteral("test.b");
        b.name = QStringLiteral("B");
        b.size = 9;
        lib->addPreset(a);
        lib->addPreset(b);
        Document doc;
        doc.resetScene(Scene::createDefault());
        BrushTool brush;
        brush.setContext(&doc, nullptr, nullptr);
        lib->setCurrentPresetId(QStringLiteral("brush"), QStringLiteral("test.a"));
        brush.setBrushSize(33); // Pending: the save timer has not fired
        lib->setCurrentPresetId(QStringLiteral("brush"), QStringLiteral("test.b"));
        QCOMPARE(brush.brushSize(), 9.0);
        QCOMPARE(lib->preset(QStringLiteral("test.a"))->size, 33.0); // Not lost
        QCOMPARE(lib->preset(QStringLiteral("test.b"))->size, 9.0); // Not touched
    }

    void pendingPresetEditIsSavedWhenTheToolGoes()
    {
        BrushLibrary *lib = BrushLibrary::instance();
        BrushPreset a = BrushPreset::defaultPen();
        a.id = QStringLiteral("test.exit");
        a.name = QStringLiteral("Exit");
        a.size = 5;
        a.builtin = false;
        lib->addPreset(a);
        lib->setCurrentPresetId(QStringLiteral("brush"), QStringLiteral("test.exit"));
        {
            Document doc;
            BrushTool brush;
            brush.setContext(&doc, nullptr, nullptr);
            brush.setBrushSize(21);
        }
        QCOMPARE(lib->preset(QStringLiteral("test.exit"))->size, 21.0);
    }

    void flushDoesNotRebuildTheBars()
    {
        BrushLibrary *lib = BrushLibrary::instance();
        BrushPreset a = BrushPreset::defaultPen();
        a.id = QStringLiteral("test.flush");
        a.name = QStringLiteral("Flush");
        a.builtin = false;
        lib->addPreset(a);
        lib->setCurrentPresetId(QStringLiteral("brush"), QStringLiteral("test.flush"));
        Document doc;
        BrushTool brush;
        brush.setContext(&doc, nullptr, nullptr);
        brush.setBrushSize(12);
        QSignalSpy spy(&brush, &Tool::optionsChanged);
        brush.flushPreset();
        QCOMPARE(spy.count(), 0);
    }

    // ---- P1.5: eraser engine parameters ----------------------------------------
    void eraserPressureChangesTheBitmapSize()
    {
        auto erasedRows = [](float pressure) {
            Document doc;
            Layer *l = bitmapLayer(doc, QRect(-100, -100, 200, 200), QColor(0, 0, 0));
            EraserTool eraser;
            eraser.setContext(&doc, nullptr, nullptr);
            eraser.settings().size = 40;
            eraser.settings().pressureSize = true;
            eraser.settings().minSizeRatio = 0.1;
            eraser.press(ev(-60, 0, pressure, 0));
            for (int i = 1; i <= 20; ++i)
                eraser.move(ev(-60 + i * 6, 0, pressure, i * 8));
            eraser.release(ev(60, 0, pressure, 200));
            const BitmapCanvas &b = l->drawingAt(0)->layer(ArtLayer::Colour).bitmap;
            int rows = 0;
            for (int y = 0; y < b.height(); ++y)
                rows += qAlpha(b.image().pixel(100, y)) < 128;
            return rows;
        };
        const int light = erasedRows(0.1f);
        const int heavy = erasedRows(1.0f);
        QVERIFY2(heavy > light + 10, qPrintable(QString("%1 vs %2").arg(light).arg(heavy)));
    }

    // ---- P2: smudge click, contour editor, layout, NaN -----------------------------
    void singleClickSmudgeLeavesNoUndoStep()
    {
        BrushLibrary *lib = BrushLibrary::instance();
        BrushPreset sm = BrushPreset::defaultPen();
        sm.id = QStringLiteral("test.smudge");
        sm.name = QStringLiteral("Smudge");
        sm.blend = BrushBlend::Smudge;
        sm.builtin = false;
        lib->addPreset(sm);
        lib->setCurrentPresetId(QStringLiteral("brush"), QStringLiteral("test.smudge"));
        Document doc;
        bitmapLayer(doc, QRect(-50, -50, 100, 100), QColor(10, 200, 10));
        doc.setCurrentArtLayer(ArtLayer::Colour);
        BrushTool brush;
        brush.setContext(&doc, nullptr, nullptr);
        const int before = doc.undoStack()->count();
        brush.press(ev(0, 0));
        brush.release(ev(0, 0, 1.0f, 8));
        QCOMPARE(doc.undoStack()->count(), before);
    }

    void contourEditorDeletesBezierPointsAndIgnoresStaleOnes()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        wptest::useVectorArt(doc);
        Layer *layer = doc.currentLayer();
        const QString name = doc.createDrawing(layer->uid, 0);
        doc.exposeDrawing(layer->uid, 0, 5, name);
        doc.setCurrentFrame(0);
        Drawing d = *layer->drawingAt(0);
        FillRegion f;
        f.uid = newUid();
        f.path.moveTo(0, 0);
        f.path.cubicTo(30, -20, 70, -20, 100, 0); // Elements 1..3
        f.path.lineTo(100, 100);
        f.path.lineTo(0, 100);
        f.path.closeSubpath();
        d.layer(ArtLayer::Line).fills.push_back(f);
        doc.setDrawing(layer->uid, d, QStringLiteral("setup"));

        ContourEditorTool tool;
        tool.setContext(&doc, nullptr, nullptr);
        tool.activate();
        QPainterPath area;
        area.addRect(QRectF(-200, -200, 400, 400));
        tool.selectPointsInArea(area);
        tool.clearPointSelection();
        // Select a control point of the curve through the public selection.
        QPainterPath around;
        around.addRect(QRectF(25, -25, 10, 10)); // First control point (30, -20)
        tool.selectPointsInArea(around);
        QVERIFY(tool.selectedPointCount() >= 1);
        const int count = doc.undoStack()->count();
        QVERIFY(tool.deleteSelectedPoints());
        QCOMPARE(doc.undoStack()->count(), count + 1);
        const QPainterPath after = doc.currentDrawing()->layer(ArtLayer::Line).fills[0].path;
        QVERIFY(after.elementCount() < f.path.elementCount() + 0 || after != f.path);
        QVERIFY(after != f.path);

        // The selection is dropped when the frame changes.
        tool.selectAllPoints();
        QVERIFY(tool.selectedPointCount() > 0);
        doc.setCurrentFrame(3);
        QCOMPARE(tool.selectedPointCount(), 0);
        tool.deactivate();
    }

    void layoutTemplateFirstRunIsOneUndoStep()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        const int layers = int(doc.scene().drawingLayers().size());
        const int colours = doc.scene().palettes.palettes.isEmpty()
            ? 0
            : int(doc.scene().palettes.palettes[0].swatches.size());
        QVERIFY(layout::createTemplateLayer(&doc));
        doc.undoStack()->undo();
        QCOMPARE(int(doc.scene().drawingLayers().size()), layers);
        const int coloursAfter = doc.scene().palettes.palettes.isEmpty()
            ? 0
            : int(doc.scene().palettes.palettes[0].swatches.size());
        QCOMPARE(coloursAfter, colours);
    }

    void nanSamplesDoNotBreakCalibration()
    {
        const double nan = std::numeric_limits<double>::quiet_NaN();
        QVector<double> s { 0.2, nan, 0.5, 0.9, nan, 0.1 };
        const double p = pressurePercentile(s, 0.5);
        QVERIFY(std::isfinite(p));
        const ResponseCurve c(QVector<QPointF> { QPointF(nan, 0.5), QPointF(0, 0), QPointF(1, 1) });
        QVERIFY(std::isfinite(c.map(0.5)));
    }
};

QTEST_MAIN(TestAuditV2Tools)
#include "tst_audit_v2_tools.moc"
