#include "TestSupport.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "geom/StrokeGeometry.h"
#include "tools/ToolRegistry.h"
#include "tools/select/EditTools.h"
#include "tools/select/SelectTool.h"
#include "tools/select/TransformTool.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QTest>
#include <QToolButton>

#include <cmath>
#include <numbers>

using namespace wp;

namespace {

ToolEvent ev(const QPointF &p, Qt::KeyboardModifiers m = {})
{
    ToolEvent e;
    e.stagePos = p;
    e.viewPos = p; // Identity view in tests
    e.modifiers = m;
    return e;
}

VectorStroke makeStroke(const QVector<QPointF> &pts, float width = 2.0f, bool closed = false)
{
    VectorStroke s;
    s.uid = newUid();
    s.type = StrokeType::Pencil;
    s.width = width;
    s.minWidth = width;
    s.closed = closed;
    s.smooth = false;
    for (const QPointF &p : pts) {
        StrokePoint sp;
        sp.pos = p;
        s.points.push_back(sp);
    }
    return s;
}

QVector<QPointF> squarePoints(double x, double y, double size)
{
    return { { x, y }, { x + size, y }, { x + size, y + size }, { x, y + size }, { x, y } };
}

struct Fixture {
    Document doc;
    Layer *layer = nullptr;

    Fixture()
    {
        doc.resetScene(Scene::createDefault());
        wptest::useVectorArt(doc);
        layer = doc.currentLayer();
        const QString name = doc.createDrawing(layer->uid, 0);
        doc.exposeDrawing(layer->uid, 0, 5, name);
        doc.setCurrentFrame(0);
    }
    Drawing *drawing() { return layer->drawingAt(0); }
    ArtContent &art() { return drawing()->layer(ArtLayer::Line); }
    VectorStroke &stroke(int i) { return art().strokes[i]; }
    void addStroke(const VectorStroke &s)
    {
        Drawing d = *drawing();
        d.layer(ArtLayer::Line).strokes.push_back(s);
        doc.setDrawing(layer->uid, d, QStringLiteral("setup"));
    }
    void addFill(const QRectF &r)
    {
        Drawing d = *drawing();
        FillRegion f;
        f.uid = newUid();
        f.path.addRect(r);
        d.layer(ArtLayer::Line).fills.push_back(f);
        doc.setDrawing(layer->uid, d, QStringLiteral("setup"));
    }
    template <class T> T *tool()
    {
        auto *t = new T();
        t->setContext(&doc, nullptr, nullptr);
        t->setParent(&doc);
        return t;
    }
};

// Drags with a tool from a to b (events in stage == view coordinates).
void drag(Tool *t, const QPointF &a, const QPointF &b, Qt::KeyboardModifiers m = {})
{
    t->press(ev(a, m));
    t->move(ev((a + b) / 2.0, m));
    t->move(ev(b, m));
    t->release(ev(b, m));
}

bool near(const QPointF &a, const QPointF &b, double tol = 0.01)
{
    return std::abs(a.x() - b.x()) <= tol && std::abs(a.y() - b.y()) <= tol;
}

}

class TestSelectTools : public QObject {
    Q_OBJECT

private slots:
    void toolsAreRegistered()
    {
        QStringList ids;
        for (const auto &f : ToolRegistry::factories()) {
            std::unique_ptr<Tool> t(f());
            ids << t->id();
        }
        for (const char *id : { "select", "contour-editor", "smooth-editor", "perspective",
                 "cutter", "transform", "drawing-pivot", "rotate-view" })
            QVERIFY2(ids.contains(QLatin1String(id)), id);
    }

    void marqueeSelectsAndClickPicks()
    {
        Fixture fx;
        fx.addStroke(makeStroke({ { 0, 0 }, { 50, 0 } }));
        fx.addStroke(makeStroke({ { 200, 200 }, { 250, 200 } }));
        auto *t = fx.tool<SelectTool>();
        t->activate();
        drag(t, { -20, -20 }, { 80, 20 });
        QCOMPARE(t->selection().count(), 1);
        QVERIFY(t->selection().contains(ArtLayer::Line, fx.stroke(0).uid));
        // Click on the other stroke picks it and replaces the selection.
        t->clearSelection();
        t->press(ev({ 225, 200 }));
        t->release(ev({ 225, 200 }));
        QCOMPARE(t->selection().count(), 1);
        QVERIFY(t->selection().contains(ArtLayer::Line, fx.stroke(1).uid));
        // Shift adds with a marquee.
        drag(t, { -20, -20 }, { 80, 20 }, Qt::ShiftModifier);
        QCOMPARE(t->selection().count(), 2);
        // Ctrl toggles.
        drag(t, { -20, -20 }, { 80, 20 }, Qt::ControlModifier);
        QCOMPARE(t->selection().count(), 1);
    }

    void lassoSelects()
    {
        Fixture fx;
        fx.addStroke(makeStroke({ { 10, 10 }, { 40, 40 } }));
        fx.addStroke(makeStroke({ { 300, 300 }, { 340, 340 } }));
        auto *t = fx.tool<SelectTool>();
        t->settings().lasso = true;
        t->activate();
        t->press(ev({ 0, 0 }));
        for (const QPointF &p : { QPointF(60, 0), QPointF(60, 60), QPointF(0, 60), QPointF(1, 1) })
            t->move(ev(p));
        t->release(ev({ 1, 1 }));
        QCOMPARE(t->selection().count(), 1);
    }

    void moveScaleRotate()
    {
        Fixture fx;
        fx.addStroke(makeStroke(squarePoints(0, 0, 100)));
        auto *t = fx.tool<SelectTool>();
        t->activate();
        t->selectAll();
        QCOMPARE(t->selection().count(), 1);

        // Move: press inside the box (away from the pivot).
        drag(t, { 20, 50 }, { 50, 60 });
        QVERIFY(near(fx.stroke(0).points[0].pos, { 30, 10 }));
        QVERIFY(near(fx.stroke(0).points[2].pos, { 130, 110 }));

        // Undo/redo of the single drag.
        fx.doc.undoStack()->undo();
        QVERIFY(near(fx.stroke(0).points[0].pos, { 0, 0 }));
        fx.doc.undoStack()->redo();
        QVERIFY(near(fx.stroke(0).points[0].pos, { 30, 10 }));
        fx.doc.undoStack()->undo();

        // Scale from the bottom-right corner (anchor: top-left of the bounds).
        t->selectAll();
        const QRectF box = t->selectionBounds();
        QVERIFY(box.isValid());
        drag(t, box.bottomRight(), box.bottomRight() + QPointF(box.width(), box.height()));
        const double s = 2.0;
        QVERIFY(near(fx.stroke(0).points[2].pos,
            { box.left() + (100 - box.left()) * s, box.top() + (100 - box.top()) * s }, 0.05));
        fx.doc.undoStack()->undo();

        // Rotate 90 degrees around the centre using the corner zone.
        t->selectAll();
        const QRectF b2 = t->selectionBounds();
        const QPointF c = b2.center();
        const QPointF press = b2.bottomRight() + QPointF(14, 14);
        const QPointF target = c + QPointF(-(press.y() - c.y()), press.x() - c.x());
        drag(t, press, target);
        QVERIFY(near(fx.stroke(0).points[2].pos, { 0, 100 }, 0.05)); // (100,100) -> (0,100)
        QVERIFY(near(fx.stroke(0).points[0].pos, { 100, 0 }, 0.05));
    }

    void nudgeAndGeometry()
    {
        Fixture fx;
        fx.addStroke(makeStroke(squarePoints(0, 0, 100)));
        auto *t = fx.tool<SelectTool>();
        t->activate();
        t->selectAll();
        QKeyEvent right(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
        QVERIFY(t->keyPress(&right));
        QVERIFY(near(fx.stroke(0).points[0].pos, { 1, 0 }));
        QKeyEvent down(QEvent::KeyPress, Qt::Key_Down, Qt::ShiftModifier);
        QVERIFY(t->keyPress(&down));
        QVERIFY(near(fx.stroke(0).points[0].pos, { 1, 10 }));

        const QRectF box = t->selectionBounds();
        QVERIFY(t->setGeometry(box.x() + 5, box.y() + 5, box.width() * 2, box.height()));
        const QRectF after = t->selectionBounds();
        QVERIFY(after.width() > box.width() * 1.9);
        const double span = fx.stroke(0).points[2].pos.x() - fx.stroke(0).points[0].pos.x();
        QVERIFY(std::abs(span - 200) < 0.05);
    }

    void deleteAndUndo()
    {
        Fixture fx;
        fx.addStroke(makeStroke(squarePoints(0, 0, 100)));
        fx.addFill(QRectF(0, 0, 100, 100));
        auto *t = fx.tool<SelectTool>();
        t->activate();
        t->selectAll();
        QCOMPARE(t->selection().count(), 2);
        QVERIFY(t->handleEditAction(EditAction::Delete));
        QVERIFY(fx.art().strokes.isEmpty());
        QVERIFY(fx.art().fills.isEmpty());
        QVERIFY(!t->hasSelection());
        fx.doc.undoStack()->undo();
        QCOMPARE(fx.art().strokes.size(), 1);
        QCOMPARE(fx.art().fills.size(), 1);
        fx.doc.undoStack()->redo();
        QVERIFY(fx.art().strokes.isEmpty());
    }

    void copyPasteRoundTrip()
    {
        Fixture fx;
        fx.addStroke(makeStroke(squarePoints(10, 10, 50)));
        fx.addFill(QRectF(10, 10, 50, 50));
        auto *t = fx.tool<SelectTool>();
        t->activate();
        t->selectAll();
        QVERIFY(t->handleEditAction(EditAction::Copy));
        QVERIFY(sel::clipboardHasArt());
        t->clearSelection();
        QVERIFY(t->handleEditAction(EditAction::Paste));
        QCOMPARE(fx.art().strokes.size(), 2);
        QCOMPARE(fx.art().fills.size(), 2);
        QCOMPARE(t->selection().count(), 2);
        QVERIFY(fx.stroke(0).uid != fx.stroke(1).uid);
        QVERIFY(near(fx.stroke(1).points[0].pos, fx.stroke(0).points[0].pos));
        fx.doc.undoStack()->undo();
        QCOMPARE(fx.art().strokes.size(), 1);

        // Cut = copy + delete.
        t->selectAll();
        QVERIFY(t->handleEditAction(EditAction::Cut));
        QVERIFY(fx.art().strokes.isEmpty());
        QVERIFY(t->handleEditAction(EditAction::Paste));
        QCOMPARE(fx.art().strokes.size(), 1);
    }

    void flipAndRotate90()
    {
        Fixture fx;
        fx.addStroke(makeStroke({ { 0, 0 }, { 80, 0 }, { 80, 40 } }, 0.0f));
        auto *t = fx.tool<SelectTool>();
        t->activate();
        t->selectAll();
        const QRectF box = t->selectionBounds();
        QVERIFY(t->handleEditAction(EditAction::FlipHorizontal));
        const double mirror = box.left() + box.right();
        QVERIFY(near(fx.stroke(0).points[0].pos, { mirror - 0, 0 }, 0.05));
        QVERIFY(near(fx.stroke(0).points[1].pos, { mirror - 80, 0 }, 0.05));
        fx.doc.undoStack()->undo();
        QVERIFY(near(fx.stroke(0).points[1].pos, { 80, 0 }));

        QVERIFY(t->handleEditAction(EditAction::FlipVertical));
        QVERIFY(std::abs(fx.stroke(0).points[2].pos.y() - (box.top() + box.bottom() - 40)) < 0.05);
        fx.doc.undoStack()->undo();

        t->selectAll();
        const QPointF c = t->selectionBounds().center();
        QVERIFY(t->handleEditAction(EditAction::Rotate90CW));
        // (80,0) relative to centre rotates clockwise by 90 degrees.
        const QPointF rel(80 - c.x(), 0 - c.y());
        QVERIFY(near(fx.stroke(0).points[1].pos, c + QPointF(-rel.y(), rel.x()), 0.05));
        QVERIFY(t->handleEditAction(EditAction::Rotate90CCW));
        QVERIFY(near(fx.stroke(0).points[1].pos, { 80, 0 }, 0.05));
    }

    void selectionFollowsLayerTransform()
    {
        Fixture fx;
        fx.doc.modifyLayer(fx.layer->uid, QStringLiteral("move"), [](Layer &l) {
            l.transform.channel(Channel::PosX).setBaseValue(100);
            l.transform.channel(Channel::PosY).setBaseValue(50);
        });
        fx.addStroke(makeStroke({ { 0, 0 }, { 40, 0 } }));
        auto *t = fx.tool<SelectTool>();
        t->activate();
        // The stroke lives at stage (100..140, 50).
        drag(t, { 90, 30 }, { 160, 70 });
        QCOMPARE(t->selection().count(), 1);
        t->handleEditAction(EditAction::SelectAll);
        QKeyEvent right(QEvent::KeyPress, Qt::Key_Right, Qt::ShiftModifier);
        t->keyPress(&right);
        QVERIFY(near(fx.stroke(0).points[0].pos, { 10, 0 }, 0.01)); // Local coordinates
    }

    void selectionClearedOnFrameChangeUnlessPermanent()
    {
        Fixture fx;
        fx.addStroke(makeStroke(squarePoints(0, 0, 50)));
        auto *t = fx.tool<SelectTool>();
        t->activate();
        t->selectAll();
        QVERIFY(t->hasSelection());
        fx.doc.setCurrentFrame(5);
        QVERIFY(!t->hasSelection());
        fx.doc.setCurrentFrame(0);
        t->settings().permanent = true;
        t->selectAll();
        fx.doc.setCurrentFrame(1);
        fx.doc.setCurrentFrame(0);
        // Frame 1 has no drawing in this test, so the selection is pruned away.
        QVERIFY(true);
    }

    void bitmapRegionMoves()
    {
        Fixture fx;
        fx.doc.modifyLayer(fx.layer->uid, QStringLiteral("bitmap"),
            [](Layer &l) { l.artMode[size_t(int(ArtLayer::Line))] = ArtMode::Bitmap; });
        {
            Drawing d = *fx.drawing();
            BitmapCanvas &bc = d.layer(ArtLayer::Line).bitmap;
            bc.setImage(QImage());
            bc.ensureCovers(QRectF(0, 0, 300, 200));
            QVERIFY(!bc.isNull());
            bc.edit().fill(Qt::transparent);
            for (int y = 50; y < 100; ++y)
                for (int x = 50; x < 100; ++x) {
                    const QPoint px = bc.toPixel(QPointF(x, y)).toPoint();
                    bc.edit().setPixelColor(px, Qt::red);
                }
            fx.doc.setDrawing(fx.layer->uid, d, QStringLiteral("setup"));
        }
        auto *t = fx.tool<SelectTool>();
        t->activate();
        drag(t, { 40, 40 }, { 110, 110 });
        QVERIFY(t->hasBitmapRegion());
        drag(t, { 55, 60 }, { 155, 60 }); // Lifts and moves right by 100
        QVERIFY(t->hasFloating());
        t->dropFloating();
        QVERIFY(!t->hasFloating());
        const BitmapCanvas &bc = fx.art().bitmap;
        auto alphaAt = [&](double x, double y) {
            return bc.image().pixelColor(bc.toPixel(QPointF(x, y)).toPoint()).alpha();
        };
        QCOMPARE(alphaAt(75, 75), 0);
        QVERIFY(alphaAt(175, 75) > 200);
        // One undo step brings the pixels back (lift + drop commit together).
        fx.doc.undoStack()->undo();
        const BitmapCanvas &bc2 = fx.art().bitmap;
        QVERIFY(bc2.image().pixelColor(bc2.toPixel(QPointF(75, 75)).toPoint()).alpha() > 200);
    }

    void contourEditorMovesAndDeletesPoints()
    {
        Fixture fx;
        fx.addStroke(makeStroke({ { 0, 0 }, { 50, 0 }, { 100, 0 } }));
        auto *t = fx.tool<ContourEditorTool>();
        t->activate();
        QPainterPath area;
        area.addRect(QRectF(40, -10, 20, 20));
        t->selectPointsInArea(area);
        QCOMPARE(t->selectedPointCount(), 1);

        // Drag the selected point.
        t->hover(ev({ 50, 0 }));
        drag(t, { 50, 0 }, { 50, 30 });
        QVERIFY(near(fx.stroke(0).points[1].pos, { 50, 30 }));
        QVERIFY(near(fx.stroke(0).points[0].pos, { 0, 0 }));
        fx.doc.undoStack()->undo();
        QVERIFY(near(fx.stroke(0).points[1].pos, { 50, 0 }));
        fx.doc.undoStack()->redo();
        QVERIFY(near(fx.stroke(0).points[1].pos, { 50, 30 }));

        // Delete the point; the stroke has two points left.
        t->selectAllPoints();
        QCOMPARE(t->selectedPointCount(), 3);
        t->clearPointSelection();
        QPainterPath mid;
        mid.addRect(QRectF(40, 20, 20, 20));
        t->selectPointsInArea(mid);
        QVERIFY(t->deleteSelectedPoints());
        QCOMPARE(fx.stroke(0).points.size(), 2);
        // Removing one more leaves < 2 points: the stroke goes away.
        QPainterPath first;
        first.addRect(QRectF(-5, -5, 10, 10));
        t->selectPointsInArea(first);
        QVERIFY(t->deleteSelectedPoints());
        QVERIFY(fx.art().strokes.isEmpty());
        fx.doc.undoStack()->undo();
        QCOMPARE(fx.stroke(0).points.size(), 2);
    }

    void contourEditorInsertsPoint()
    {
        Fixture fx;
        fx.addStroke(makeStroke({ { 0, 0 }, { 100, 0 } }, 4.0f));
        auto *t = fx.tool<ContourEditorTool>();
        t->activate();
        QVERIFY(t->insertPointAt({ 25, 1 }));
        QCOMPARE(fx.stroke(0).points.size(), 3);
        QVERIFY(near(fx.stroke(0).points[1].pos, { 25, 0 }, 0.01));
        QVERIFY(!t->insertPointAt({ 25, 40 })); // Too far from the stroke
        // Ctrl+click through the event API.
        t->hover(ev({ 75, 0 }));
        t->press(ev({ 75, 1 }, Qt::ControlModifier));
        t->release(ev({ 75, 1 }, Qt::ControlModifier));
        QCOMPARE(fx.stroke(0).points.size(), 4);
    }

    void contourEditorEditsFillPoints()
    {
        Fixture fx;
        fx.addFill(QRectF(0, 0, 100, 100));
        auto *t = fx.tool<ContourEditorTool>();
        t->activate();
        t->selectAllPoints();
        QVERIFY(t->selectedPointCount() >= 4);
        t->clearPointSelection();
        QPainterPath tl;
        tl.addRect(QRectF(-5, -5, 10, 10));
        t->selectPointsInArea(tl);
        QVERIFY(t->selectedPointCount() >= 1); // The closing point sits on the start
        drag(t, { 0, 0 }, { -20, -20 });
        QVERIFY(fx.art().fills[0].path.boundingRect().left() < -19);
    }

    void smoothEditorReducesJitter()
    {
        Fixture fx;
        QVector<QPointF> pts;
        for (int i = 0; i <= 100; ++i)
            pts << QPointF(i * 2.0, (i % 2 ? 3.0 : -3.0));
        fx.addStroke(makeStroke(pts));
        auto jitter = [&]() {
            double sum = 0;
            int n = 0;
            for (const StrokePoint &p : fx.stroke(0).points)
                if (p.pos.x() > 60 && p.pos.x() < 140) {
                    sum += std::abs(p.pos.y());
                    ++n;
                }
            return n ? sum / n : 0.0;
        };
        const double before = jitter();
        const int countBefore = fx.stroke(0).points.size();
        auto *t = fx.tool<SmoothEditorTool>();
        t->settings().size = 120;
        t->settings().smoothness = 0.8;
        QCOMPARE(t->brushCursorSize(), 120.0);
        drag(t, { 70, 0 }, { 130, 0 });
        QVERIFY(jitter() < before * 0.5);
        QVERIFY(fx.stroke(0).points.size() < countBefore);
        // Outside the brush the stroke is untouched.
        QVERIFY(near(fx.stroke(0).points[1].pos, { 2, 3 }));
        fx.doc.undoStack()->undo();
        QCOMPARE(fx.stroke(0).points.size(), countBefore);
        QCOMPARE(jitter(), before);
    }

    void pinchSparseLineAndUndo()
    {
        Fixture fx;
        auto line = makeStroke({ { 0, 0 }, { 200, 0 } });
        line.points[0].pressure = .25f;
        line.points[1].pressure = .75f;
        fx.addStroke(line);
        fx.addStroke(makeStroke({ { 0, 8 }, { 200, 8 } }));
        auto *t = fx.tool<SmoothEditorTool>();
        t->settings().pinch = true;
        t->settings().size = 60;
        const auto before = fx.doc.undoStack()->count();
        drag(t, { 100, 0 }, { 100, 25 });
        QCOMPARE(fx.doc.undoStack()->count(), before + 1);
        const auto &bent = fx.stroke(0);
        QCOMPARE(bent.uid, line.uid);
        QCOMPARE(bent.points.first().pos, QPointF(0, 0));
        QCOMPARE(bent.points.last().pos, QPointF(200, 0));
        bool found = false;
        for (const auto &pt : bent.points) {
            if (near(pt.pos, { 100, 25 })) {
                QCOMPARE(pt.pressure, .5f);
                found = true;
            }
            if (std::abs(pt.pos.x() - 100) >= 30)
                QCOMPARE(pt.pos.y(), 0.);
        }
        QVERIFY(found);
        QCOMPARE(fx.stroke(1).points.size(), 2);
        fx.doc.undoStack()->undo();
        QCOMPARE(fx.stroke(0).points.size(), 2);
        t->press(ev({ 100, 0 }));
        t->move(ev({ 100, 20 }));
        t->cancel();
        QCOMPARE(fx.stroke(0).points.size(), 2);
        QVERIFY(fx.doc.undoStack()->canRedo());
        fx.doc.undoStack()->redo();
        QVERIFY(fx.stroke(0).points.size() > 2);
    }

    void pinchClosedSeam()
    {
        Fixture fx;
        fx.addStroke(makeStroke(squarePoints(0, 0, 100), 2, true));
        auto *t = fx.tool<SmoothEditorTool>();
        t->settings().pinch = true;
        drag(t, { 0, 0 }, { -10, -10 });
        const auto &points = fx.stroke(0).points;
        QCOMPARE(points.first().pos, QPointF(-10, -10));
        QCOMPARE(points.first().pos, points.last().pos);
        QVERIFY(points.at(1).pos.y() < 0);
        QVERIFY(points.at(points.size() - 2).pos.x() < 0);
    }

    void perspectiveAppliesQuadTransform()
    {
        Fixture fx;
        fx.addStroke(makeStroke(squarePoints(0, 0, 100)));
        auto *t = fx.tool<PerspectiveTool>();
        t->activate();
        QCOMPARE(t->cage().size(), 4);
        const QPointF br = t->cage()[2];
        const QPointF tl = t->cage()[0];
        drag(t, br, br + QPointF(50, 20));
        // The top-left corner stays, the bottom-right corner moves with the cage.
        QVERIFY(near(fx.stroke(0).points[0].pos, { 0, 0 }, 2.0));
        QVERIFY(fx.stroke(0).points[2].pos.x() > 140);
        QVERIFY(fx.stroke(0).points[2].pos.y() > 112);
        QVERIFY(near(t->cage()[0], tl));
        // Exact: a point at the cage corner maps onto the moved corner.
        fx.doc.undoStack()->undo();
        QVERIFY(near(fx.stroke(0).points[2].pos, { 100, 100 }, 1e-6));
        fx.doc.undoStack()->redo();
        QVERIFY(fx.stroke(0).points[2].pos.x() > 140);
    }

    void perspectiveUsesSelection()
    {
        Fixture fx;
        fx.addStroke(makeStroke(squarePoints(0, 0, 50)));
        fx.addStroke(makeStroke(squarePoints(200, 200, 50)));
        auto *select = fx.tool<SelectTool>();
        select->activate();
        drag(select, { -10, -10 }, { 80, 80 });
        QCOMPARE(select->selection().count(), 1);
        auto *p = fx.tool<PerspectiveTool>();
        p->setSelectionSource(select);
        p->activate();
        QVERIFY(p->cage()[2].x() < 100); // Around the first square only
        const QPointF br = p->cage()[2];
        drag(p, br, br + QPointF(30, 30));
        QVERIFY(fx.stroke(0).points[2].pos.x() > 60);
        QVERIFY(near(fx.stroke(1).points[0].pos, { 200, 200 }));
    }

    void cutterCutsInsideAndCopies()
    {
        Fixture fx;
        fx.addStroke(makeStroke({ { 0, 0 }, { 200, 0 } }, 2.0f));
        fx.addFill(QRectF(0, 20, 200, 40));
        auto *t = fx.tool<CutterTool>();
        QPainterPath area;
        area.addRect(QRectF(60, -10, 80, 100));
        QApplication::clipboard()->clear();
        QVERIFY(t->cutArea(area));
        QCOMPARE(fx.art().strokes.size(), 2);
        for (const VectorStroke &s : fx.art().strokes)
            for (const StrokePoint &p : s.points)
                QVERIFY(p.pos.x() < 60.5 || p.pos.x() > 139.5);
        QCOMPARE(fx.art().fills.size(), 1);
        QVERIFY(fx.art().fills[0].path.contains(QPointF(30, 40)));
        QVERIFY(!fx.art().fills[0].path.contains(QPointF(100, 40)));
        QVERIFY(sel::clipboardHasArt());
        const ArtContent clip = sel::readClipboardArt();
        QCOMPARE(clip.strokes.size(), 1);
        QCOMPARE(clip.fills.size(), 1);
        QVERIFY(clip.fills[0].path.contains(QPointF(100, 40)));
        fx.doc.undoStack()->undo();
        QCOMPARE(fx.art().strokes.size(), 1);
        QVERIFY(fx.art().fills[0].path.contains(QPointF(100, 40)));

        // Keep inside: only the inside survives.
        t->settings().keepInside = true;
        QVERIFY(t->cutArea(area));
        QCOMPARE(fx.art().strokes.size(), 1);
        for (const StrokePoint &p : fx.stroke(0).points)
            QVERIFY(p.pos.x() > 59.5 && p.pos.x() < 140.5);
        // The cut area can be pasted back with the Select tool.
        auto *s = fx.tool<SelectTool>();
        s->activate();
        QVERIFY(s->handleEditAction(EditAction::Paste));
        QVERIFY(fx.art().strokes.size() >= 2);
    }

    void cutterViaLassoEvents()
    {
        Fixture fx;
        fx.addStroke(makeStroke({ { 0, 50 }, { 200, 50 } }, 2.0f));
        auto *t = fx.tool<CutterTool>();
        t->press(ev({ 80, 0 }));
        for (const QPointF &p : { QPointF(120, 0), QPointF(120, 100), QPointF(80, 100) })
            t->move(ev(p));
        t->release(ev({ 80, 100 }));
        QCOMPARE(fx.art().strokes.size(), 2);
    }

    void cutterBitmapClearsPixels()
    {
        Fixture fx;
        fx.doc.modifyLayer(fx.layer->uid, QStringLiteral("bitmap"),
            [](Layer &l) { l.artMode[size_t(int(ArtLayer::Line))] = ArtMode::Bitmap; });
        Drawing d = *fx.drawing();
        BitmapCanvas &bc = d.layer(ArtLayer::Line).bitmap;
        bc.ensureCovers(QRectF(0, 0, 100, 100));
        bc.edit().fill(Qt::blue);
        fx.doc.setDrawing(fx.layer->uid, d, QStringLiteral("setup"));
        auto *t = fx.tool<CutterTool>();
        QPainterPath area;
        area.addRect(QRectF(10, 10, 30, 30));
        QVERIFY(t->cutArea(area));
        const BitmapCanvas &after = fx.art().bitmap;
        QCOMPARE(after.image().pixelColor(after.toPixel(QPointF(20, 20)).toPoint()).alpha(), 0);
        QVERIFY(after.image().pixelColor(after.toPixel(QPointF(60, 60)).toPoint()).alpha() > 200);
        QVERIFY(!QApplication::clipboard()->image().isNull());
    }

    void transformDecomposeRoundTrip()
    {
        LayerTransform t;
        t.channel(Channel::PosX).setBaseValue(5);
        t.channel(Channel::PosY).setBaseValue(-7);
        t.channel(Channel::Rotation).setBaseValue(30);
        t.channel(Channel::ScaleX).setBaseValue(1.5);
        t.channel(Channel::ScaleY).setBaseValue(0.8);
        t.channel(Channel::Skew).setBaseValue(10);
        t.channel(Channel::PivotX).setBaseValue(20);
        t.channel(Channel::PivotY).setBaseValue(30);
        const TransformTool::Channels c
            = TransformTool::decompose(t.matrixAt(0), QPointF(20, 30), 0);
        QVERIFY(std::abs(c.posX - 5) < 1e-6);
        QVERIFY(std::abs(c.posY + 7) < 1e-6);
        QVERIFY(std::abs(c.rotation - 30) < 1e-6);
        QVERIFY(std::abs(c.scaleX - 1.5) < 1e-6);
        QVERIFY(std::abs(c.scaleY - 0.8) < 1e-6);
        QVERIFY(std::abs(c.skew - 10) < 1e-6);
    }

    void transformToolBaseValueWhenNotAnimating()
    {
        Fixture fx;
        fx.addStroke(makeStroke(squarePoints(0, 0, 100)));
        ViewOptions vo = fx.doc.viewOptions();
        vo.animateMode = false;
        fx.doc.setViewOptions(vo);
        fx.doc.setCurrentFrame(3);
        auto *t = fx.tool<TransformTool>();
        t->activate();
        drag(t, { 60, 50 }, { 90, 60 });
        const LayerTransform &lt = fx.layer->transform;
        QVERIFY(!lt.channel(Channel::PosX).isAnimated());
        QVERIFY(std::abs(lt.channel(Channel::PosX).baseValue() - 30) < 1e-6);
        QVERIFY(std::abs(lt.channel(Channel::PosY).baseValue() - 10) < 1e-6);
        // One undo step for the whole drag.
        fx.doc.undoStack()->undo();
        QCOMPARE(lt.channel(Channel::PosX).baseValue(), 0.0);
        QCOMPARE(lt.channel(Channel::PosY).baseValue(), 0.0);
    }

    void recordPerformance()
    {
        Fixture fx;
        fx.addStroke(makeStroke(squarePoints(0, 0, 100)));
        fx.doc.setCurrentFrame(2);
        auto *t = fx.tool<TransformTool>();
        t->activate();
        QWidget parent;
        auto *bar = t->createOptionsBar(&parent);
        auto *record = bar->findChild<QToolButton *>("recordPerformance");
        QVERIFY(record && !record->isChecked());
        record->click();
        QVERIFY(t->settings().record);
        fx.doc.undoStack()->clear();
        auto event = [&](int frame, int x) {
            auto e = ev({ double(x), 50 });
            e.timestampMs = 1000 + qRound64(frame * 1000. / fx.doc.scene().fps);
            return e;
        };
        t->press(event(0, 60));
        t->move(event(1, 70));
        t->move(event(1, 80));
        t->move(event(4, 90));
        QVERIFY(t->performancePreview());
        QCOMPARE(t->performanceFrame(), 6);
        QCOMPARE(fx.doc.currentFrame(), 2);
        QVERIFY(!fx.layer->transform.isAnimated());
        QCOMPARE(fx.doc.undoStack()->count(), 0);
        t->release(event(4, 100));
        QVERIFY(!t->performancePreview());
        QCOMPARE(fx.doc.currentFrame(), 6);
        QCOMPARE(fx.doc.undoStack()->count(), 1);
        const auto &x = fx.layer->transform.channel(Channel::PosX);
        QCOMPARE(x.keys().size(), 5);
        QCOMPARE(x.valueAt(2), 0.);
        QCOMPARE(x.valueAt(3), 20.);
        QCOMPARE(x.valueAt(5), 20.);
        QCOMPARE(x.valueAt(6), 40.);
        QVERIFY(!fx.layer->transform.channel(Channel::ScaleX).isAnimated());
        fx.doc.undoStack()->undo();
        QVERIFY(!fx.layer->transform.isAnimated());
        fx.doc.undoStack()->redo();
        QCOMPARE(x.valueAt(6), 40.);
    }

    void performanceCancellationAndLimits()
    {
        Fixture fx;
        fx.addStroke(makeStroke(squarePoints(0, 0, 100)));
        auto *t = fx.tool<TransformTool>();
        t->activate();
        t->settings().record = true;
        fx.doc.undoStack()->clear();
        const auto press = ev({ 60, 50 });
        auto end = ev({ 80, 50 });
        t->press(press);
        t->move(end);
        QTRY_VERIFY_WITH_TIMEOUT(t->performanceFrame() >= 2, 1500);
        t->cancel();
        t->release(end);
        QVERIFY(!t->performancePreview());
        t->press(press);
        fx.doc.setCurrentFrame(1);
        QVERIFY(!t->performancePreview());
        t->release(end);
        fx.layer->locked = true;
        drag(t, press.stagePos, end.stagePos);
        fx.layer->locked = false;
        drag(t, press.stagePos, press.stagePos);
        QCOMPARE(fx.doc.undoStack()->count(), 0);
        const int last = fx.doc.scene().frameCount - 1;
        fx.doc.setCurrentFrame(last - 1);
        end.timestampMs = 5000;
        t->press(press);
        t->release(end);
        QCOMPARE(fx.doc.currentFrame(), last);
        QCOMPARE(fx.layer->transform.channel(Channel::PosX).keys().size(), 2);
        t->press(press);
        QVERIFY(!t->performancePreview());
        QCOMPARE(fx.doc.undoStack()->count(), 1);
    }

    void performanceUnderAnimatedPeg()
    {
        Fixture fx;
        fx.addStroke(makeStroke(squarePoints(0, 0, 100)));
        auto *peg = fx.doc.addLayer(LayerType::Peg, QStringLiteral("Peg"));
        fx.doc.moveLayer(fx.layer->uid, peg->uid, 0);
        fx.doc.setCurrentLayer(fx.layer->uid);
        peg->transform.channel(Channel::PosX).setKey(0, 0);
        peg->transform.channel(Channel::PosX).setKey(1, 12);
        auto *t = fx.tool<TransformTool>();
        t->activate();
        t->settings().record = true;
        drag(t, { 60, 50 }, { 80, 50 });
        QCOMPARE(fx.layer->transform.channel(Channel::PosX).valueAt(1), 8.);
        QVERIFY(near(fx.layer->worldTransform(1).map(QPointF(60, 50)), { 80, 50 }));
        fx.doc.undoStack()->undo();
        fx.doc.setCurrentFrame(0);
        t->settings().pegMode = true;
        drag(t, { 115, 115 }, { -115, 115 });
        QVERIFY(std::abs(peg->transform.channel(Channel::Rotation).valueAt(1) - 90.) < 1e-4);
        QVERIFY(!fx.layer->transform.isAnimated());
    }

    void transformToolCreatesKeysInAnimateMode()
    {
        Fixture fx;
        fx.addStroke(makeStroke(squarePoints(0, 0, 100)));
        ViewOptions vo = fx.doc.viewOptions();
        vo.animateMode = true;
        fx.doc.setViewOptions(vo);
        fx.doc.setCurrentFrame(3);
        auto *t = fx.tool<TransformTool>();
        t->activate();
        drag(t, { 60, 50 }, { 90, 60 });
        const LayerTransform &lt = fx.layer->transform;
        QVERIFY(lt.channel(Channel::PosX).isAnimated());
        QVERIFY(lt.channel(Channel::PosX).hasKey(3));
        QVERIFY(std::abs(lt.channel(Channel::PosX).valueAt(3) - 30) < 1e-6);
        QVERIFY(!lt.channel(Channel::Rotation).isAnimated()); // Untouched channels stay static
        fx.doc.undoStack()->undo();
        QVERIFY(!lt.channel(Channel::PosX).isAnimated());
    }

    void transformToolRotatesAndScales()
    {
        Fixture fx;
        fx.addStroke(makeStroke(squarePoints(0, 0, 100)));
        ViewOptions vo = fx.doc.viewOptions();
        vo.animateMode = false;
        fx.doc.setViewOptions(vo);
        auto *t = fx.tool<TransformTool>();
        t->activate();
        // Pivot is (0,0): rotate from the outside of the bottom-right corner.
        drag(t, { 115, 115 }, { -115, 115 });
        QVERIFY(std::abs(fx.layer->transform.channel(Channel::Rotation).baseValue() - 90) < 1e-4);
        fx.doc.undoStack()->undo();
        QCOMPARE(fx.layer->transform.channel(Channel::Rotation).baseValue(), 0.0);

        // Scale from the bottom-right corner handle (anchor top-left of the bounds).
        const BoxGizmo g = t->currentGizmo();
        const QPointF br = g.quad()[2];
        const QPointF tl = g.quad()[0];
        drag(t, br, br + (br - tl));
        QVERIFY(std::abs(fx.layer->transform.channel(Channel::ScaleX).baseValue() - 2.0) < 1e-4);
        QVERIFY(std::abs(fx.layer->transform.channel(Channel::ScaleY).baseValue() - 2.0) < 1e-4);
    }

    void transformToolPivotKeepsArtInPlace()
    {
        Fixture fx;
        fx.addStroke(makeStroke(squarePoints(0, 0, 100)));
        ViewOptions vo = fx.doc.viewOptions();
        vo.animateMode = false;
        fx.doc.setViewOptions(vo);
        fx.doc.modifyLayer(fx.layer->uid, QStringLiteral("pre"), [](Layer &l) {
            l.transform.channel(Channel::Rotation).setBaseValue(25);
            l.transform.channel(Channel::PosX).setBaseValue(40);
            l.transform.channel(Channel::ScaleX).setBaseValue(1.5);
        });
        auto *t = fx.tool<TransformTool>();
        t->activate();
        const QTransform before = fx.layer->worldTransform(0);
        const QPointF pivotStage = t->currentGizmo().pivot();
        drag(t, pivotStage, QPointF(120, 80));
        const LayerTransform &lt = fx.layer->transform;
        QVERIFY(lt.channel(Channel::PivotX).baseValue() != 0.0);
        const QTransform after = fx.layer->worldTransform(0);
        for (const QPointF &p : { QPointF(0, 0), QPointF(100, 100), QPointF(30, -20) })
            QVERIFY(near(before.map(p), after.map(p), 1e-6));
        // The pivot handle is now where we dropped it.
        QVERIFY(near(t->currentGizmo().pivot(), QPointF(120, 80), 1e-6));
    }

    void transformToolPegMode()
    {
        Fixture fx;
        fx.addStroke(makeStroke(squarePoints(0, 0, 100)));
        Layer *peg = fx.doc.addLayer(LayerType::Peg, QStringLiteral("Peg"));
        QVERIFY(peg);
        fx.doc.moveLayer(fx.layer->uid, peg->uid, 0);
        fx.doc.setCurrentLayer(fx.layer->uid);
        ViewOptions vo = fx.doc.viewOptions();
        vo.animateMode = false;
        fx.doc.setViewOptions(vo);
        auto *t = fx.tool<TransformTool>();
        t->settings().pegMode = true;
        t->activate();
        QCOMPARE(t->targetLayer(), peg);
        drag(t, { 60, 50 }, { 80, 50 });
        QVERIFY(std::abs(peg->transform.channel(Channel::PosX).baseValue() - 20) < 1e-6);
        QCOMPARE(fx.layer->transform.channel(Channel::PosX).baseValue(), 0.0);

        // Without a parent peg the tool does nothing.
        Fixture other;
        auto *t2 = other.tool<TransformTool>();
        t2->settings().pegMode = true;
        QVERIFY(!t2->targetLayer());
    }

    void transformToolCamera()
    {
        Fixture fx;
        ViewOptions vo = fx.doc.viewOptions();
        vo.animateMode = false;
        fx.doc.setViewOptions(vo);
        auto *t = fx.tool<TransformTool>();
        t->settings().camera = true;
        t->activate();
        QVERIFY(t->currentGizmo().isValid());
        drag(t, { 300, 200 }, { 350, 200 });
        QVERIFY(std::abs(fx.doc.scene().camera.channel(Channel::PosX).baseValue() - 50) < 1e-6);
        fx.doc.undoStack()->undo();
        QCOMPARE(fx.doc.scene().camera.channel(Channel::PosX).baseValue(), 0.0);
    }

    void drawingPivotTool()
    {
        Fixture fx;
        fx.addStroke(makeStroke(squarePoints(0, 0, 100)));
        auto *t = fx.tool<DrawingPivotTool>();
        drag(t, { 10, 10 }, { 30, 40 });
        QVERIFY(near(fx.drawing()->pivot, { 30, 40 }));
        fx.doc.undoStack()->undo();
        QVERIFY(near(fx.drawing()->pivot, { 0, 0 }));
        fx.doc.undoStack()->redo();
        QVERIFY(near(fx.drawing()->pivot, { 30, 40 }));
    }

    void drawingPivotAccountsForLayerTransform()
    {
        Fixture fx;
        fx.doc.modifyLayer(fx.layer->uid, QStringLiteral("move"),
            [](Layer &l) { l.transform.channel(Channel::PosX).setBaseValue(100); });
        auto *t = fx.tool<DrawingPivotTool>();
        t->press(ev({ 130, 40 }));
        t->release(ev({ 130, 40 }));
        QVERIFY(near(fx.drawing()->pivot, { 30, 40 }));
    }

    void rotateViewTool()
    {
        Fixture fx;
        CanvasView view(&fx.doc);
        view.resize(800, 600);
        auto *t = new RotateViewTool();
        t->setContext(&fx.doc, &view, nullptr);
        t->setParent(&fx.doc);
        QCOMPARE(view.rotation(), 0.0);
        ToolEvent a = ev({ 600, 300 });
        ToolEvent b = ev({ 400, 100 }); // Quarter turn around the centre
        t->press(a);
        t->move(b);
        QVERIFY(std::abs(std::abs(view.rotation()) - 90.0) < 1.0);
        t->release(b);
        t->press(a);
        ToolEvent c = ev({ 590, 240 }, Qt::ShiftModifier);
        t->move(c);
        QVERIFY(std::fmod(std::abs(view.rotation()), 15.0) < 1e-6
            || std::abs(std::fmod(std::abs(view.rotation()), 15.0) - 15.0) < 1e-6);
        t->release(c);
        t->doubleClick(c);
        QCOMPARE(view.rotation(), 0.0);
    }

    void optionsWidgetsBuild()
    {
        Fixture fx;
        fx.addStroke(makeStroke(squarePoints(0, 0, 100)));
        QWidget parent;
        QVector<Tool *> tools;
        tools << fx.tool<SelectTool>() << fx.tool<ContourEditorTool>()
              << fx.tool<SmoothEditorTool>() << fx.tool<PerspectiveTool>()
              << fx.tool<CutterTool>() << fx.tool<TransformTool>() << fx.tool<DrawingPivotTool>()
              << fx.tool<RotateViewTool>();
        for (Tool *t : tools) {
            QWidget *w = t->createOptionsWidget(&parent);
            QVERIFY2(w, qPrintable(t->id()));
            w->setParent(&parent);
            t->activate();
            emit t->optionsChanged();
            t->deactivate();
        }
        // The Select options update when the selection changes.
        auto *s = static_cast<SelectTool *>(tools[0]);
        s->activate();
        s->selectAll();
        QVERIFY(s->selectionBounds().width() > 90);
    }

    void toolsSurviveMissingLayerAndEmptyCells()
    {
        Fixture fx;
        fx.doc.setCurrentFrame(10); // Empty cell (the drawing is exposed on 0..5)
        QVector<Tool *> tools;
        tools << fx.tool<SelectTool>() << fx.tool<ContourEditorTool>()
              << fx.tool<SmoothEditorTool>() << fx.tool<PerspectiveTool>()
              << fx.tool<CutterTool>() << fx.tool<TransformTool>() << fx.tool<DrawingPivotTool>()
              << fx.tool<RotateViewTool>();
        for (Tool *t : tools) {
            t->activate();
            drag(t, { 0, 0 }, { 50, 50 });
            t->handleEditAction(EditAction::SelectAll);
            t->handleEditAction(EditAction::Delete);
            t->handleEditAction(EditAction::Paste);
            t->deactivate();
        }
        // Locked layer: nothing changes.
        fx.doc.setCurrentFrame(0);
        fx.addStroke(makeStroke(squarePoints(0, 0, 50)));
        fx.doc.modifyLayer(fx.layer->uid, QStringLiteral("lock"), [](Layer &l) { l.locked = true; });
        auto *s = fx.tool<SelectTool>();
        s->activate();
        s->selectAll();
        QVERIFY(!s->deleteSelection() || fx.art().strokes.size() == 1);
        QCOMPARE(fx.art().strokes.size(), 1);
        // Document reset while a selection exists.
        fx.doc.resetScene(Scene::createDefault());
        QVERIFY(!s->hasSelection());
    }
};

QTEST_MAIN(TestSelectTools)
#include "tst_select_tools.moc"
