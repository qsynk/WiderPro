#include "TestSupport.h"
#include "core/Document.h"
#include "render/Renderer.h"
#include "tools/inkpaint/CloseGapTool.h"
#include "tools/inkpaint/DropperTool.h"
#include "tools/inkpaint/PaintTool.h"
#include "tools/inkpaint/TextTool.h"
#include "tools/shapes/ShapeTool.h"

#include <QTest>

using namespace wp;

namespace {

ToolEvent ev(double x, double y, Qt::KeyboardModifiers m = {})
{
    ToolEvent e;
    e.stagePos = e.viewPos = QPointF(x, y);
    e.modifiers = m;
    return e;
}

void drag(Tool &t, QPointF a, QPointF b, Qt::KeyboardModifiers m = {})
{
    t.press(ev(a.x(), a.y(), m));
    t.move(ev((a.x() + b.x()) / 2, (a.y() + b.y()) / 2, m));
    t.move(ev(b.x(), b.y(), m));
    t.release(ev(b.x(), b.y(), m));
}

void click(Tool &t, double x, double y)
{
    t.press(ev(x, y));
    t.release(ev(x, y));
}

} // namespace

class TestInkPaintShapes : public QObject {
    Q_OBJECT

private:
    Document *doc = nullptr;
    ColorId black = 0, red = 0, blue = 0;

    template <class T> void ctx(T &tool) { tool.setContext(doc, nullptr, nullptr); }
    Drawing *drawing() { return doc->currentDrawing(); }
    const ArtContent &art(ArtLayer a) { return drawing()->layer(a); }
    int fills(ArtLayer a = ArtLayer::Colour) { return drawing() ? int(art(a).fills.size()) : 0; }
    int strokes(ArtLayer a = ArtLayer::Line) { return drawing() ? int(art(a).strokes.size()) : 0; }
    void square(double x0, double y0, double x1, double y1)
    {
        RectangleTool r;
        ctx(r);
        drag(r, { x0, y0 }, { x1, y1 });
    }

private slots:
    void init()
    {
        delete doc;
        doc = new Document;
        wptest::useVectorArt(*doc);
        const auto &sw = doc->scene().palettes.palettes[0].swatches;
        black = sw[0].id;
        red = sw[5].id;
        blue = sw[10].id;
        doc->setCurrentColor(black);
        ShapeTool::settings() = ShapeSettings();
        PaintTool::settings() = PaintSettings();
        PaintTool::settings().gapIndex = 0;
        DropperTool::settings() = DropperTool::Settings();
    }
    void cleanup()
    {
        delete doc;
        doc = nullptr;
    }

    void liveLiquidDrag()
    {
        doc->setSceneSettings(160, 100, 24, 8, Qt::transparent);
        auto *l = doc->currentLayer();
        l->effects.push_back(LayerEffect::create(LayerEffect::Type::LiquidShapes));
        ShapeTool::settings().autoFill = true;
        ShapeTool::settings().style = 1;
        square(-42, -20, -2, 20);
        doc->undoStack()->clear();
        auto render = [](const Scene &s) { return Renderer::renderFrame(s, 0, 1., true); };
        const auto original = render(doc->scene());
        RectangleTool r;
        ctx(r);
        r.press(ev(42, -20));
        r.move(ev(20, 20));
        QVERIFY(r.liquidPreview());
        QCOMPARE(qAlpha(render(*r.liquidPreview()).pixel(80, 50)), 0);
        r.move(ev(2, 20));
        QVERIFY(r.liquidPreview());
        const auto preview = render(*r.liquidPreview());
        QVERIFY(qAlpha(preview.pixel(80, 50)) > 220);
        QCOMPARE(render(doc->scene()), original);
        QCOMPARE(doc->undoStack()->count(), 0);
        r.cancel();
        QVERIFY(!r.liquidPreview());
        QCOMPARE(render(doc->scene()), original);
        drag(r, { 42, -20 }, { 2, 20 });
        QVERIFY(!r.liquidPreview());
        QCOMPARE(render(doc->scene()), preview);
        QCOMPARE(fills(), 2);
        doc->undoStack()->undo();
        QCOMPARE(render(doc->scene()), original);
    }

    void rectangleFlags()
    {
        QVERIFY(!drawing());
        square(-100, -100, 100, 100);
        QCOMPARE(strokes(), 1);
        const VectorStroke &s = art(ArtLayer::Line).strokes[0];
        QVERIFY(s.closed);
        QVERIFY(!s.smooth);
        QCOMPARE(s.type, StrokeType::Pencil);
        QCOMPARE(s.points.size(), 4);
        QCOMPARE(s.color, black);
        // One undo step, including the auto-created drawing.
        doc->undoStack()->undo();
        QVERIFY(!drawing());
        doc->undoStack()->redo();
        QCOMPARE(strokes(), 1);
    }

    void rectangleModifiers()
    {
        RectangleTool r;
        ctx(r);
        ShapeGeometry sq = r.build({ 0, 0 }, { 100, 40 }, Qt::ShiftModifier);
        QRectF b = QPolygonF(sq.points).boundingRect();
        QCOMPARE(b.width(), 100.0);
        QCOMPARE(b.height(), 100.0);
        ShapeGeometry c = r.build({ 0, 0 }, { 50, 30 }, Qt::AltModifier);
        b = QPolygonF(c.points).boundingRect();
        QCOMPARE(b.center(), QPointF(0, 0));
        QCOMPARE(b.width(), 100.0);
    }

    void ellipseAndLine()
    {
        EllipseTool e;
        ctx(e);
        drag(e, { 0, 0 }, { 100, 60 });
        QCOMPARE(strokes(), 1);
        const VectorStroke &s = art(ArtLayer::Line).strokes[0];
        QVERIFY(s.closed);
        QVERIFY(s.smooth);
        QVERIFY(s.points.size() >= 16);
        const ShapeGeometry circle = e.build({ 0, 0 }, { 100, 30 }, Qt::ShiftModifier);
        const QRectF b = QPolygonF(circle.points).boundingRect();
        QVERIFY(qAbs(b.width() - b.height()) < 1.0);

        LineTool l;
        ctx(l);
        drag(l, { 0, 0 }, { 100, 3 }, Qt::ShiftModifier);
        QCOMPARE(strokes(), 2);
        const VectorStroke &ls = art(ArtLayer::Line).strokes[1];
        QVERIFY(!ls.closed);
        QVERIFY(!ls.smooth);
        QCOMPARE(ls.points.size(), 2);
        QVERIFY(qAbs(ls.points[1].pos.y()) < 1e-6); // Snapped to 0 degrees
    }

    void polylineVariants()
    {
        PolylineTool p;
        ctx(p);
        p.activate();
        click(p, 0, 0);
        click(p, 100, 0);
        click(p, 100, 100);
        p.doubleClick(ev(100, 100));
        QCOMPARE(strokes(), 1);
        VectorStroke s = art(ArtLayer::Line).strokes[0];
        QVERIFY(!s.closed);
        QVERIFY(!s.smooth);
        QCOMPARE(s.points.size(), 3);

        // Click-drag makes a curve (densified), clicking the first point closes.
        click(p, 0, 200);
        p.press(ev(100, 200));
        p.move(ev(130, 160));
        p.move(ev(160, 120));
        p.release(ev(160, 120));
        click(p, 100, 300);
        click(p, 0, 300);
        click(p, 0, 200); // Close
        QCOMPARE(strokes(), 2);
        s = art(ArtLayer::Line).strokes[1];
        QVERIFY(s.closed);
        QVERIFY(!s.smooth);
        QVERIFY(s.points.size() > 6);

        // Esc cancels.
        click(p, 0, 0);
        click(p, 50, 50);
        QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QVERIFY(p.keyPress(&esc));
        QVERIFY(p.nodes().isEmpty());
        QCOMPARE(strokes(), 2);
        // Enter finishes.
        click(p, 0, 0);
        click(p, 50, 50);
        QKeyEvent en(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QVERIFY(p.keyPress(&en));
        QCOMPARE(strokes(), 3);
    }

    void autoFillAndStyle()
    {
        ShapeTool::settings().autoFill = true;
        doc->setCurrentColor(red);
        square(-50, -50, 50, 50);
        QCOMPARE(strokes(ArtLayer::Line), 1);
        QCOMPARE(fills(ArtLayer::Colour), 1);
        QCOMPARE(art(ArtLayer::Colour).fills[0].color, doc->secondaryColor());
        // Invisible style + draw behind
        ShapeTool::settings().autoFill = false;
        ShapeTool::settings().style = 1;
        ShapeTool::settings().drawBehind = true;
        square(-10, -10, 10, 10);
        QCOMPARE(strokes(), 2);
        QCOMPARE(art(ArtLayer::Line).strokes[0].type, StrokeType::Invisible);
        // On the Colour layer the fill goes to the same layer.
        doc->setCurrentArtLayer(ArtLayer::Underlay);
        ShapeTool::settings().autoFill = true;
        ShapeTool::settings().style = 0;
        square(-5, -5, 5, 5);
        QCOMPARE(fills(ArtLayer::Underlay), 1);
    }

    void snapToGrid()
    {
        ViewOptions v = doc->viewOptions();
        v.snapToGrid = true;
        v.gridSpacing = 50;
        doc->setViewOptions(v);
        LineTool l;
        ctx(l);
        drag(l, { 3, 4 }, { 98, 52 });
        const VectorStroke &s = art(ArtLayer::Line).strokes[0];
        QCOMPARE(s.points[0].pos, QPointF(0, 0));
        QCOMPARE(s.points[1].pos, QPointF(100, 50));
    }

    void paintFillsClosedSquare()
    {
        square(-100, -100, 100, 100);
        PaintToolPaint paint;
        ctx(paint);
        QVERIFY(paint.applyAt({ 0, 0 }));
        QCOMPARE(fills(), 1);
        QCOMPARE(art(ArtLayer::Colour).fills[0].color, black);
        QVERIFY(art(ArtLayer::Colour).fills[0].path.contains(QPointF(0, 0)));
        QVERIFY(!art(ArtLayer::Colour).fills[0].path.contains(QPointF(300, 0)));
        doc->undoStack()->undo();
        QCOMPARE(fills(), 0);
        doc->undoStack()->redo();
        QCOMPARE(fills(), 1);
    }

    void paintViaMouseClick()
    {
        square(-100, -100, 100, 100);
        PaintToolPaint paint;
        ctx(paint);
        click(paint, 10, 10);
        QVERIFY(fillops::AsyncQueue::instance().waitIdle()); // Fills run on a worker
        QCOMPARE(fills(), 1);
    }

    void fillFailsOnOpenShape()
    {
        PolylineTool p;
        ctx(p);
        p.activate();
        click(p, -100, -100);
        click(p, -100, 100);
        click(p, 100, 100);
        click(p, 100, -100);
        p.doubleClick(ev(100, -100));
        QCOMPARE(strokes(), 1);
        PaintToolPaint paint;
        ctx(paint);
        QVERIFY(!paint.applyAt({ 0, 0 }));
        QCOMPARE(fills(), 0);
    }

    void closeGapThenFill()
    {
        PolylineTool p;
        ctx(p);
        p.activate();
        click(p, -100, -100);
        click(p, -100, 100);
        click(p, 100, 100);
        click(p, 100, -100);
        p.doubleClick(ev(100, -100));
        PaintToolPaint paint;
        ctx(paint);
        QVERIFY(!paint.applyAt({ 0, 0 }));
        CloseGapTool gap;
        ctx(gap);
        // Ends are snapped to the stroke end points even when released nearby.
        drag(gap, { -95, -98 }, { 98, -97 });
        QCOMPARE(strokes(), 2);
        const VectorStroke &g = art(ArtLayer::Line).strokes[1];
        QCOMPARE(g.type, StrokeType::Invisible);
        QCOMPARE(g.points.size(), 2);
        QCOMPARE(g.points[0].pos, QPointF(-100, -100));
        QCOMPARE(g.points[1].pos, QPointF(100, -100));
        QVERIFY(paint.applyAt({ 0, 0 }));
        QCOMPARE(fills(), 1);
        doc->undoStack()->undo(); // The fill
        QCOMPARE(fills(), 0);
        doc->undoStack()->undo(); // The gap
        QCOMPARE(strokes(), 1);
    }

    void gapSettingClosesSmallGap()
    {
        // A square whose last side stops 14 units short of the corner.
        PolylineTool p;
        ctx(p);
        p.activate();
        click(p, -100, -86);
        click(p, -100, 100);
        click(p, 100, 100);
        click(p, 100, -100);
        click(p, -100, -100);
        p.doubleClick(ev(-100, -100));
        // (End points 14 apart in y: -86 vs -100.)
        PaintToolPaint paint;
        ctx(paint);
        PaintTool::settings().gapIndex = 0;
        QVERIFY(!paint.applyAt({ 0, 0 }));
        PaintTool::settings().gapIndex = 2; // Medium: 6 px, still too small
        QVERIFY(!paint.applyAt({ 0, 0 }));
        PaintTool::settings().gapIndex = 3; // Large: 12 px
        QVERIFY(paint.applyAt({ 0, 0 }));
    }

    void paintUnpaintedSkipsFilled()
    {
        square(-100, -100, 100, 100);
        PaintToolPaint paint;
        ctx(paint);
        QVERIFY(paint.applyAt({ 0, 0 }));
        doc->setCurrentColor(red);
        PaintToolUnpainted unpainted;
        ctx(unpainted);
        QVERIFY(!unpainted.applyAt({ 0, 0 }));
        QCOMPARE(fills(), 1);
        QCOMPARE(art(ArtLayer::Colour).fills[0].color, black);
        // But it fills a fresh zone.
        square(200, -100, 300, 100);
        QVERIFY(unpainted.applyAt({ 250, 0 }));
        QCOMPARE(fills(), 2);
        QCOMPARE(art(ArtLayer::Colour).fills[1].color, red);
    }

    void repaintRecolours()
    {
        square(-100, -100, 100, 100);
        PaintToolRepaint repaint;
        ctx(repaint);
        QVERIFY(!repaint.applyAt({ 0, 0 })); // Nothing to repaint yet
        QCOMPARE(fills(), 0);
        PaintToolPaint paint;
        ctx(paint);
        QVERIFY(paint.applyAt({ 0, 0 }));
        doc->setCurrentColor(blue);
        QVERIFY(repaint.applyAt({ 0, 0 }));
        QCOMPARE(fills(), 1);
        QCOMPARE(art(ArtLayer::Colour).fills[0].color, blue);
        doc->undoStack()->undo();
        QCOMPARE(art(ArtLayer::Colour).fills[0].color, black);
    }

    void repaintRecoloursStroke()
    {
        square(-100, -100, 100, 100);
        doc->setCurrentColor(red);
        PaintToolRepaint repaint;
        ctx(repaint);
        QVERIFY(repaint.applyAt({ -100, 0 })); // On the left edge
        QCOMPARE(art(ArtLayer::Line).strokes[0].color, red);
    }

    void unpaintRemoves()
    {
        square(-100, -100, 100, 100);
        PaintToolPaint paint;
        ctx(paint);
        QVERIFY(paint.applyAt({ 0, 0 }));
        PaintToolUnpaint unpaint;
        ctx(unpaint);
        QVERIFY(unpaint.applyAt({ 0, 0 }));
        QCOMPARE(fills(), 0);
        QVERIFY(!unpaint.applyAt({ 0, 0 }));
        doc->undoStack()->undo();
        QCOMPARE(fills(), 1);
    }

    void protectedColoursAreRespected()
    {
        square(-100, -100, 100, 100);
        PaintToolPaint paint;
        ctx(paint);
        QVERIFY(paint.applyAt({ 0, 0 }));
        doc->modifyPalettes("protect", [&](PaletteList &l) { l.palettes[0].find(black)->isProtected = true; });
        doc->setCurrentColor(red);
        QVERIFY(!paint.applyAt({ 0, 0 }));
        PaintToolUnpaint unpaint;
        ctx(unpaint);
        QVERIFY(!unpaint.applyAt({ 0, 0 }));
        QCOMPARE(fills(), 1);
        QCOMPARE(art(ArtLayer::Colour).fills[0].color, black);
        // Protected line colour is not recoloured either.
        PaintToolRepaint repaint;
        ctx(repaint);
        QVERIFY(!repaint.applyAt({ -100, 0 }));
        QCOMPARE(art(ArtLayer::Line).strokes[0].color, black);
    }

    void lassoPaintsSeveralZones()
    {
        square(-100, -100, 100, 100);
        square(200, -100, 400, 100);
        square(600, -100, 700, 100); // Outside the lasso
        PaintToolPaint paint;
        ctx(paint);
        paint.press(ev(-150, -150));
        paint.move(ev(450, -150));
        paint.move(ev(450, 150));
        paint.release(ev(-150, 150));
        QVERIFY(fillops::AsyncQueue::instance().waitIdle());
        QCOMPARE(fills(), 2);
        QVERIFY(art(ArtLayer::Colour).fills[0].path.contains(QPointF(0, 0)));
        QVERIFY(art(ArtLayer::Colour).fills[1].path.contains(QPointF(300, 0)));
        doc->undoStack()->undo();
        QCOMPARE(fills(), 0);
        doc->undoStack()->redo();
        QCOMPARE(fills(), 2);

        // Unpaint with a lasso removes them again, Repaint recolours.
        doc->setCurrentColor(red);
        PaintToolRepaint repaint;
        ctx(repaint);
        repaint.press(ev(-150, -150));
        repaint.move(ev(450, -150));
        repaint.move(ev(450, 150));
        repaint.release(ev(-150, 150));
        QVERIFY(fillops::AsyncQueue::instance().waitIdle());
        QCOMPARE(art(ArtLayer::Colour).fills[0].color, red);
        QCOMPARE(art(ArtLayer::Colour).fills[1].color, red);
        PaintToolUnpaint unpaint;
        ctx(unpaint);
        unpaint.press(ev(-150, -150));
        unpaint.move(ev(450, -150));
        unpaint.move(ev(450, 150));
        unpaint.release(ev(-150, 150));
        QVERIFY(fillops::AsyncQueue::instance().waitIdle());
        QCOMPARE(fills(), 0);
    }

    void applyToAllDrawings()
    {
        square(-100, -100, 100, 100);
        doc->setCurrentFrame(1);
        square(-100, -100, 100, 100);
        QVERIFY(doc->currentLayer()->drawingAt(0) != doc->currentLayer()->drawingAt(1));
        doc->setCurrentFrame(0);
        PaintTool::settings().allDrawings = true;
        PaintToolPaint paint;
        ctx(paint);
        QVERIFY(paint.applyAt({ 0, 0 }));
        doc->setCurrentFrame(1);
        QCOMPARE(fills(), 1);
        doc->setCurrentFrame(0);
        QCOMPARE(fills(), 1);
        doc->undoStack()->undo(); // One step for both
        QCOMPARE(fills(), 0);
        doc->setCurrentFrame(1);
        QCOMPARE(fills(), 0);
    }

    void robustness()
    {
        PaintToolPaint paint;
        ctx(paint);
        QVERIFY(!paint.applyAt({ 0, 0 })); // Empty cell
        square(-100, -100, 100, 100);
        doc->modifyLayer(doc->currentLayerUid(), "lock", [](Layer &l) { l.locked = true; });
        QVERIFY(!paint.applyAt({ 0, 0 }));
        RectangleTool r;
        ctx(r);
        drag(r, { 0, 0 }, { 10, 10 });
        QCOMPARE(strokes(), 1);
        doc->modifyLayer(doc->currentLayerUid(), "unlock", [](Layer &l) { l.locked = false; });
        doc->modifyLayer(doc->currentLayerUid(), "hide", [](Layer &l) { l.visible = false; });
        QVERIFY(!paint.applyAt({ 0, 0 }));
        // Empty palette: dropper must not crash and may add a palette.
        doc->modifyLayer(doc->currentLayerUid(), "show", [](Layer &l) { l.visible = true; });
        doc->modifyPalettes("clear", [](PaletteList &l) { l.palettes.clear(); });
        DropperTool d;
        ctx(d);
        d.pick({ 0, 0 });
        TextTool t;
        ctx(t);
        t.commitText(QString(), { 0, 0 });
        t.cancel();
        t.deactivate();
        doc->resetScene(Scene::createDefault());
        PolylineTool p;
        ctx(p);
        p.activate();
        click(p, 0, 0);
        emit doc->documentReset();
        QVERIFY(p.nodes().isEmpty());
    }

    void dropperPicksStrokeColour()
    {
        doc->setCurrentColor(red);
        square(-100, -100, 100, 100);
        doc->setCurrentColor(black);
        DropperTool d;
        ctx(d);
        click(d, -100, 0);
        QCOMPARE(doc->currentColor(), red);
        // A fill is picked too.
        doc->setCurrentColor(blue);
        PaintToolPaint paint;
        ctx(paint);
        QVERIFY(paint.applyAt({ 0, 0 }));
        doc->setCurrentColor(black);
        QVERIFY(d.pick({ 0, 0 }));
        QCOMPARE(doc->currentColor(), blue);
    }

    void dropperSamplesPixelsAndAddsSwatch()
    {
        // Bitmap art with a colour no swatch has.
        square(-10, -10, 10, 10);
        doc->modifyLayer(doc->currentLayerUid(), "bmp",
            [](Layer &l) { l.artMode[size_t(int(ArtLayer::Underlay))] = ArtMode::Bitmap; });
        Drawing d = *drawing();
        paintops::paintPathIntoBitmap(d.layer(ArtLayer::Underlay), [] {
            QPainterPath p;
            p.addRect(QRectF(100, 100, 50, 50));
            return p;
        }(), QColor(0x12, 0x34, 0x56));
        doc->setDrawing(doc->currentLayerUid(), d, "bitmap");
        const int before = int(doc->scene().palettes.palettes[0].swatches.size());
        DropperTool dr;
        ctx(dr);
        DropperTool::settings().addNewSwatch = false;
        // Drawing goes on with the picked colour. The palette stays as it is.
        QVERIFY(dr.pick({ 120, 120 }));
        QCOMPARE(doc->currentColor(), freeColor(QColor(0x12, 0x34, 0x56)));
        QCOMPARE(int(doc->scene().palettes.palettes[0].swatches.size()), before);
        DropperTool::settings().addNewSwatch = true;
        QVERIFY(dr.pick({ 120, 120 }));
        const auto &sw = doc->scene().palettes.palettes[0].swatches;
        QCOMPARE(int(sw.size()), before + 1);
        QCOMPARE(sw.last().name, QStringLiteral("Picked #123456"));
        QCOMPARE(doc->currentColor(), sw.last().id);
        // Picking it again reuses the swatch.
        doc->setCurrentColor(black);
        QVERIFY(dr.pick({ 120, 120 }));
        QCOMPARE(int(doc->scene().palettes.palettes[0].swatches.size()), before + 1);
        QCOMPARE(doc->currentColor(), sw.last().id);
        // Current layer only: the bitmap layer is the current layer, so still found.
        DropperTool::settings().allLayers = false;
        doc->setCurrentColor(black);
        QVERIFY(dr.pick({ 120, 120 }));
    }

    void textCreatesFill()
    {
        TextTool t;
        ctx(t);
        t.settings().size = 60;
        doc->setCurrentColor(red);
        QVERIFY(t.commitText(QStringLiteral("Hi\nyo"), { 10, 20 }));
        doc->setCurrentArtLayer(ArtLayer::Line);
        QCOMPARE(fills(ArtLayer::Line), 1);
        const FillRegion &f = art(ArtLayer::Line).fills[0];
        QCOMPARE(f.color, red);
        const QRectF b = f.path.boundingRect();
        QVERIFY(b.width() > 20 && b.height() > 40);
        QVERIFY(b.left() >= 9 && b.top() >= 19);
        doc->undoStack()->undo();
        QVERIFY(!drawing());
    }

    void bitmapFill()
    {
        doc->modifyLayer(doc->currentLayerUid(), "bmp",
            [](Layer &l) { l.artMode[size_t(int(ArtLayer::Line))] = ArtMode::Bitmap; });
        square(-50, -50, 50, 50); // Drawn into the bitmap
        QVERIFY(!art(ArtLayer::Line).bitmap.isNull());
        PaintToolPaint paint;
        ctx(paint);
        doc->setCurrentColor(red);
        auto pixelAt = [&](double x, double y) {
            const BitmapCanvas &bm = art(ArtLayer::Line).bitmap;
            const QPointF p = bm.toPixel(QPointF(x, y));
            return bm.image().pixelColor(int(p.x()), int(p.y()));
        };
        QCOMPARE(pixelAt(0, 0).alpha(), 0);
        QVERIFY(paint.applyAt({ 0, 0 }));
        QCOMPARE(pixelAt(0, 0).rgb(), QColor(0xe5, 0x39, 0x35).rgb());
        QCOMPARE(pixelAt(0, 0).alpha(), 255);
        QCOMPARE(pixelAt(150, 0).alpha(), 0); // Outside is untouched
        doc->undoStack()->undo();
        QCOMPARE(pixelAt(0, 0).alpha(), 0);
        doc->undoStack()->redo();
        QCOMPARE(pixelAt(0, 0).alpha(), 255);
        // Unpaint erases the filled region; Paint Unpainted refuses painted pixels.
        PaintToolUnpainted un;
        ctx(un);
        QVERIFY(!un.applyAt({ 0, 0 }));
        PaintToolUnpaint unpaint;
        ctx(unpaint);
        QVERIFY(unpaint.applyAt({ 0, 0 }));
        QVERIFY(pixelAt(0, 0).alpha() < 255);
        // Open area leaks to the border: refused.
        QVERIFY(!paint.applyAt({ 150, 0 }));
    }

    void bitmapShapes()
    {
        doc->modifyLayer(doc->currentLayerUid(), "bmp",
            [](Layer &l) { l.artMode[size_t(int(ArtLayer::Line))] = ArtMode::Bitmap; });
        ShapeTool::settings().autoFill = true;
        doc->setCurrentColor(blue);
        EllipseTool e;
        ctx(e);
        drag(e, { -40, -40 }, { 40, 40 });
        const BitmapCanvas &bm = art(ArtLayer::Line).bitmap;
        const QPointF c = bm.toPixel(QPointF(0, 0));
        QCOMPARE(bm.image().pixelColor(int(c.x()), int(c.y())).alpha(), 255);
        QCOMPARE(strokes(), 0);
    }
};

QTEST_MAIN(TestInkPaintShapes)
#include "tst_inkpaint_shapes.moc"
