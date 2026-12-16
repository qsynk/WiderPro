// Selection system (roadmap G11, G12, G89, G4 wand, "mask from selection" of
// G1): the raster selection mask maths, the magic wand, selection from a
// layer, edits clipped to the selection, and undo.

#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/Selection.h"
#include "render/Renderer.h"
#include "render/brush/RasterBrushStroke.h"
#include "TestSupport.h"
#include "tools/SelectionOps.h"
#include "tools/ToolSupport.h"
#include "tools/drawing/EraserTool.h"
#include "tools/select/MagicWandTool.h"

#include <QElapsedTimer>
#include <QPainter>
#include <memory>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTest>
#include <QUndoStack>

using namespace wp;
using Op = SelectionMask::Op;

namespace {

SelectionMask rectMask(int x, int y, int w, int h, int value = 255)
{
    SelectionMask m;
    m.alpha = QImage(w, h, QImage::Format_Alpha8);
    m.alpha.fill(value);
    m.origin = QPointF(x, y);
    return m;
}

// Sum of the alpha values / 255 (number of fully selected pixels).
int count(const SelectionMask &m)
{
    if (m.isEmpty())
        return 0;
    int n = 0;
    for (int y = 0; y < m.alpha.height(); ++y)
        for (int x = 0; x < m.alpha.width(); ++x)
            n += m.alpha.constScanLine(y)[x] ? 1 : 0;
    return n;
}

int v(const SelectionMask &m, double x, double y)
{
    return m.valueAt(QPointF(x + 0.5, y + 0.5)); // Pixel (x, y)
}

void smallCamera(Document &doc)
{
    doc.scene().width = 200;
    doc.scene().height = 100;
    doc.notifyLayersChanged();
}

QImage frame(const Document &doc, int f = 0)
{
    return Renderer::renderFrame(doc.scene(), f, 1.0, true).convertToFormat(QImage::Format_ARGB32);
}

QColor at(const QImage &img, double x, double y)
{
    return img.pixelColor(int(x + 100), int(y + 50));
}

// A drawing layer with a bitmap (stage coordinates) on every frame; it
// becomes the current layer. `paint` draws into the bitmap (pixel coords).
Layer *bitmapLayer(Document &doc, const QRect &rect, const QColor &fill,
    const std::function<void(QPainter &)> &paint = {})
{
    Layer *l = doc.addLayer(LayerType::Drawing);
    doc.setCurrentLayer(l->uid);
    const QString name = doc.createDrawing(l->uid, 0);
    doc.exposeDrawing(l->uid, 0, doc.scene().frameCount - 1, name);
    doc.setCurrentArtLayer(ArtLayer::Colour);
    BitmapCanvas &b = l->findDrawing(name)->layer(ArtLayer::Colour).bitmap;
    b.image = QImage(rect.size(), QImage::Format_ARGB32_Premultiplied);
    b.image.fill(fill);
    b.origin = rect.topLeft();
    b.scale = 1.0;
    if (paint) {
        QPainter p(&b.image);
        paint(p);
    }
    doc.notifyLayersChanged();
    return l;
}

// A 160 x 80 ring (10 px thick black wall) whose interior is transparent.
Layer *ringLayer(Document &doc, const std::function<void(QPainter &)> &extra = {})
{
    return bitmapLayer(doc, QRect(-80, -40, 160, 80), Qt::transparent, [&](QPainter &p) {
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.fillRect(0, 0, 160, 80, Qt::black);
        p.fillRect(10, 10, 140, 60, Qt::transparent);
        if (extra)
            extra(p);
    });
}

selops::WandOptions exact()
{
    selops::WandOptions o;
    o.tolerance = 10;
    o.antialias = false;
    return o;
}

} // namespace

class TestSelection : public QObject {
    Q_OBJECT

private slots:
    // ---- mask maths ------------------------------------------------------
    void combineOps()
    {
        const SelectionMask a = rectMask(0, 0, 10, 10), b = rectMask(5, 5, 10, 10);
        const SelectionMask add = a.combine(b, Op::Add);
        QCOMPARE(add.bounds(), QRectF(0, 0, 15, 15));
        QCOMPARE(count(add), 175);
        QCOMPARE(v(add, 2, 2), 255);
        QCOMPARE(v(add, 12, 12), 255);
        QCOMPARE(v(add, 12, 2), 0);
        const SelectionMask sub = a.combine(b, Op::Subtract);
        QCOMPARE(count(sub), 75);
        QCOMPARE(v(sub, 7, 7), 0);
        QCOMPARE(v(sub, 2, 7), 255);
        const SelectionMask inter = a.combine(b, Op::Intersect);
        QCOMPARE(inter.bounds(), QRectF(5, 5, 5, 5));
        QCOMPARE(count(inter), 25);
        QCOMPARE(a.combine(b, Op::Replace).bounds(), b.bounds());
        // Nothing left: the null mask.
        QVERIFY(a.combine(rectMask(20, 20, 3, 3), Op::Intersect).isEmpty());
        QVERIFY(a.combine(a, Op::Subtract).isEmpty());
        // Empty operands.
        QCOMPARE(SelectionMask().combine(b, Op::Add).bounds(), b.bounds());
        QVERIFY(SelectionMask().combine(b, Op::Subtract).isEmpty());
        QCOMPARE(a.combine(SelectionMask(), Op::Add).bounds(), a.bounds());
    }

    void combineSoftValues()
    {
        const SelectionMask a = rectMask(0, 0, 4, 4, 200), b = rectMask(0, 0, 4, 4, 100);
        QCOMPARE(v(a.combine(b, Op::Add), 1, 1), 200);
        QCOMPARE(v(a.combine(b, Op::Intersect), 1, 1), 100);
        QCOMPARE(v(a.combine(b, Op::Subtract), 1, 1), 122); // 200 * 155 / 255
    }

    void combineOnDifferentGrids()
    {
        // `b` sits on a grid shifted by half a pixel and twice as coarse.
        SelectionMask a = rectMask(0, 0, 8, 8);
        SelectionMask b = rectMask(0, 0, 2, 2);
        b.scale = 2.0;
        b.origin = QPointF(0.5, 0.5); // Covers stage 0.5 .. 4.5
        const SelectionMask r = a.combine(b, Op::Intersect);
        // Pixel centres of a (x + 0.5) from 0.5 to 3.5 lie inside b.
        QCOMPARE(r.bounds(), QRectF(0, 0, 4, 4));
    }

    void growAndShrinkAreDiscs()
    {
        const SelectionMask dot = rectMask(5, 5, 1, 1);
        const SelectionMask g1 = dot.grown(1);
        QCOMPARE(count(g1), 5);
        QCOMPARE(v(g1, 4, 5), 255);
        QCOMPARE(v(g1, 4, 4), 0); // Diagonal is outside the disc
        QCOMPARE(count(dot.grown(2)), 13);
        const SelectionMask sq = rectMask(0, 0, 10, 10);
        QCOMPARE(count(sq.grown(2)), 184); // 100 + 4 * 20 + 4 corner pixels
        QCOMPARE(sq.grown(2).bounds(), QRectF(-2, -2, 14, 14));
        QCOMPARE(count(sq.shrunk(2)), 36);
        QCOMPARE(sq.shrunk(2).bounds(), QRectF(2, 2, 6, 6));
        QCOMPARE(count(rectMask(0, 0, 3, 3).shrunk(1)), 1);
        QVERIFY(rectMask(0, 0, 3, 3).shrunk(2).isEmpty());
        QVERIFY(dot.shrunk(1).isEmpty());
        // Growing then shrinking a convex block returns it.
        QCOMPARE(count(sq.grown(3).shrunk(3)), 100);
    }

    void featherBlursTheEdge()
    {
        const SelectionMask half = rectMask(0, 0, 10, 20);
        const SelectionMask f = half.feathered(4);
        QCOMPARE(v(f, 4, 10), 255); // Deep inside: unchanged
        QCOMPARE(v(f, 14, 10), 0);
        QVERIFY(v(f, 9, 10) > v(f, 10, 10));
        const int sum = v(f, 9, 10) + v(f, 10, 10);
        QVERIFY2(sum >= 254 && sum <= 256, qPrintable(QString::number(sum)));
        for (int x = 5; x < 13; ++x)
            QVERIFY(v(f, x, 10) >= v(f, x + 1, 10));
        QCOMPARE(f.bounds().left(), -4.0); // Spreads outward by the radius
        QCOMPARE(f.bounds().right(), 14.0);
        QVERIFY(v(f, -4, 10) > 0);
        QCOMPARE(v(f, -5, 10), 0);
    }

    void invertWithinArea()
    {
        const SelectionMask m = rectMask(2, 2, 4, 4);
        const SelectionMask inv = m.inverted(QRectF(0, 0, 10, 10));
        QCOMPARE(inv.bounds(), QRectF(0, 0, 10, 10));
        QCOMPARE(count(inv), 84);
        QCOMPARE(v(inv, 3, 3), 0);
        QCOMPARE(v(inv, 0, 0), 255);
        QCOMPARE(v(rectMask(0, 0, 2, 2, 100).inverted(QRectF(0, 0, 4, 4)), 0, 0), 155);
        const SelectionMask all = SelectionMask().inverted(QRectF(-3, -2, 6, 4));
        QCOMPARE(all.bounds(), QRectF(-3, -2, 6, 4));
        QCOMPARE(count(all), 24);
        QVERIFY(m.inverted(QRectF(2, 2, 4, 4)).isEmpty());
    }

    void outlineIsThePixelEdge()
    {
        const SelectionMask m = rectMask(3, 4, 10, 6);
        QCOMPARE(m.outline().boundingRect(), QRectF(3, 4, 10, 6));
        QVERIFY(m.outline().contains(QPointF(5, 5)));
        QVERIFY(!m.outline().contains(QPointF(1, 1)));
        QCOMPARE(SelectionMask().outline().isEmpty(), true);
        // A ring has two edges.
        const SelectionMask ring = rectMask(0, 0, 10, 10).combine(rectMask(3, 3, 4, 4), Op::Subtract);
        QCOMPARE(ring.outline().toSubpathPolygons().size(), 2);
        QVERIFY(!ring.outline().contains(QPointF(5, 5)));
    }

    void fromPathRasterises()
    {
        QPainterPath rect;
        rect.addRect(QRectF(2, 3, 5, 4));
        const SelectionMask hard = SelectionMask::fromPath(rect, false);
        QCOMPARE(hard.bounds(), QRectF(2, 3, 5, 4));
        QCOMPARE(count(hard), 20);
        QPainterPath half;
        half.addRect(QRectF(2.5, 3, 4, 4));
        const SelectionMask soft = SelectionMask::fromPath(half, true);
        QVERIFY(std::abs(v(soft, 2, 4) - 128) <= 2);
        QCOMPARE(v(soft, 3, 4), 255);
        QVERIFY(std::abs(v(soft, 6, 4) - 128) <= 2);
        QVERIFY(SelectionMask::fromPath(QPainterPath(), true).isEmpty());
    }

    void coverageAt()
    {
        const SelectionMask m = rectMask(2, 2, 3, 3, 128);
        QCOMPARE(m.coverageAt(QPointF(3.5, 3.5)), 128 / 255.0);
        QCOMPARE(m.coverageAt(QPointF(1.9, 3.5)), 0.0);
        QCOMPARE(m.coverageAt(QPointF(5.0, 3.5)), 0.0);
    }

    // ---- document ---------------------------------------------------------
    void undoRedoOfSelectionChanges()
    {
        Document doc;
        QSignalSpy spy(&doc, &Document::selectionChanged);
        QVERIFY(!doc.hasSelection());
        const int base = doc.undoStack()->index();
        doc.clearSelection(); // Nothing to clear: no step
        QCOMPARE(doc.undoStack()->index(), base);
        doc.setSelection(rectMask(0, 0, 4, 4), QStringLiteral("A"));
        QCOMPARE(doc.undoStack()->index(), base + 1);
        QCOMPARE(spy.count(), 1);
        doc.setSelection(rectMask(10, 10, 2, 2), QStringLiteral("B"));
        QCOMPARE(doc.selection().bounds(), QRectF(10, 10, 2, 2));
        doc.undoStack()->undo();
        QCOMPARE(doc.selection().bounds(), QRectF(0, 0, 4, 4));
        doc.undoStack()->undo();
        QVERIFY(!doc.hasSelection());
        doc.undoStack()->redo();
        doc.undoStack()->redo();
        QCOMPARE(doc.selection().bounds(), QRectF(10, 10, 2, 2));
        doc.clearSelection();
        QVERIFY(!doc.hasSelection());
        doc.undoStack()->undo();
        QCOMPARE(doc.selection().bounds(), QRectF(10, 10, 2, 2));
        QCOMPARE(spy.count(), 8);
        // A new scene drops the selection (and tells the views).
        doc.resetScene(Scene::createDefault());
        QVERIFY(!doc.hasSelection());
        QCOMPARE(spy.count(), 9);
        // An all-zero mask is no selection.
        doc.setSelection(rectMask(0, 0, 3, 3, 0), QStringLiteral("Z"));
        QVERIFY(!doc.hasSelection());
    }

    void selectAllInvertGrowShrinkFeather()
    {
        Document doc;
        smallCamera(doc);
        QVERIFY(selops::selectAll(doc));
        QCOMPARE(doc.selection().bounds(), QRectF(-100, -50, 200, 100));
        QVERIFY(selops::shrinkSelection(doc, 10));
        QCOMPARE(doc.selection().bounds(), QRectF(-90, -40, 180, 80));
        QVERIFY(selops::invertSelection(doc));
        QCOMPARE(v(doc.selection(), 0, 0), 0); // The middle is out now
        QCOMPARE(v(doc.selection(), -95, 0), 255); // The rim is in
        QCOMPARE(v(doc.selection(), -150, 0), 255); // So is the margin around the camera
        QVERIFY(selops::invertSelection(doc));
        QCOMPARE(doc.selection().bounds(), QRectF(-90, -40, 180, 80));
        QVERIFY(selops::growSelection(doc, 5));
        QCOMPARE(doc.selection().bounds(), QRectF(-95, -45, 190, 90));
        QVERIFY(selops::featherSelection(doc, 3));
        QVERIFY(doc.selection().bounds().width() > 190);
        // Each was one undo step.
        for (int i = 0; i < 6; ++i)
            doc.undoStack()->undo();
        QVERIFY(!doc.hasSelection());
    }

    // ---- magic wand -------------------------------------------------------
    void wandSelectsTheClosedShapeWithTolerance()
    {
        Document doc;
        smallCamera(doc);
        // A faint patch inside: alpha 20 grey, distance 80 from clear.
        ringLayer(doc, [](QPainter &p) {
            p.fillRect(60, 25, 20, 20, QColor(255, 255, 255, 20)); // Premultiplied: 20 20 20 20
        });
        selops::WandOptions o = exact();
        o.tolerance = 10;
        SelectionMask m = selops::wandAt(doc, QPointF(-60, 0), o);
        QCOMPARE(m.bounds(), QRectF(-70, -30, 140, 60));
        QCOMPARE(count(m), 140 * 60 - 20 * 20); // The patch is a different colour
        QCOMPARE(v(m, -60, 0), 255);
        QCOMPARE(v(m, -10, -5), 0); // Patch: bitmap (60,25) -> stage (-20,-15)
        QCOMPARE(v(m, -15, -10), 0);
        o.tolerance = 20; // 20 * 4 = 80 reaches the patch
        m = selops::wandAt(doc, QPointF(-60, 0), o);
        QCOMPARE(count(m), 140 * 60);
        // The wall is not selected, the outside is another region.
        QCOMPARE(v(m, -75, 0), 0);
        const SelectionMask outside = selops::wandAt(doc, QPointF(-150, 0), o);
        QCOMPARE(v(outside, -150, 0), 255);
        QCOMPARE(v(outside, -60, 0), 0);
        // A click on the wall selects the wall.
        const SelectionMask wall = selops::wandAt(doc, QPointF(-75, 0), o);
        QCOMPARE(count(wall), 160 * 80 - 140 * 60);
    }

    void wandAreaScalingAndAntialias()
    {
        Document doc;
        smallCamera(doc);
        ringLayer(doc);
        selops::WandOptions o = exact();
        o.areaScale = 2;
        QCOMPARE(selops::wandAt(doc, QPointF(0, 0), o).bounds(), QRectF(-72, -32, 144, 64));
        o.areaScale = -2;
        QCOMPARE(selops::wandAt(doc, QPointF(0, 0), o).bounds(), QRectF(-68, -28, 136, 56));
        o.areaScale = 0;
        o.antialias = true;
        const SelectionMask soft = selops::wandAt(doc, QPointF(0, 0), o);
        QCOMPARE(v(soft, 0, 0), 255);
        const int edgeIn = v(soft, -70, 0), edgeOut = v(soft, -71, 0);
        QVERIFY(edgeIn > 128 && edgeIn < 255);
        QVERIFY(edgeOut > 0 && edgeOut < 128);
    }

    void wandClosesGaps()
    {
        Document doc;
        smallCamera(doc);
        // A 3 px opening in the right wall.
        ringLayer(doc, [](QPainter &p) { p.fillRect(150, 38, 10, 3, Qt::transparent); });
        selops::WandOptions o = exact();
        QVERIFY(count(selops::wandAt(doc, QPointF(0, 0), o)) > 60000); // Leaks out
        o.closeGap = 2; // Closes two pixels of the three
        QVERIFY(count(selops::wandAt(doc, QPointF(0, 0), o)) > 60000);
        o.closeGap = 4;
        const SelectionMask m = selops::wandAt(doc, QPointF(0, 0), o);
        QVERIFY2(count(m) >= 8400 && count(m) <= 8400 + 12, qPrintable(QString::number(count(m))));
        QVERIFY(m.bounds().right() <= 70.0 + 2.0);
        QCOMPARE(v(m, -60, 0), 255);
        QCOMPARE(v(m, 100, 0), 0);
    }

    void wandReadsReferenceLayersWhileDrawingOnAnEmptyLayer()
    {
        Document doc;
        smallCamera(doc);
        Layer *ring = ringLayer(doc);
        ring->reference = true;
        Layer *paint = doc.addLayer(LayerType::Drawing);
        doc.setCurrentLayer(paint->uid); // Empty: no drawing at all
        QVERIFY(paint->drawingAt(0) == nullptr);
        selops::WandOptions o = exact();
        o.refer = selops::Refer::Reference;
        const SelectionMask m = selops::wandAt(doc, QPointF(0, 0), o);
        QCOMPARE(m.bounds(), QRectF(-70, -30, 140, 60));
        QCOMPARE(count(m), 140 * 60);
        // Referring to the editing layer sees nothing to stop at.
        o.refer = selops::Refer::Editing;
        const SelectionMask all = selops::wandAt(doc, QPointF(0, 0), o);
        QCOMPARE(all.bounds(), selops::workArea(doc.scene()));
        // All visible layers sees the ring too (the empty layer adds nothing).
        o.refer = selops::Refer::AllVisible;
        QCOMPARE(count(selops::wandAt(doc, QPointF(0, 0), o)), 140 * 60);
        // Not a reference layer any more: Reference sees nothing.
        ring->reference = false;
        o.refer = selops::Refer::Reference;
        QCOMPARE(selops::wandAt(doc, QPointF(0, 0), o).bounds(), selops::workArea(doc.scene()));
        // Draft layers are not read by "all visible layers".
        ring->draft = true;
        o.refer = selops::Refer::AllVisible;
        QCOMPARE(selops::wandAt(doc, QPointF(0, 0), o).bounds(), selops::workArea(doc.scene()));
    }

    void wandModifiersAddSubtractIntersect()
    {
        QCOMPARE(selops::opFromModifiers({}), Op::Replace);
        QCOMPARE(selops::opFromModifiers(Qt::ShiftModifier), Op::Add);
        QCOMPARE(selops::opFromModifiers(Qt::AltModifier), Op::Subtract);
        QCOMPARE(selops::opFromModifiers(Qt::ShiftModifier | Qt::AltModifier), Op::Intersect);

        Document doc;
        smallCamera(doc);
        // Ring with a wall down the middle: two 65 x 60 rooms.
        ringLayer(doc, [](QPainter &p) { p.fillRect(75, 10, 10, 60, Qt::black); });
        selops::WandOptions &o = MagicWandTool::options();
        const selops::WandOptions saved = o;
        auto restore = qScopeGuard([&] { o = saved; });
        o = exact();
        MagicWandTool tool;
        tool.setContext(&doc, nullptr, nullptr);
        auto click = [&](double x, Qt::KeyboardModifiers mods) {
            ToolEvent e;
            e.stagePos = QPointF(x, 0);
            e.modifiers = mods;
            tool.press(e);
        };
        const int base = doc.undoStack()->index();
        click(-40, {});
        QCOMPARE(count(doc.selection()), 3900);
        click(40, Qt::ShiftModifier);
        QCOMPARE(count(doc.selection()), 7800);
        click(-40, Qt::AltModifier);
        QCOMPARE(count(doc.selection()), 3900);
        QCOMPARE(v(doc.selection(), 40, 0), 255);
        click(40, Qt::ShiftModifier | Qt::AltModifier);
        QCOMPARE(count(doc.selection()), 3900); // Right room ∩ right room
        click(-40, Qt::ShiftModifier | Qt::AltModifier);
        QVERIFY(!doc.hasSelection()); // Right room ∩ left room
        QCOMPARE(doc.undoStack()->index(), base + 5); // One step per click
        click(-40, {});
        click(40, {}); // Replace again
        QCOMPARE(v(doc.selection(), -40, 0), 0);
        QCOMPARE(v(doc.selection(), 40, 0), 255);
    }

    void wandToolIsRegisteredWithSyncedOptions()
    {
        MagicWandTool tool;
        QCOMPARE(tool.id(), QStringLiteral("magicwand"));
        QCOMPARE(tool.category(), Tool::Category::Selection);
        selops::WandOptions &o = MagicWandTool::options();
        const selops::WandOptions saved = o;
        auto restore = qScopeGuard([&] { o = saved; });
        QSignalSpy spy(&tool, &Tool::optionsChanged);
        tool.setTolerance(99);
        tool.setCloseGap(7);
        tool.setRefer(selops::Refer::Reference);
        QCOMPARE(o.tolerance, 99);
        QVERIFY(spy.wait(1000)); // Coalesced notification
        QCOMPARE(spy.count(), 1);
        std::unique_ptr<QWidget> panel(tool.createOptionsWidget(nullptr));
        std::unique_ptr<QWidget> bar(tool.createOptionsBar(nullptr));
        QVERIFY(panel && bar);
        QVERIFY(panel->findChildren<QWidget *>().size() > 5);
    }

    // ---- selection from layer ---------------------------------------------
    void selectionFromLayerAndVariants()
    {
        Document doc;
        smallCamera(doc);
        Layer *a = bitmapLayer(doc, QRect(-50, -25, 50, 50), Qt::red);
        Layer *b = bitmapLayer(doc, QRect(-10, -25, 50, 50), Qt::blue);
        QVERIFY(selops::selectFromLayer(doc, a->uid, Op::Replace));
        QCOMPARE(doc.selection().bounds(), QRectF(-50, -25, 50, 50));
        QCOMPARE(count(doc.selection()), 2500);
        QVERIFY(selops::selectFromLayer(doc, b->uid, Op::Add));
        QCOMPARE(count(doc.selection()), 4500);
        QVERIFY(selops::selectFromLayer(doc, a->uid, Op::Replace));
        QVERIFY(selops::selectFromLayer(doc, b->uid, Op::Subtract));
        QCOMPARE(count(doc.selection()), 2000);
        QVERIFY(selops::selectFromLayer(doc, a->uid, Op::Replace));
        QVERIFY(selops::selectFromLayer(doc, b->uid, Op::Intersect));
        QCOMPARE(doc.selection().bounds(), QRectF(-10, -25, 10, 50));
        // A layer showing nothing at this frame replaces the selection by nothing.
        Layer *empty = doc.addLayer(LayerType::Drawing);
        QVERIFY(selops::selectFromLayer(doc, empty->uid, Op::Replace));
        QVERIFY(!doc.hasSelection());
        QVERIFY(!selops::selectFromLayer(doc, empty->uid, Op::Add));
    }

    void selectionFromLayerFollowsTheFrameAndTheLayerMask()
    {
        Document doc;
        smallCamera(doc);
        Layer *a = bitmapLayer(doc, QRect(-50, -25, 100, 50), Qt::red);
        LayerMask m;
        m.outsideVisible = false; // Hide all ...
        m.art.bitmap.image = QImage(20, 50, QImage::Format_ARGB32_Premultiplied);
        m.art.bitmap.image.fill(Qt::white); // ... except this strip
        m.art.bitmap.origin = QPointF(-50, -25);
        a->mask = m;
        QVERIFY(selops::selectFromLayer(doc, a->uid, Op::Replace));
        QCOMPARE(doc.selection().bounds(), QRectF(-50, -25, 20, 50));
        // Moving the layer on frame 3 moves its selection.
        doc.setChannelValue(a->uid, Channel::PosX, 3, 30);
        doc.setCurrentFrame(3);
        QVERIFY(selops::selectFromLayer(doc, a->uid, Op::Replace));
        QVERIFY(doc.selection().bounds().left() > -50);
    }

    // ---- mask from selection ----------------------------------------------
    void maskFromSelectionIsOneStepAndLinked()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = bitmapLayer(doc, QRect(-100, -50, 200, 100), Qt::red);
        QPainterPath rect;
        rect.addRect(QRectF(-20, -10, 40, 20));
        doc.setSelection(SelectionMask::fromPath(rect, false), QStringLiteral("S"));
        const int base = doc.undoStack()->index();
        QVERIFY(selops::maskFromSelection(doc));
        QCOMPARE(doc.undoStack()->index(), base + 1);
        QVERIFY(l->mask && !l->mask->outsideVisible && l->mask->linked);
        QImage img = frame(doc);
        QCOMPARE(at(img, 0, 0), QColor(Qt::red));
        QCOMPARE(at(img, -20, -10), QColor(Qt::red));
        QCOMPARE(at(img, 19, 9), QColor(Qt::red));
        QCOMPARE(at(img, 20, 0).alpha(), 0);
        QCOMPARE(at(img, 0, 10).alpha(), 0);
        QCOMPARE(at(img, -21, 0).alpha(), 0);
        doc.undoStack()->undo();
        QVERIFY(!l->mask);
        QCOMPARE(at(frame(doc), 50, 0), QColor(Qt::red));
        doc.undoStack()->redo();
        QVERIFY(l->mask);
    }

    void maskFromSelectionMapsThroughTheLayerTransformAndReplacesAMask()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = bitmapLayer(doc, QRect(-100, -50, 200, 100), Qt::red);
        doc.setChannelValue(l->uid, Channel::PosX, 0, 30); // Art shifted right by 30
        // An existing reveal-all mask with a mark.
        LayerMask old;
        old.outsideVisible = true;
        l->mask = old;
        QPainterPath rect;
        rect.addRect(QRectF(0, -10, 40, 20)); // Stage coordinates
        doc.setSelection(SelectionMask::fromPath(rect, false), QStringLiteral("S"));
        const int base = doc.undoStack()->index();
        QVERIFY(selops::maskFromSelection(doc));
        QCOMPARE(doc.undoStack()->index(), base + 1);
        QVERIFY(!l->mask->outsideVisible);
        const QImage img = frame(doc);
        QCOMPARE(at(img, 20, 0), QColor(Qt::red));
        QCOMPARE(at(img, 0, 0), QColor(Qt::red));
        QCOMPARE(at(img, 39, 9), QColor(Qt::red));
        QCOMPARE(at(img, -1, 0).alpha(), 0);
        QCOMPARE(at(img, 40, 0).alpha(), 0);
        QCOMPARE(at(img, 90, 0).alpha(), 0);
        doc.undoStack()->undo(); // Back to the old mask, in one step
        QVERIFY(l->mask && l->mask->outsideVisible);
    }

    // ---- edits respect the selection -------------------------------------
    void brushStrokeStaysInsideTheSelection()
    {
        Document doc;
        smallCamera(doc);
        bitmapLayer(doc, QRect(-100, -50, 200, 100), Qt::transparent);
        QPainterPath rect;
        rect.addRect(QRectF(-10, -10, 20, 20));
        const SelectionMask hard = SelectionMask::fromPath(rect, false);
        // Soft: feathered edges.
        for (const bool soft : { false, true }) {
            doc.setSelection(soft ? hard.feathered(4) : hard, QStringLiteral("S"));
            DrawingEdit edit(&doc);
            QVERIFY(edit.begin());
            BitmapCanvas &canvas = edit.art().bitmap;
            canvas.image.fill(Qt::transparent);
            BrushPreset pen = BrushPreset::defaultPen();
            pen.size = 8;
            RasterBrushStroke stroke(pen, Qt::blue, 1.0);
            auto clip = edit.selectionClip();
            QVERIFY(clip);
            stroke.setClip(clip);
            edit.setSelectionClippedLive(true);
            PenSample s;
            s.pos = QPointF(-40, 0);
            s.pressure = 1.0;
            stroke.begin(canvas, s);
            for (int x = -35; x <= 40; x += 5) {
                s.pos = QPointF(x, 0);
                s.timeMs += 8;
                stroke.add(s);
            }
            stroke.end();
            edit.commit(QStringLiteral("Stroke"));
            const QImage img = frame(doc);
            auto alpha = [&](int x) { return at(img, x, 0).alpha(); };
            if (!soft) {
                for (int x = -40; x < -10; ++x)
                    QCOMPARE(alpha(x), 0);
                for (int x = 10; x < 40; ++x)
                    QCOMPARE(alpha(x), 0);
                QCOMPARE(alpha(0), 255);
                QCOMPARE(alpha(-10), 255);
                QCOMPARE(alpha(9), 255);
            } else {
                int partial = 0;
                for (int x = -20; x <= 20; ++x) {
                    const int sel = doc.selection().valueAt(QPointF(x + 0.5, 0.5));
                    // The stroke is opaque here, so alpha follows the selection.
                    QVERIFY2(std::abs(alpha(x) - sel) <= 3,
                        qPrintable(QStringLiteral("x=%1 alpha=%2 sel=%3").arg(x).arg(alpha(x)).arg(sel)));
                    partial += (sel > 5 && sel < 250) ? 1 : 0;
                }
                QVERIFY(partial >= 4);
            }
            doc.undoStack()->undo(); // The stroke
        }
    }

    void bitmapEditsAreClippedAtCommit()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = bitmapLayer(doc, QRect(-100, -50, 200, 100), Qt::transparent);
        // Something already there: a green square that the edit overpaints.
        {
            Drawing *d = l->drawingAt(0);
            QPainter p(&d->layer(ArtLayer::Colour).bitmap.image);
            p.fillRect(80, 30, 40, 40, Qt::green); // Stage (-20,-20)..(20,20)
        }
        QPainterPath rect;
        rect.addRect(QRectF(0, -50, 100, 100));
        const SelectionMask sel = SelectionMask::fromPath(rect, false).feathered(3);
        doc.setSelection(sel, QStringLiteral("S"));
        DrawingEdit edit(&doc);
        QVERIFY(edit.begin());
        BitmapCanvas &b = edit.art().bitmap;
        QVERIFY(b.ensureCovers(QRectF(-100, -50, 200, 100)));
        {
            QPainter p(&b.image); // A fill, a shape, a paste ...
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.fillRect(b.image.rect(), Qt::blue);
        }
        edit.commit(QStringLiteral("Fill"));
        const Drawing *d = l->drawingAt(0);
        const BitmapCanvas &after = d->layer(ArtLayer::Colour).bitmap;
        int soft = 0;
        for (int y = 0; y < after.image.height(); ++y)
            for (int x = 0; x < after.image.width(); ++x) {
                const QPointF st = after.toLocal(QPointF(x + 0.5, y + 0.5));
                const int sv = sel.valueAt(st);
                const bool wasGreen = std::abs(st.x()) < 20 && std::abs(st.y()) < 20;
                const QRgb px = after.image.pixel(x, y);
                // before + (blue - before) * coverage, before = green or clear
                const int beforeG = wasGreen ? 255 : 0, beforeA = wasGreen ? 255 : 0;
                const int expectA = beforeA + (255 - beforeA) * sv / 255;
                QVERIFY2(std::abs(qAlpha(px) - expectA) <= 1, qPrintable(QStringLiteral("(%1,%2)").arg(st.x()).arg(st.y())));
                const int expectG = beforeG + (0 - beforeG) * sv / 255;
                QVERIFY(std::abs(qGreen(px) - expectG) <= 1);
                soft += (sv > 0 && sv < 255) ? 1 : 0;
            }
        QVERIFY(soft > 100);
        // One undo step restores the green square only.
        doc.undoStack()->undo();
        const QImage img = frame(doc);
        QCOMPARE(at(img, 0, 0), QColor(Qt::green));
        QCOMPARE(at(img, 50, 0).alpha(), 0);
    }

    void selectionClipsMaskEditing()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = bitmapLayer(doc, QRect(-100, -50, 200, 100), Qt::red);
        LayerMask m;
        m.outsideVisible = false; // Hide all
        l->mask = m;
        doc.setEditingMask(true);
        QPainterPath rect;
        rect.addRect(QRectF(-30, -20, 60, 40));
        doc.setSelection(SelectionMask::fromPath(rect, false), QStringLiteral("S"));
        DrawingEdit edit(&doc);
        QVERIFY(edit.begin());
        QVERIFY(edit.isMaskEdit());
        BitmapCanvas &b = edit.art().bitmap;
        QVERIFY(b.ensureCovers(QRectF(-100, -50, 200, 100)));
        {
            QPainter p(&b.image);
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.fillRect(b.image.rect(), Qt::white); // Reveal everything
        }
        edit.commit(QStringLiteral("Mask"));
        QCOMPARE(l->mask->coverageAt(QPointF(0, 0)), 1.0);
        QCOMPARE(l->mask->coverageAt(QPointF(29, 19)), 1.0);
        QCOMPARE(l->mask->coverageAt(QPointF(31, 0)), 0.0);
        QCOMPARE(l->mask->coverageAt(QPointF(0, -21)), 0.0);
        QCOMPARE(l->mask->coverageAt(QPointF(-90, 40)), 0.0);
    }

    void vectorEditsIgnoreTheSelection()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = bitmapLayer(doc, QRect(-100, -50, 200, 100), Qt::transparent);
        wptest::useVectorArt(doc);
        QPainterPath rect;
        rect.addRect(QRectF(-5, -5, 10, 10));
        doc.setSelection(SelectionMask::fromPath(rect, false), QStringLiteral("S"));
        DrawingEdit edit(&doc);
        QVERIFY(edit.begin());
        QVERIFY(!edit.selectionClip()); // Nothing to clip: vector art
        VectorStroke st;
        st.points << StrokePoint() << StrokePoint();
        st.points[1].pos = QPointF(80, 40); // Far outside the selection
        edit.art().strokes.push_back(st);
        edit.commit(QStringLiteral("Stroke"));
        QCOMPARE(int(l->drawingAt(0)->layer(ArtLayer::Colour).strokes.size()), 1);
        QCOMPARE(l->drawingAt(0)->layer(ArtLayer::Colour).strokes[0].points[1].pos, QPointF(80, 40));
    }

    // ---- review fixes ----------------------------------------------------
    void selectAllAndInvertCoverTheWholeStage()
    {
        Document doc;
        smallCamera(doc);
        QVERIFY(selops::selectAll(doc));
        QCOMPARE(v(doc.selection(), 0, 0), 255);
        QCOMPARE(v(doc.selection(), 5000, -4000), 255); // Far off camera
        QVERIFY(selops::invertSelection(doc)); // Everything -> nothing, still a mask
        QCOMPARE(v(doc.selection(), 0, 0), 0);
        QCOMPARE(v(doc.selection(), 5000, -4000), 0);
        QVERIFY(selops::invertSelection(doc));
        QCOMPARE(v(doc.selection(), 5000, -4000), 255);
        // Invert of a small selection selects the rest of the stage.
        doc.setSelection(rectMask(0, 0, 10, 10), QStringLiteral("S"));
        QVERIFY(selops::invertSelection(doc));
        QCOMPARE(v(doc.selection(), 5, 5), 0);
        QCOMPARE(v(doc.selection(), 3000, 3000), 255);
        QVERIFY(selops::invertSelection(doc)); // Back to the finite square
        QCOMPARE(v(doc.selection(), 3000, 3000), 0);
        QCOMPARE(doc.selection().bounds(), QRectF(0, 0, 10, 10));
        // Combining keeps the outside meaning.
        doc.setSelection(SelectionMask().invertedAll(QRectF(-10, -10, 20, 20)), QStringLiteral("A"));
        const SelectionMask sub = doc.selection().combine(rectMask(0, 0, 4, 4), Op::Subtract);
        QCOMPARE(v(sub, 1, 1), 0);
        QCOMPARE(v(sub, 6, 6), 255);
        QCOMPARE(v(sub, 400, 400), 255);
        const SelectionMask inter = doc.selection().combine(rectMask(0, 0, 4, 4), Op::Intersect);
        QCOMPARE(v(inter, 1, 1), 255);
        QCOMPARE(v(inter, 400, 400), 0);
    }

    void paintingOffCameraAfterSelectAllIsKept()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = bitmapLayer(doc, QRect(-300, -200, 600, 400), Qt::transparent);
        QVERIFY(selops::selectAll(doc));
        DrawingEdit edit(&doc);
        QVERIFY(edit.begin());
        BitmapCanvas &b = edit.art().bitmap;
        {
            QPainter p(&b.image);
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.fillRect(b.image.rect(), Qt::blue);
        }
        edit.commit(QStringLiteral("Fill"));
        const BitmapCanvas &after = l->drawingAt(0)->layer(ArtLayer::Colour).bitmap;
        QCOMPARE(after.image.pixelColor(10, 10), QColor(Qt::blue)); // Far off camera
        QCOMPARE(after.image.pixelColor(after.image.width() - 10, after.image.height() - 10),
            QColor(Qt::blue));
        // Invert twice, then a selection of the inside only clips again.
        QPainterPath rect;
        rect.addRect(QRectF(-20, -20, 40, 40));
        doc.setSelection(SelectionMask::fromPath(rect, false).invertedAll(QRectF(-200, -100, 400, 200)),
            QStringLiteral("I"));
        DrawingEdit e2(&doc);
        QVERIFY(e2.begin());
        {
            QPainter p(&e2.art().bitmap.image);
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.fillRect(e2.art().bitmap.image.rect(), Qt::red);
        }
        e2.commit(QStringLiteral("Fill"));
        const BitmapCanvas &a2 = l->drawingAt(0)->layer(ArtLayer::Colour).bitmap;
        auto px = [&](double x, double y) {
            const QPointF pp = a2.toPixel(QPointF(x, y));
            return a2.image.pixelColor(int(std::floor(pp.x())), int(std::floor(pp.y())));
        };
        QCOMPARE(px(0, 0), QColor(Qt::blue)); // Inside the hole: untouched
        QCOMPARE(px(100, 60), QColor(Qt::red));
        QCOMPARE(px(250, 150), QColor(Qt::red)); // Beyond the inverted image: outside flag
    }

    void maskFromSelectAllRevealsEverything()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = bitmapLayer(doc, QRect(-100, -50, 200, 100), Qt::red);
        QVERIFY(selops::selectAll(doc));
        QVERIFY(selops::maskFromSelection(doc));
        QVERIFY(l->mask && l->mask->outsideVisible);
        const QImage img = frame(doc);
        QCOMPARE(at(img, 0, 0), QColor(Qt::red));
        QCOMPARE(at(img, 90, 40), QColor(Qt::red));
    }

    void bigGrowShrinkFeatherAreFastAndExact()
    {
        QElapsedTimer t;
        t.start();
        const SelectionMask big = rectMask(0, 0, 1200, 800);
        const SelectionMask g = big.grown(300);
        QCOMPARE(g.bounds(), QRectF(-300, -300, 1800, 1400));
        QCOMPARE(v(g, -300, -300), 0); // Corner is round
        QCOMPARE(v(g, -213, -213), 0); // Pixel centre 300.5 from the corner
        QCOMPARE(v(g, -212, -212), 255); // 299.1
        QCOMPARE(v(g, -1, 400), 255);
        QCOMPARE(v(g, -300, 400), 255);
        const SelectionMask sh = big.shrunk(300);
        QCOMPARE(sh.bounds(), QRectF(300, 300, 600, 200));
        const SelectionMask f = big.feathered(150);
        QVERIFY(f.bounds().width() >= 1200 + 2 * 120);
        QCOMPARE(v(f, 600, 400), 255);
        QVERIFY(std::abs(v(f, 0, 400) - 128) <= 6); // The edge is half way
        QVERIFY(v(f, -100, 400) > 0 && v(f, -100, 400) < 60);
        QVERIFY2(t.elapsed() < 4000, qPrintable(QString::number(t.elapsed())));
    }

    void firstStrokeOutsideTheSelectionCreatesNoCell()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = doc.addLayer(LayerType::Drawing);
        doc.setCurrentLayer(l->uid);
        doc.setCurrentArtLayer(ArtLayer::Colour);
        QVERIFY(!l->drawingAt(0));
        const int steps = doc.undoStack()->count();
        QPainterPath rect;
        rect.addRect(QRectF(-80, -40, 20, 20));
        doc.setSelection(SelectionMask::fromPath(rect, false), QStringLiteral("S"));
        const int withSel = doc.undoStack()->count();
        DrawingEdit edit(&doc);
        QVERIFY(edit.begin());
        BitmapCanvas &b = edit.art().bitmap;
        QVERIFY(b.ensureCovers(QRectF(40, 10, 30, 30))); // Entirely outside
        {
            QPainter p(&b.image);
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.fillRect(b.image.rect(), Qt::blue);
        }
        edit.commit(QStringLiteral("Stroke"));
        QVERIFY(!l->drawingAt(0));
        QCOMPARE(doc.undoStack()->count(), withSel);
        QVERIFY(withSel > steps);
        // A stroke that reaches into the selection still makes the cell.
        DrawingEdit e2(&doc);
        QVERIFY(e2.begin());
        BitmapCanvas &b2 = e2.art().bitmap;
        QVERIFY(b2.ensureCovers(QRectF(-100, -50, 100, 60)));
        {
            QPainter p(&b2.image);
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.fillRect(b2.image.rect(), Qt::blue);
        }
        e2.commit(QStringLiteral("Stroke"));
        QVERIFY(l->drawingAt(0));
        const BitmapCanvas &a = l->drawingAt(0)->layer(ArtLayer::Colour).bitmap;
        int inside = 0, outside = 0;
        for (int y = 0; y < a.image.height(); ++y)
            for (int x = 0; x < a.image.width(); ++x) {
                const QPointF st = a.toLocal(QPointF(x + 0.5, y + 0.5));
                const bool in = QRectF(-80, -40, 20, 20).contains(st);
                if (qAlpha(a.image.pixel(x, y)))
                    (in ? inside : outside)++;
            }
        QCOMPARE(inside, 400);
        QCOMPARE(outside, 0);
    }

    void eraserHonoursTheSelectionOnEveryPath()
    {
        for (const int mode : { 0, 1 }) { // 0: engine, 1: "Current colour" filter path
            for (const bool allLayers : { false, true }) {
                Document doc;
                smallCamera(doc);
                Layer *l = bitmapLayer(doc, QRect(-100, -50, 200, 100), Qt::red);
                if (allLayers) { // Colour art too, so every art layer has pixels
                    Drawing d = *l->drawingAt(0);
                    BitmapCanvas &line = d.layer(ArtLayer::Line).bitmap;
                    line.image = QImage(QSize(200, 100), QImage::Format_ARGB32_Premultiplied);
                    line.image.fill(Qt::red);
                    line.origin = QPointF(-100, -50);
                    line.scale = 1.0;
                    doc.setDrawing(l->uid, d, QStringLiteral("setup"));
                }
                QPainterPath rect;
                rect.addRect(QRectF(0, -50, 100, 100)); // Right half only
                doc.setSelection(SelectionMask::fromPath(rect, false), QStringLiteral("S"));
                EraserTool tool;
                tool.setContext(&doc, nullptr, nullptr);
                tool.settings().size = 60;
                tool.settings().pressureSize = false;
                tool.settings().hardness = 1.0;
                tool.settings().eraseOnly = mode;
                tool.settings().tolerance = 255;
                tool.settings().allArtLayers = allLayers;
                auto ev = [](double x, double y) {
                    ToolEvent e;
                    e.stagePos = e.viewPos = QPointF(x, y);
                    return e;
                };
                tool.press(ev(-40, 0));
                for (int x = -30; x <= 40; x += 10)
                    tool.move(ev(x, 0));
                tool.release(ev(40, 0));
                const QString what = QStringLiteral("mode %1 all %2").arg(mode).arg(allLayers);
                const BitmapCanvas &c = l->drawingAt(0)->layer(ArtLayer::Colour).bitmap;
                auto alphaAt = [&](const BitmapCanvas &bc, double x, double y) {
                    const QPointF pp = bc.toPixel(QPointF(x, y));
                    return bc.image.pixelColor(int(std::floor(pp.x())), int(std::floor(pp.y()))).alpha();
                };
                QVERIFY2(alphaAt(c, -20, 0) == 255, qPrintable(what + " left of selection erased"));
                QVERIFY2(alphaAt(c, 10, 0) == 0, qPrintable(what + " inside selection not erased"));
                QVERIFY2(alphaAt(c, 80, 40) == 255, qPrintable(what + " far inside intact"));
                if (allLayers) {
                    const BitmapCanvas &ln = l->drawingAt(0)->layer(ArtLayer::Line).bitmap;
                    QVERIFY2(alphaAt(ln, -20, 0) == 255, qPrintable(what + " line left erased"));
                    QVERIFY2(alphaAt(ln, 10, 0) == 0, qPrintable(what + " line inside intact"));
                }
            }
        }
    }

    // ---- canvas ----------------------------------------------------------
    void marchingAntsAreDrawnAndCachesStayExact()
    {
        CanvasView::setCacheVerification(true);
        auto off = qScopeGuard([] { CanvasView::setCacheVerification(false); });
        const int before = CanvasView::cacheMismatches();
        Document doc;
        smallCamera(doc);
        bitmapLayer(doc, QRect(-100, -50, 200, 100), Qt::white);
        CanvasView canvas(&doc);
        canvas.resize(400, 300);
        const QImage plain = canvas.grab().toImage();
        QPainterPath rect;
        rect.addRect(QRectF(-40, -20, 80, 40));
        doc.setSelection(SelectionMask::fromPath(rect, false), QStringLiteral("S"));
        const QImage ants = canvas.grab().toImage();
        const QPointF a = canvas.stageToView().map(QPointF(-40, -20));
        const QPointF b = canvas.stageToView().map(QPointF(40, -20));
        int changed = 0;
        for (int x = int(a.x()); x < int(b.x()); ++x)
            for (int y = int(a.y()) - 1; y <= int(a.y()) + 1; ++y)
                changed += plain.pixel(x, y) != ants.pixel(x, y) ? 1 : 0;
        QVERIFY2(changed > 40, qPrintable(QString::number(changed)));
        // Away from the outline nothing changed.
        const QPointF mid = canvas.stageToView().map(QPointF(0, 0));
        QCOMPARE(plain.pixel(mid.toPoint()), ants.pixel(mid.toPoint()));
        doc.clearSelection();
        QCOMPARE(canvas.grab().toImage(), plain);
        QCOMPARE(CanvasView::cacheMismatches(), before);
    }
};

QTEST_MAIN(TestSelection)
#include "tst_selection.moc"
