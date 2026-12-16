#include "TestSupport.h"
#include "core/Document.h"
#include "tools/ToolSupport.h"
#include "tools/drawing/EraserTool.h"
#include "tools/drawing/PencilTool.h"
#include "tools/select/EditTools.h"
#include "tools/select/SelectTool.h"
#include "tools/inkpaint/CloseGapTool.h"
#include "tools/inkpaint/DropperTool.h"
#include "tools/inkpaint/PaintTool.h"
#include "tools/shapes/ShapeTool.h"

#include <QSignalSpy>
#include <QToolButton>
#include <QTest>

using namespace wp;

namespace {

ToolEvent ev(const QPointF &p)
{
    ToolEvent e;
    e.stagePos = p;
    e.viewPos = p;
    return e;
}

VectorStroke makeStroke(const QVector<QPointF> &pts, float width = 4.0f)
{
    VectorStroke s;
    s.uid = newUid();
    s.type = StrokeType::Pencil;
    s.width = width;
    s.minWidth = width;
    s.smooth = false;
    for (const QPointF &p : pts) {
        StrokePoint sp;
        sp.pos = p;
        s.points.push_back(sp);
    }
    return s;
}

VectorStroke closedBox(const QRectF &r)
{
    VectorStroke s = makeStroke(
        { r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft() }, 2.0f);
    s.closed = true;
    return s;
}

struct Fixture {
    Document doc;
    Layer *layer = nullptr;
    Uid sub = 0;

    Fixture(ArtMode subMode = ArtMode::Vector)
    {
        doc.resetScene(Scene::createDefault());
        wptest::useVectorArt(doc); // These tests use vector base art
        layer = doc.currentLayer();
        const QString name = doc.createDrawing(layer->uid, 0);
        doc.exposeDrawing(layer->uid, 0, 5, name);
        doc.setCurrentFrame(0);
        sub = doc.addSubLayer(
            layer->uid, "Sub", SubLayerDef::Role::Normal, ArtLayer::Line, subMode);
        doc.setCurrentSubLayer(sub);
    }
    Drawing *drawing() { return layer->drawingAt(0); }
    void addStrokes(const VectorStroke &base, const VectorStroke &inSub)
    {
        Drawing d = *drawing();
        d.layer(ArtLayer::Line).strokes.push_back(base);
        d.subArt[sub].strokes.push_back(inSub);
        doc.setDrawing(layer->uid, d, QStringLiteral("setup"));
    }
    template <class T> T *tool()
    {
        auto *t = new T();
        t->setContext(&doc, nullptr, nullptr);
        t->setParent(&doc);
        return t;
    }
    int baseStrokes() { return drawing()->layer(ArtLayer::Line).strokes.size(); }
    int subStrokes() { return int(drawing()->subArt[sub].strokes.size()); }
};

} // namespace

class TestSubtoolsFixes : public QObject {
    Q_OBJECT

private slots:
    void setCurrentLayerResetsSubLayer()
    {
        Fixture fx;
        const Uid mine = fx.layer->uid;
        const Uid other = fx.doc.addLayer(LayerType::Drawing, QStringLiteral("Other"))->uid;
        fx.doc.setCurrentLayer(mine);
        fx.doc.setCurrentSubLayer(fx.sub);
        QCOMPARE(fx.doc.currentSubLayer(), fx.sub);
        QSignalSpy spy(&fx.doc, &Document::currentSubLayerChanged);
        fx.doc.setCurrentLayer(other);
        QCOMPARE(fx.doc.currentSubLayer(), Uid(0));
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).value<Uid>(), Uid(0));
    }

    void drawingEditRefusesHiddenSubLayer()
    {
        Fixture fx;
        fx.doc.modifySubLayer(
            fx.layer->uid, fx.sub, "hide", [](SubLayerDef &d) { d.visible = false; });
        DrawingEdit edit(&fx.doc);
        QString err;
        QVERIFY(!edit.begin(&err));
        QVERIFY(!err.isEmpty());
    }

    void eraserScribbleTargetsSubLayer()
    {
        Fixture fx;
        fx.addStrokes(makeStroke({ { 0, 0 }, { 100, 0 } }), makeStroke({ { 0, 0 }, { 100, 0 } }));
        auto *t = fx.tool<EraserTool>();
        t->settings().size = 30;
        t->settings().pressureSize = false;
        t->press(ev({ 0, 0 }));
        t->move(ev({ 50, 0 }));
        t->move(ev({ 100, 0 }));
        t->release(ev({ 100, 0 }));
        QCOMPARE(fx.baseStrokes(), 1);
        QVERIFY(fx.subStrokes() == 0 || fx.drawing()->subArt[fx.sub].strokes[0].points.size() < 2
            || fx.subStrokes() < 1);
    }

    void eraserLassoAndSegmentTargetSubLayer()
    {
        Fixture fx;
        fx.addStrokes(makeStroke({ { 0, 0 }, { 100, 0 } }), makeStroke({ { 0, 0 }, { 100, 0 } }));
        auto *t = fx.tool<EraserTool>();
        QVERIFY(t->eraseLasso({ { -20, -20 }, { 120, -20 }, { 120, 20 }, { -20, 20 } }));
        QCOMPARE(fx.baseStrokes(), 1);
        QCOMPARE(fx.subStrokes(), 0);
    }

    void eraserBitmapSubLayerUsesSubMode()
    {
        // Base art is vector, the sub-layer is bitmap: lasso must clear sub pixels.
        Fixture fx(ArtMode::Bitmap);
        {
            Drawing d = *fx.drawing();
            BitmapCanvas &bc = d.subArt[fx.sub].bitmap;
            bc.ensureCovers(QRectF(0, 0, 100, 100));
            bc.image.fill(Qt::red);
            fx.doc.setDrawing(fx.layer->uid, d, QStringLiteral("setup"));
        }
        auto *t = fx.tool<EraserTool>();
        QVERIFY(t->eraseLasso({ { -500, -500 }, { 500, -500 }, { 500, 500 }, { -500, 500 } }));
        const BitmapCanvas &bc = fx.drawing()->subArt[fx.sub].bitmap;
        QCOMPARE(bc.image.pixelColor(bc.image.width() / 2, bc.image.height() / 2).alpha(), 0);
    }

    void contourEditorUsesSubLayerArt()
    {
        Fixture fx;
        fx.addStrokes(makeStroke({ { 0, 0 }, { 50, 0 }, { 100, 0 } }),
            makeStroke({ { 0, 200 }, { 50, 200 }, { 100, 200 } }));
        auto *t = fx.tool<ContourEditorTool>();
        t->activate();
        t->selectAllPoints();
        // Only the sub-layer's three points, not the base art's.
        QCOMPARE(t->selectedPointCount(), 3);
        QVERIFY(t->deleteSelectedPoints());
        QCOMPARE(fx.baseStrokes(), 1);
        QCOMPARE(fx.drawing()->layer(ArtLayer::Line).strokes[0].points.size(), 3);
    }

    void contourEditorDeletesFillVertex()
    {
        Fixture fx;
        fx.doc.setCurrentSubLayer(0);
        {
            Drawing d = *fx.drawing();
            FillRegion f;
            f.uid = newUid();
            f.path.addRect(QRectF(0, 0, 100, 100));
            d.layer(ArtLayer::Line).fills.push_back(f);
            fx.doc.setDrawing(fx.layer->uid, d, QStringLiteral("setup"));
        }
        const int before = fx.drawing()->layer(ArtLayer::Line).fills[0].path.elementCount();
        auto *t = fx.tool<ContourEditorTool>();
        t->activate();
        QPainterPath area;
        area.addRect(QRectF(95, 95, 10, 10)); // Bottom-right corner
        t->selectPointsInArea(area);
        QVERIFY(t->selectedPointCount() >= 1);
        QVERIFY(t->deleteSelectedPoints());
        const FillRegion &f = fx.drawing()->layer(ArtLayer::Line).fills[0];
        QVERIFY(f.path.elementCount() < before);
        QVERIFY(!f.path.contains(QPointF(98, 98)));
    }

    void selectToolUndoWhileFloatingKeepsRedo()
    {
        Fixture fx;
        fx.doc.setCurrentSubLayer(0);
        fx.doc.modifyLayer(fx.layer->uid, QStringLiteral("bitmap"),
            [](Layer &l) { l.artMode[size_t(int(ArtLayer::Line))] = ArtMode::Bitmap; });
        {
            Drawing d = *fx.drawing();
            BitmapCanvas &bc = d.layer(ArtLayer::Line).bitmap;
            bc.image = QImage();
            bc.ensureCovers(QRectF(0, 0, 300, 200));
            bc.image.fill(Qt::transparent);
            for (int y = 50; y < 100; ++y)
                for (int x = 50; x < 100; ++x)
                    bc.image.setPixelColor(bc.toPixel(QPointF(x, y)).toPoint(), Qt::red);
            fx.doc.setDrawing(fx.layer->uid, d, QStringLiteral("setup"));
        }
        // An earlier undoable step to undo and redo.
        fx.doc.modifyLayer(fx.layer->uid, QStringLiteral("rename"),
            [](Layer &l) { l.name = QStringLiteral("Renamed"); });
        auto *t = fx.tool<SelectTool>();
        t->activate();
        t->press(ev({ 40, 40 }));
        t->move(ev({ 75, 75 }));
        t->move(ev({ 110, 110 }));
        t->release(ev({ 110, 110 }));
        QVERIFY(t->hasBitmapRegion());
        t->press(ev({ 55, 60 }));
        t->move(ev({ 100, 60 }));
        t->move(ev({ 155, 60 }));
        t->release(ev({ 155, 60 }));
        QVERIFY(t->hasFloating());
        const int count = fx.doc.undoStack()->count();
        fx.doc.undoStack()->undo();
        QVERIFY(fx.doc.undoStack()->canRedo());
        QCOMPARE(fx.doc.undoStack()->count(), count);
        QVERIFY(!t->hasFloating());
    }


    void selectToolVectorUsesSubLayer()
    {
        Fixture fx;
        fx.addStrokes(makeStroke({ { 0, 0 }, { 100, 0 } }), makeStroke({ { 0, 200 }, { 100, 200 } }));
        auto *t = fx.tool<SelectTool>();
        t->activate();
        // A marquee over the base stroke picks nothing (the sub-layer is selected).
        t->press(ev({ -20, -20 }));
        t->move(ev({ 50, 0 }));
        t->move(ev({ 120, 20 }));
        t->release(ev({ 120, 20 }));
        QVERIFY(t->selection().isEmpty());
        // A marquee over the sub-layer stroke picks it.
        t->press(ev({ -20, 180 }));
        t->move(ev({ 50, 200 }));
        t->move(ev({ 120, 220 }));
        t->release(ev({ 120, 220 }));
        QVERIFY(!t->selection().isEmpty());
        QVERIFY(t->deleteSelection());
        QCOMPARE(fx.subStrokes(), 0);
        QCOMPARE(fx.baseStrokes(), 1);
    }

    void selectToolMovesSubLayerSelection()
    {
        Fixture fx;
        fx.addStrokes(makeStroke({ { 0, 0 }, { 100, 0 } }), makeStroke({ { 0, 200 }, { 100, 200 } }));
        auto *t = fx.tool<SelectTool>();
        t->activate();
        t->selectAll();
        QVERIFY(!t->selection().isEmpty());
        QCOMPARE(t->selection().count(), 1);
        QVERIFY(t->handleEditAction(EditAction::Rotate90CW));
        // Only the sub-layer stroke was rotated; the base stroke is untouched.
        QCOMPARE(fx.drawing()->layer(ArtLayer::Line).strokes[0].points[0].pos, QPointF(0, 0));
        QCOMPARE(fx.drawing()->layer(ArtLayer::Line).strokes[0].points[1].pos, QPointF(100, 0));
        QVERIFY(fx.drawing()->subArt[fx.sub].strokes[0].points[0].pos != QPointF(0, 200));
    }

    void selectToolBitmapSelectAllUsesSubLayer()
    {
        // Base art vector, sub-layer bitmap: select all must see the sub-layer pixels.
        Fixture fx(ArtMode::Bitmap);
        {
            Drawing d = *fx.drawing();
            BitmapCanvas &bc = d.subArt[fx.sub].bitmap;
            bc.ensureCovers(QRectF(0, 0, 100, 100));
            bc.image.fill(Qt::red);
            fx.doc.setDrawing(fx.layer->uid, d, QStringLiteral("setup"));
        }
        auto *t = fx.tool<SelectTool>();
        t->activate();
        t->selectAll();
        QVERIFY(t->hasBitmapRegion());
        QVERIFY(t->hasSelection());
        QVERIFY(t->deleteSelection());
        const BitmapCanvas &bc = fx.drawing()->subArt[fx.sub].bitmap;
        QCOMPARE(bc.image.pixelColor(bc.image.width() / 2, bc.image.height() / 2).alpha(), 0);
    }

    void paintToolFillsSubLayerRegion()
    {
        Fixture fx;
        {
            Drawing d = *fx.drawing();
            d.subArt[fx.sub].strokes.push_back(closedBox(QRectF(0, 0, 100, 100)));
            fx.doc.setDrawing(fx.layer->uid, d, QStringLiteral("setup"));
        }
        auto *t = fx.tool<PaintToolPaint>();
        QVERIFY(t->applyAt({ 50, 50 }));
        QCOMPARE(int(fx.drawing()->subArt[fx.sub].fills.size()), 1);
        QCOMPARE(fx.drawing()->layer(ArtLayer::Colour).fills.size(), 0);
        QCOMPARE(fx.drawing()->layer(ArtLayer::Line).fills.size(), 0);
        // Painting again recolours the sub-layer fill rather than adding one.
        const ColorId other = fx.doc.scene().palettes.palettes[0].swatches[5].id;
        QVERIFY(other != fx.doc.currentColor());
        fx.doc.setCurrentColor(other);
        QVERIFY(t->applyAt({ 50, 50 }));
        QCOMPARE(int(fx.drawing()->subArt[fx.sub].fills.size()), 1);
        QCOMPARE(fx.drawing()->subArt[fx.sub].fills[0].color, other);
    }

    void paintToolBoundariesKeepBaseLines()
    {
        // Gap boundaries are Line/Colour strokes plus the sub-layer's own strokes.
        Fixture fx;
        {
            Drawing d = *fx.drawing();
            d.layer(ArtLayer::Line).strokes.push_back(makeStroke({ { 0, 0 }, { 100, 0 }, { 100, 100 } }, 2.0f));
            d.subArt[fx.sub].strokes.push_back(makeStroke({ { 100, 100 }, { 0, 100 }, { 0, 0 } }, 2.0f));
            fx.doc.setDrawing(fx.layer->uid, d, QStringLiteral("setup"));
        }
        auto *t = fx.tool<PaintToolPaint>();
        QVERIFY(t->applyAt({ 50, 50 }));
        QCOMPARE(int(fx.drawing()->subArt[fx.sub].fills.size()), 1);
    }

    void perspectiveToolDistortsSubLayer()
    {
        Fixture fx;
        fx.addStrokes(makeStroke({ { 0, 0 }, { 100, 0 } }), makeStroke({ { 0, 200 }, { 100, 200 } }));
        auto *sel = fx.tool<SelectTool>();
        sel->activate();
        sel->selectAll();
        auto *t = fx.tool<PerspectiveTool>();
        t->setSelectionSource(sel);
        t->refreshCage();
        QCOMPARE(t->cage().size(), 4);
        // Cage hugs the sub-layer stroke, not the base one.
        QVERIFY(t->cage().boundingRect().top() > 150);
        const QPointF corner = t->cage()[0];
        t->press(ev(corner));
        t->move(ev(corner + QPointF(30, 30)));
        t->release(ev(corner + QPointF(30, 30)));
        QCOMPARE(fx.drawing()->layer(ArtLayer::Line).strokes[0].points[0].pos, QPointF(0, 0));
        QCOMPARE(fx.drawing()->layer(ArtLayer::Line).strokes[0].points[1].pos, QPointF(100, 0));
        const auto &pts = fx.drawing()->subArt[fx.sub].strokes[0].points;
        QVERIFY(pts[0].pos != QPointF(0, 200) || pts[1].pos != QPointF(100, 200));
    }

    void dropperPicksSubLayerColour()
    {
        Fixture fx;
        VectorStroke base = makeStroke({ { 0, 0 }, { 100, 0 } }, 10.0f);
        VectorStroke sub = makeStroke({ { 0, 0 }, { 100, 0 } }, 10.0f);
        base.color = 11;
        sub.color = 22;
        fx.addStrokes(base, sub);
        auto *t = fx.tool<DropperTool>();
        QCOMPARE(t->sample({ 50, 0 }).id, ColorId(22));
        fx.doc.setCurrentSubLayer(0);
        QCOMPARE(t->sample({ 50, 0 }).id, ColorId(11));
    }

    void closeGapSnapsToSubLayerEnds()
    {
        Fixture fx;
        fx.addStrokes(makeStroke({ { 0, 0 }, { 100, 0 } }), makeStroke({ { 0, 200 }, { 100, 200 } }));
        auto *t = fx.tool<CloseGapTool>();
        QCOMPARE(t->snapStage({ 103, 202 }), QPointF(100, 200));
        QCOMPARE(t->snapStage({ 103, 2 }), QPointF(100, 0)); // Line art still snaps
    }

    void shapeAutoFillGoesToSubLayer()
    {
        Fixture fx;
        auto *t = fx.tool<RectangleTool>();
        const bool old = ShapeTool::settings().autoFill;
        ShapeTool::settings().autoFill = true;
        QVERIFY(t->commitShape(t->build({ 0, 0 }, { 50, 50 }, {})));
        ShapeTool::settings().autoFill = old;
        QCOMPARE(int(fx.drawing()->subArt[fx.sub].fills.size()), 1);
        QCOMPARE(fx.drawing()->layer(ArtLayer::Colour).fills.size(), 0);
        QCOMPARE(fx.drawing()->layer(ArtLayer::Line).fills.size(), 0);
    }

    void eraserOptionsChangeNotifiesPanels()
    {
        Fixture fx;
        auto *t = fx.tool<EraserTool>();
        QWidget host;
        QWidget *bar = t->createOptionsBar(&host);
        QSignalSpy spy(t, &Tool::optionsChanged);
        auto *toggle = bar->findChildren<QToolButton *>().last();
        toggle->click();
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 1, 2000);
    }
};

QTEST_MAIN(TestSubtoolsFixes)
#include "tst_subtools_fixes.moc"
