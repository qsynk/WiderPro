// Clip Studio parity, layers package: merge down / selected / visible /
// flatten (G88, G90), mesh transformation (G14), vector magnet and post
// correction (G20), adjust line width (G30), selection layers (G12) and
// director correction layers (G182).

#include "TestSupport.h"
#include "canvas/CanvasView.h"
#include "core/CorrectionLayers.h"
#include "core/Document.h"
#include "core/SelectionLayers.h"
#include "geom/LineWidth.h"
#include "geom/MeshWarp.h"
#include "geom/VectorMagnet.h"
#include "io/psd/PsdScene.h"
#include "io/xdts/Xdts.h"
#include "panels/timesheet/TimesheetPdf.h"
#include "io/ProjectIO.h"
#include "render/MergeLayers.h"
#include "render/Renderer.h"
#include "tools/MeshWarpOps.h"
#include "tools/drawing/AdjustWidthTool.h"
#include "tools/drawing/PencilTool.h"
#include "tools/select/MeshTransformTool.h"

#include <QKeyEvent>
#include <QPainter>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

using namespace wp;

namespace {

ToolEvent ev(double x, double y, float pressure = 1.0f)
{
    ToolEvent e;
    e.stagePos = QPointF(x, y);
    e.viewPos = e.stagePos;
    e.pressure = pressure;
    e.rawPressure = pressure;
    return e;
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

// Largest per-channel difference between two images.
int maxDiff(const QImage &a, const QImage &b)
{
    if (a.size() != b.size())
        return 999;
    int m = 0;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x) {
            const QColor p = a.pixelColor(x, y), q = b.pixelColor(x, y);
            m = std::max({ m, std::abs(p.red() - q.red()), std::abs(p.green() - q.green()),
                std::abs(p.blue() - q.blue()), std::abs(p.alpha() - q.alpha()) });
        }
    return m;
}

QColor at(const QImage &img, double x, double y)
{
    return img.pixelColor(int(x + 100), int(y + 50));
}

// A drawing layer with one bitmap drawing named `drawing` exposed on frames
// [from, to]. The bitmap sits at `rect` (stage coordinates), filled with `fill`.
Layer *bitmapLayer(Document &doc, const QRect &rect, const QColor &fill, int from = 0, int to = -1,
    const QString &drawing = {}, Layer *existing = nullptr)
{
    Layer *l = existing ? existing : doc.addLayer(LayerType::Drawing);
    doc.setCurrentLayer(l->uid);
    if (to < 0)
        to = doc.scene().frameCount - 1;
    QString name = drawing;
    if (name.isEmpty() || !l->findDrawing(name)) {
        name = doc.createDrawing(l->uid, from);
        if (!drawing.isEmpty() && drawing != name) {
            doc.renameDrawing(l->uid, name, drawing);
            name = drawing;
        }
    }
    doc.exposeDrawing(l->uid, from, to, name);
    BitmapCanvas &b = l->findDrawing(name)->layer(ArtLayer::Line).bitmap;
    b.setImage(QImage(rect.size(), QImage::Format_ARGB32_Premultiplied));
    b.edit().fill(fill);
    b.origin = rect.topLeft();
    b.scale = 1.0;
    doc.notifyLayersChanged();
    return l;
}

int layerCount(const Document &doc)
{
    return int(doc.scene().layersInOrder().size());
}

} // namespace

class TestLayersCsp : public QObject {
    Q_OBJECT

private slots:
    // --- G88 / G90 -------------------------------------------------------------------

    void mergeDownMatchesTheComposite()
    {
        Document doc;
        smallCamera(doc);
        Layer *lower = bitmapLayer(doc, QRect(-60, -30, 80, 60), QColor(200, 30, 30));
        Layer *upper = bitmapLayer(doc, QRect(-20, -10, 80, 50), QColor(20, 40, 220));
        upper->transform.channel(Channel::Opacity).setBaseValue(60);
        doc.notifyLayersChanged();
        const QImage before = frame(doc);
        const int layers = layerCount(doc);
        const int steps = doc.undoStack()->index();

        QCOMPARE(merge::mergeDown(doc, upper->uid), QString());

        QCOMPARE(layerCount(doc), layers - 1);
        QVERIFY(!doc.layer(upper->uid));
        QVERIFY(doc.layer(lower->uid));
        QCOMPARE(doc.undoStack()->index(), steps + 1); // One undo step (macro)
        QVERIFY2(maxDiff(frame(doc), before) <= 2, "merged layer renders like the stack");
        QCOMPARE(doc.layer(lower->uid)->artMode[int(ArtLayer::Line)], ArtMode::Bitmap);

        doc.undoStack()->undo();
        QCOMPARE(layerCount(doc), layers);
        QCOMPARE(maxDiff(frame(doc), before), 0);
        doc.undoStack()->redo();
        QVERIFY(maxDiff(frame(doc), before) <= 2);
    }

    void mergeDownKeepsTheTiming()
    {
        Document doc;
        smallCamera(doc);
        doc.scene().setFrameCount(8);
        // Lower: A on 0-3, B on 4-7. Upper: X on 0-5, Y on 6-7.
        Layer *lower = bitmapLayer(doc, QRect(-50, -20, 40, 40), QColor(255, 0, 0), 0, 3, "A");
        bitmapLayer(doc, QRect(-40, -20, 40, 40), QColor(0, 255, 0), 4, 7, "B", lower);
        Layer *upper = bitmapLayer(doc, QRect(0, -10, 30, 30), QColor(0, 0, 255), 0, 5, "X");
        bitmapLayer(doc, QRect(10, -10, 30, 30), QColor(255, 255, 0), 6, 7, "Y", upper);
        QVector<QImage> before;
        for (int f = 0; f < 8; ++f)
            before << frame(doc, f);

        QCOMPARE(merge::mergeDown(doc, upper->uid), QString());

        const Layer *merged = doc.layer(lower->uid);
        QCOMPARE(int(merged->exposure.size()), 8);
        // Three distinct pairs: (A,X) 0-3, (B,X) 4-5, (B,Y) 6-7.
        QSet<QString> names;
        for (const QString &n : merged->exposure)
            names.insert(n);
        QCOMPARE(names.size(), 3);
        QCOMPARE(merged->exposure[0], merged->exposure[3]);
        QCOMPARE(merged->exposure[4], merged->exposure[5]);
        QCOMPARE(merged->exposure[6], merged->exposure[7]);
        QVERIFY(merged->exposure[3] != merged->exposure[4]);
        QVERIFY(merged->exposure[5] != merged->exposure[6]);
        for (int f = 0; f < 8; ++f)
            QVERIFY2(maxDiff(frame(doc, f), before[f]) <= 2, qPrintable(QStringLiteral("frame %1").arg(f)));
    }

    void mergeDownBakesClippingAndRasterisesVectors()
    {
        Document doc;
        smallCamera(doc);
        Layer *base = bitmapLayer(doc, QRect(-40, -20, 40, 40), QColor(255, 0, 0));
        Layer *clip = bitmapLayer(doc, QRect(-60, -30, 80, 60), QColor(0, 0, 255));
        doc.modifyLayer(clip->uid, QStringLiteral("clip"), [](Layer &l) { l.clipToBelow = true; });
        const QImage before = frame(doc);
        QCOMPARE(at(before, -50, 0).alpha(), 0); // Clipped away outside the base
        QCOMPARE(merge::mergeDown(doc, clip->uid), QString());
        QVERIFY(maxDiff(frame(doc), before) <= 2);
        QCOMPARE(doc.layer(base->uid)->artMode[int(ArtLayer::Line)], ArtMode::Bitmap);

        // Vector art becomes bitmap art.
        Document doc2;
        smallCamera(doc2);
        wptest::useVectorArt(doc2);
        Layer *a = doc2.addLayer(LayerType::Drawing);
        Layer *b = doc2.addLayer(LayerType::Drawing);
        a->artMode.fill(ArtMode::Vector);
        b->artMode.fill(ArtMode::Vector);
        for (Layer *l : { a, b }) {
            const QString n = doc2.createDrawing(l->uid, 0);
            doc2.exposeDrawing(l->uid, 0, 47, n);
            VectorStroke s;
            s.uid = newUid();
            s.type = StrokeType::Pencil;
            s.width = 6;
            s.minWidth = 6;
            s.color = doc2.currentColor();
            StrokePoint p0, p1;
            p0.pos = QPointF(-50, l == a ? -10 : 10);
            p1.pos = QPointF(50, l == a ? -10 : 10);
            s.points = { p0, p1 };
            l->findDrawing(n)->layer(ArtLayer::Line).strokes.push_back(s);
        }
        doc2.notifyLayersChanged();
        const QImage vec = frame(doc2);
        QCOMPARE(merge::mergeDown(doc2, b->uid), QString());
        QVERIFY(!doc2.layer(a->uid)->drawingAt(0)->layer(ArtLayer::Line).bitmap.isNull());
        QVERIFY(doc2.layer(a->uid)->drawingAt(0)->layer(ArtLayer::Line).strokes.isEmpty());
        QVERIFY2(maxDiff(frame(doc2), vec) <= 2, "rasterised lines look the same");
    }

    void mergeRefusesLockedLayers()
    {
        Document doc;
        smallCamera(doc);
        Layer *lower = bitmapLayer(doc, QRect(-40, -20, 40, 40), QColor(255, 0, 0));
        Layer *upper = bitmapLayer(doc, QRect(-20, -20, 40, 40), QColor(0, 0, 255));
        doc.modifyLayer(lower->uid, QStringLiteral("lock"), [](Layer &l) { l.locked = true; });
        const int steps = doc.undoStack()->index();
        const QString msg = merge::mergeDown(doc, upper->uid);
        QVERIFY(!msg.isEmpty());
        QVERIFY(msg.contains(QStringLiteral("locked")));
        QCOMPARE(doc.undoStack()->index(), steps); // No empty undo entry
        QVERIFY(doc.layer(upper->uid));
    }

    void mergeSelectedVisibleAndFlatten()
    {
        Document doc;
        smallCamera(doc);
        Layer *a = bitmapLayer(doc, QRect(-60, -30, 60, 60), QColor(255, 0, 0));
        Layer *b = bitmapLayer(doc, QRect(-30, -30, 60, 60), QColor(0, 255, 0));
        Layer *c = bitmapLayer(doc, QRect(0, -30, 60, 60), QColor(0, 0, 255));
        Layer *hidden = bitmapLayer(doc, QRect(-90, -45, 20, 20), QColor(255, 255, 0));
        doc.modifyLayer(hidden->uid, QStringLiteral("hide"), [](Layer &l) { l.visible = false; });
        const QImage before = frame(doc);

        // Merge Selected: only a and c (b stays between them in the stack).
        const int n = layerCount(doc);
        QCOMPARE(merge::mergeSelected(doc, { a->uid, c->uid }), QString());
        QCOMPARE(layerCount(doc), n - 1);
        QVERIFY(doc.layer(b->uid));
        QVERIFY(doc.layer(a->uid));
        QVERIFY(!doc.layer(c->uid));
        doc.undoStack()->undo();
        QCOMPARE(layerCount(doc), n);

        // Merge Visible: a, b, c merge into the lowest; the hidden layer stays.
        QCOMPARE(merge::mergeVisible(doc), QString());
        QCOMPARE(layerCount(doc), n - 3); // The empty default layer takes part too
        QVERIFY(doc.layer(hidden->uid));
        QVERIFY(maxDiff(frame(doc), before) <= 2);
        doc.undoStack()->undo();

        // Merge Visible to New Layer keeps every source and adds one layer.
        QCOMPARE(merge::mergeVisibleToNewLayer(doc), QString());
        QCOMPARE(layerCount(doc), n + 1);
        const QVector<Layer *> order = doc.scene().layersInOrder();
        const Layer *merged = order.first(); // Top of the stack
        QVERIFY(!merged->drawingAt(0)->layer(ArtLayer::Line).bitmap.isNull());
        // Only the merged layer visible: same picture as the stack.
        for (Layer *l : { a, b, c })
            doc.modifyLayer(l->uid, QStringLiteral("hide"), [](Layer &x) { x.visible = false; });
        QVERIFY(maxDiff(frame(doc), before) <= 2);
        doc.undoStack()->undo(); // hide c
        doc.undoStack()->undo(); // hide b
        doc.undoStack()->undo(); // hide a
        doc.undoStack()->undo(); // new layer

        // Flatten: everything into one layer; the hidden layer is dropped.
        QCOMPARE(merge::flatten(doc), QString());
        QCOMPARE(layerCount(doc), 1);
        QVERIFY(maxDiff(frame(doc), before) <= 2);
        doc.undoStack()->undo();
        QCOMPARE(layerCount(doc), n);
    }

    // --- G14 -------------------------------------------------------------------------

    void meshGridMapsPoints()
    {
        geom::MeshGrid g = geom::MeshGrid::regular(QRectF(0, 0, 40, 40), 2, 2);
        QVERIFY(g.isIdentity());
        QCOMPARE(g.map(QPointF(13, 27)), QPointF(13, 27));
        g.at(1, 1) = QPointF(30, 20); // Centre point moves right by 10
        QVERIFY(!g.isIdentity());
        QVERIFY(QLineF(g.map(QPointF(20, 20)), QPointF(30, 20)).length() < 1e-9);
        QVERIFY(QLineF(g.map(QPointF(20, 0)), QPointF(20, 0)).length() < 1e-9); // Edge point stays
        QCOMPARE(g.map(QPointF(0, 0)), QPointF(0, 0));
        QCOMPARE(g.map(QPointF(100, 100)), QPointF(100, 100)); // Outside the mesh
        // Halfway between the centre and the left edge, half the move (bilinear).
        QVERIFY(QLineF(g.map(QPointF(10, 20)), QPointF(15, 20)).length() < 1e-9);
    }

    void meshWarpMovesTheRightPixels()
    {
        BitmapCanvas src;
        src.setImage(QImage(40, 40, QImage::Format_ARGB32_Premultiplied));
        src.edit().fill(QColor(255, 0, 0));
        for (int y = 0; y < 40; ++y)
            for (int x = 20; x < 40; ++x)
                src.edit().setPixelColor(x, y, QColor(0, 0, 255));
        src.origin = QPointF(0, 0);
        geom::MeshGrid g = geom::MeshGrid::regular(QRectF(0, 0, 40, 40), 2, 2);
        g.at(1, 1) = QPointF(30, 20);
        for (geom::Sampling s : { geom::Sampling::Bilinear, geom::Sampling::Bicubic }) {
            BitmapCanvas out;
            QVERIFY(geom::warpBitmap(src, g, s, out));
            auto px = [&](int x, int y) { return out.image().pixelColor(x - int(out.origin.x()), y - int(out.origin.y())); };
            QCOMPARE(px(25, 20).red(), 255); // Was blue, now red: the boundary moved right
            QCOMPARE(px(25, 20).blue(), 0);
            QCOMPARE(px(35, 20).blue(), 255);
            QCOMPARE(px(25, 1).blue(), 255); // Near the top edge the boundary stays at x = 20
            QCOMPARE(px(5, 20).red(), 255);
            QCOMPARE(px(5, 20).alpha(), 255);
            QCOMPARE(px(38, 38).blue(), 255);
        }
        // The identity grid reproduces the bitmap.
        BitmapCanvas same;
        QVERIFY(geom::warpBitmap(src, geom::MeshGrid::regular(QRectF(0, 0, 40, 40), 4, 4),
            geom::Sampling::Bilinear, same));
        QCOMPARE(same.image(), src.image());
    }

    void meshWarpMapsVectorPoints()
    {
        ArtContent art;
        VectorStroke s;
        s.uid = newUid();
        s.type = StrokeType::Pencil;
        for (double x : { 0.0, 10.0, 20.0, 30.0, 40.0 }) {
            StrokePoint p;
            p.pos = QPointF(x, 20);
            s.points.push_back(p);
        }
        art.strokes.push_back(s);
        FillRegion f;
        f.uid = newUid();
        f.path.addRect(QRectF(15, 15, 10, 10));
        art.fills.push_back(f);
        geom::MeshGrid g = geom::MeshGrid::regular(QRectF(0, 0, 40, 40), 2, 2);
        g.at(1, 1) = QPointF(30, 20);
        geom::warpVector(art, g);
        QVERIFY(QLineF(art.strokes[0].points[2].pos, QPointF(30, 20)).length() < 1e-9);
        QVERIFY(QLineF(art.strokes[0].points[0].pos, QPointF(0, 20)).length() < 1e-9);
        QVERIFY(QLineF(art.strokes[0].points[1].pos, QPointF(15, 20)).length() < 1e-9);
        const QRectF fb = art.fills[0].path.boundingRect();
        QVERIFY(fb.center().x() > 24.0 && fb.center().x() < 30.0); // The fill moved with the mesh
    }

    void meshTransformToolCommitsOnceAndEscCancels()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = bitmapLayer(doc, QRect(0, 0, 40, 40), QColor(255, 0, 0));
        BitmapCanvas &bc = l->drawingAt(0)->layer(ArtLayer::Line).bitmap;
        for (int y = 0; y < 40; ++y)
            for (int x = 20; x < 40; ++x)
                bc.edit().setPixelColor(x, y, QColor(0, 0, 255));
        doc.setCurrentArtLayer(ArtLayer::Line);
        doc.setCurrentLayer(l->uid);

        MeshTransformTool tool;
        tool.setContext(&doc, nullptr, nullptr);
        tool.setGridSize(2, 2);
        tool.activate();
        QVERIFY(tool.grid().isValid());
        QCOMPARE(tool.grid().cols, 2);
        const int steps = doc.undoStack()->index();
        const QImage before = frame(doc);

        // Esc cancels: nothing changes, no undo step.
        tool.press(ev(20.5, 20.5));
        tool.move(ev(30, 20));
        tool.release(ev(30, 20));
        QVERIFY(tool.isEditing());
        tool.cancel();
        QVERIFY(!tool.isEditing());
        QCOMPARE(doc.undoStack()->index(), steps);
        QCOMPARE(maxDiff(frame(doc), before), 0);

        // Enter commits as one undo step.
        tool.press(ev(20.5, 20.5));
        tool.move(ev(26, 20));
        tool.move(ev(30, 20));
        tool.release(ev(30, 20));
        QKeyEvent key(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QVERIFY(tool.wantsKey(&key));
        QVERIFY(tool.keyPress(&key));
        QCOMPARE(doc.undoStack()->index(), steps + 1);
        const QImage after = frame(doc);
        QCOMPARE(at(after, 25, 20).red(), 255);
        QCOMPARE(at(after, 35, 20).blue(), 255);
        doc.undoStack()->undo();
        QCOMPARE(maxDiff(frame(doc), before), 0);
    }

    void meshTransformRespectsTheSelection()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = bitmapLayer(doc, QRect(0, 0, 40, 40), QColor(255, 255, 255));
        BitmapCanvas &bc = l->drawingAt(0)->layer(ArtLayer::Line).bitmap;
        for (int y = 0; y < 40; ++y)
            for (int x = 0; x < 40; ++x)
                bc.edit().setPixelColor(x, y, (x / 2) % 2 ? QColor(0, 0, 255) : QColor(255, 0, 0));
        doc.setCurrentLayer(l->uid);
        doc.setCurrentArtLayer(ArtLayer::Line);
        // A triangle (0,0) (0,40) (20,40): its bounding box (the grid) also holds pixels outside it.
        QPainterPath path;
        path.moveTo(0, 0);
        path.lineTo(0, 40);
        path.lineTo(20, 40);
        path.closeSubpath();
        doc.setSelection(SelectionMask::fromPath(path, false), QStringLiteral("sel"));
        const QImage before = frame(doc);

        MeshTransformTool tool;
        tool.setContext(&doc, nullptr, nullptr);
        tool.setGridSize(2, 1);
        tool.activate();
        const QRectF box = tool.grid().rect;
        QVERIFY(box.left() < 1 && box.right() > 19 && box.top() < 2 && box.bottom() > 39); // Covers the selection bounds
        tool.press(ev(10, box.top())); // Top middle grid point
        tool.move(ev(16, 8));
        tool.release(ev(16, 8));
        QVERIFY(tool.commit());
        const QImage after = frame(doc);
        // Outside the triangle (inside the grid box or beyond it): untouched.
        int changedInside = 0;
        for (int y = 0; y < 40; ++y)
            for (int x = 0; x < 40; ++x) {
                const bool outside = x > y / 2.0 + 1.5; // Right of the hypotenuse x = y / 2
                if (outside)
                    QCOMPARE(at(after, x, y), at(before, x, y));
                else if (x < y / 2.0 - 1.5 && at(after, x, y) != at(before, x, y))
                    ++changedInside;
            }
        QVERIFY2(changedInside > 20, "pixels inside the selection were warped");
    }

    // --- G20 -------------------------------------------------------------------------

    void magnetFindsTheNearestLinePoint()
    {
        QVector<VectorStroke> strokes;
        VectorStroke s;
        s.uid = newUid();
        s.smooth = false;
        StrokePoint a, b;
        a.pos = QPointF(0, 0);
        b.pos = QPointF(100, 0);
        s.points = { a, b };
        strokes.push_back(s);
        const auto q = geom::nearestOnStrokes(strokes, QPointF(37, 6), 10);
        QVERIFY(q.has_value());
        QVERIFY(QLineF(*q, QPointF(37, 0)).length() < 1e-9);
        QVERIFY(!geom::nearestOnStrokes(strokes, QPointF(37, 12), 10).has_value());

        QVector<StrokePoint> mine(3);
        mine[0].pos = QPointF(10, 5);
        mine[1].pos = QPointF(30, 30);
        mine[2].pos = QPointF(60, -4);
        QCOMPARE(geom::snapEndsToLines(mine, strokes, 8), 2);
        QCOMPARE(mine[0].pos, QPointF(10, 0));
        QCOMPARE(mine[2].pos, QPointF(60, 0));
        QCOMPARE(mine[1].pos, QPointF(30, 30)); // Middle points never snap
    }

    void pencilSnapsEndsToNearbyLines()
    {
        Document doc;
        smallCamera(doc);
        wptest::useVectorArt(doc);
        Layer *l = doc.currentLayer();
        const QString n = doc.createDrawing(l->uid, 0);
        doc.exposeDrawing(l->uid, 0, 47, n);
        VectorStroke line;
        line.uid = newUid();
        line.type = StrokeType::Pencil;
        line.smooth = false;
        StrokePoint a, b;
        a.pos = QPointF(-80, 0);
        b.pos = QPointF(80, 0);
        line.points = { a, b };
        l->findDrawing(n)->layer(ArtLayer::Line).strokes.push_back(line);
        doc.notifyLayersChanged();

        PencilTool tool;
        tool.setContext(&doc, nullptr, nullptr);
        tool.settings().stabilizerMode = 0;
        tool.settings().smoothing = 0;
        tool.settings().lineBuilding = false;

        auto draw = [&](bool snap) {
            tool.settings().snapEnds = snap;
            tool.settings().snapRadius = 10;
            tool.press(ev(-20, 6));
            tool.move(ev(0, 20));
            tool.move(ev(20, 8));
            tool.release(ev(20, 8));
            return doc.currentDrawing()->layer(ArtLayer::Line).strokes.last();
        };
        const VectorStroke plain = draw(false);
        QCOMPARE(plain.points.first().pos, QPointF(-20, 6));
        QCOMPARE(plain.points.last().pos, QPointF(20, 8));
        doc.undoStack()->undo(); // Drop the plain stroke: it would be the nearest line itself
        const VectorStroke snapped = draw(true);
        QVERIFY(QLineF(snapped.points.first().pos, QPointF(-20, 0)).length() < 1e-6);
        QVERIFY(QLineF(snapped.points.last().pos, QPointF(20, 0)).length() < 1e-6);
        // A start farther than the radius stays.
        tool.settings().snapEnds = true;
        tool.press(ev(-20, 30));
        tool.move(ev(20, 40));
        tool.release(ev(20, 40));
        const VectorStroke far = doc.currentDrawing()->layer(ArtLayer::Line).strokes.last();
        QCOMPARE(far.points.first().pos, QPointF(-20, 30));
    }

    void postCorrectionSimplifiesAndSmooths()
    {
        QVector<StrokePoint> pts;
        for (int i = 0; i <= 40; ++i) {
            StrokePoint p;
            p.pos = QPointF(i * 2.0, (i % 2 ? 1.5 : -1.5)); // Jittery horizontal line
            pts.push_back(p);
        }
        const QVector<StrokePoint> fixed = geom::postCorrect(pts, 0.8, 5.0);
        QVERIFY(fixed.size() < pts.size() / 2);
        QCOMPARE(fixed.first().pos, pts.first().pos); // Ends stay
        QCOMPARE(fixed.last().pos, pts.last().pos);
        double maxDev = 0;
        for (int i = 1; i + 1 < fixed.size(); ++i)
            maxDev = std::max(maxDev, std::abs(fixed[i].pos.y()));
        QVERIFY(maxDev < 1.5);
        QCOMPARE(geom::postCorrect(pts, 0.0, 1.0).size(), pts.size()); // Strength 0 = unchanged
    }

    // --- G30 -------------------------------------------------------------------------

    void widthDabsScaleThePointsUnderTheBrush()
    {
        ArtContent art;
        VectorStroke s;
        s.uid = newUid();
        s.type = StrokeType::Pencil;
        s.width = 4;
        s.minWidth = 4;
        for (int i = 0; i <= 10; ++i) {
            StrokePoint p;
            p.pos = QPointF(i * 10.0, 0);
            s.points.push_back(p);
        }
        art.strokes.push_back(s);
        // Width of the point nearest to x on the (possibly resampled) stroke.
        auto widthAtX = [](const ArtContent &c, double x) {
            const VectorStroke &st = c.strokes[0];
            const QVector<double> w = geom::pointWidths(st);
            int best = 0;
            for (int i = 1; i < st.points.size(); ++i)
                if (std::abs(st.points[i].pos.x() - x) < std::abs(st.points[best].pos.x() - x))
                    best = i;
            return w[best];
        };
        geom::WidthBrush b;
        b.radius = 12;
        b.falloff = 0;
        b.strength = 0.5;
        b.mode = geom::WidthMode::Thicken;
        QCOMPARE(geom::applyWidthDab(art, QPointF(50, 0), b), 1);
        QVERIFY(std::abs(widthAtX(art, 50) - 6.0) < 1e-3); // 4 * 1.5 at the centre
        QVERIFY(std::abs(widthAtX(art, 0) - 4.0) < 1e-3); // Far points keep their width
        QVERIFY(std::abs(widthAtX(art, 100) - 4.0) < 1e-3);
        QVERIFY(std::abs(widthAtX(art, 30) - 4.0) < 1e-3);
        b.mode = geom::WidthMode::Thin;
        geom::applyWidthDab(art, QPointF(50, 0), b);
        QVERIFY(std::abs(widthAtX(art, 50) - 3.0) < 1e-3); // 6 * 0.5
        b.mode = geom::WidthMode::Set;
        b.targetWidth = 9;
        geom::applyWidthDab(art, QPointF(50, 0), b);
        QVERIFY(std::abs(widthAtX(art, 50) - 9.0) < 1e-3);
        // Falloff: weaker towards the edge of the brush.
        ArtContent art2;
        art2.strokes.push_back(s);
        b.mode = geom::WidthMode::Thicken;
        b.falloff = 1.0;
        b.radius = 22;
        geom::applyWidthDab(art2, QPointF(50, 0), b);
        const double w50 = widthAtX(art2, 50), w60 = widthAtX(art2, 60), w70 = widthAtX(art2, 70);
        QVERIFY(w50 > w60 && w60 > w70 && w70 > 4.0);
        QVERIFY(std::abs(widthAtX(art2, 20) - 4.0) < 1e-3); // 30 away: outside
        // Pressure scales the effect.
        ArtContent art3;
        art3.strokes.push_back(s);
        b.falloff = 0;
        b.radius = 12;
        b.pressure = 0.5;
        geom::applyWidthDab(art3, QPointF(50, 0), b);
        QVERIFY(std::abs(widthAtX(art3, 50) - 5.0) < 1e-3);
        QCOMPARE(geom::dabWeight(30, 12, 0.5), 0.0);
    }

    void adjustWidthToolIsOneUndoStepPerDrag()
    {
        Document doc;
        smallCamera(doc);
        wptest::useVectorArt(doc);
        Layer *l = doc.currentLayer();
        const QString n = doc.createDrawing(l->uid, 0);
        doc.exposeDrawing(l->uid, 0, 47, n);
        VectorStroke s;
        s.uid = newUid();
        s.type = StrokeType::Pencil;
        s.width = 4;
        s.minWidth = 4;
        for (int i = 0; i <= 10; ++i) {
            StrokePoint p;
            p.pos = QPointF(-50 + i * 10.0, 0);
            s.points.push_back(p);
        }
        l->findDrawing(n)->layer(ArtLayer::Line).strokes.push_back(s);
        doc.notifyLayersChanged();

        AdjustWidthTool tool;
        tool.setContext(&doc, nullptr, nullptr);
        tool.settings().size = 20;
        tool.settings().strength = 1.0;
        tool.settings().mode = geom::WidthMode::Thicken;
        const int steps = doc.undoStack()->index();
        tool.press(ev(-20, 3));
        tool.move(ev(0, 3));
        tool.move(ev(20, 3));
        tool.release(ev(20, 3));
        QCOMPARE(doc.undoStack()->index(), steps + 1);
        const VectorStroke &after = doc.currentDrawing()->layer(ArtLayer::Line).strokes[0];
        const QVector<double> w = geom::pointWidths(after);
        double maxW = 0, endW = w.first();
        for (double x : w)
            maxW = std::max(maxW, x);
        QVERIFY(maxW > 4.5);
        QVERIFY(std::abs(endW - 4.0) < 1e-3); // The far end was never touched
        doc.undoStack()->undo();
        QCOMPARE(geom::pointWidths(doc.currentDrawing()->layer(ArtLayer::Line).strokes[0]).first(), 4.0);

        // Brushing over nothing leaves no undo entry.
        const int idx = doc.undoStack()->index();
        tool.press(ev(0, 60));
        tool.move(ev(20, 60));
        tool.release(ev(20, 60));
        QCOMPARE(doc.undoStack()->index(), idx);
    }

    // --- G12 -------------------------------------------------------------------------

    void selectionLayerRoundTrip()
    {
        Document doc;
        smallCamera(doc);
        QPainterPath path;
        path.addRect(QRectF(-30, -20, 50, 30));
        const SelectionMask sel = SelectionMask::fromPath(path, false);
        doc.setSelection(sel, QStringLiteral("sel"));
        bitmapLayer(doc, QRect(-50, -30, 100, 60), QColor(10, 200, 10));
        const QImage before = frame(doc);

        const int steps = doc.undoStack()->index();
        Layer *store = selectionlayer::save(doc);
        QVERIFY(store);
        QCOMPARE(doc.undoStack()->index(), steps + 1);
        QVERIFY(store->selectionStore);
        QVERIFY(!store->visible);
        QCOMPARE(selectionlayer::layers(doc), QVector<Uid> { store->uid });
        QVERIFY(doc.currentLayer() != store); // The editing layer stays current
        // It never renders, even when switched on.
        doc.modifyLayer(store->uid, QStringLiteral("show"), [](Layer &x) { x.visible = true; });
        QCOMPARE(maxDiff(frame(doc), before), 0);

        doc.clearSelection();
        QVERIFY(!doc.hasSelection());
        QVERIFY(selectionlayer::load(doc, store->uid));
        QVERIFY(doc.hasSelection());
        QCOMPARE(doc.selection().bounds(), sel.bounds());
        QCOMPARE(doc.selection().valueAt(QPointF(0, 0)), 255);
        QCOMPARE(doc.selection().valueAt(QPointF(40, 0)), 0);
        doc.undoStack()->undo(); // Load is one undo step
        QVERIFY(!doc.hasSelection());

        // Add / subtract against the current selection.
        QPainterPath other;
        other.addRect(QRectF(10, -20, 40, 30));
        doc.setSelection(SelectionMask::fromPath(other, false), QStringLiteral("other"));
        QVERIFY(selectionlayer::load(doc, store->uid, SelectionMask::Op::Add));
        QCOMPARE(doc.selection().valueAt(QPointF(-10, 0)), 255);
        QCOMPARE(doc.selection().valueAt(QPointF(40, 0)), 255);

        // Project file round trip.
        QTemporaryDir dir;
        const QString file = dir.filePath(QStringLiteral("sel.wpro"));
        QVERIFY(io::saveScene(doc.scene(), file));
        QString err;
        std::unique_ptr<Scene> loaded = io::loadScene(file, &err);
        QVERIFY2(loaded, qPrintable(err));
        Document doc2;
        doc2.resetScene(std::move(loaded));
        const QVector<Uid> stores = selectionlayer::layers(doc2);
        QCOMPARE(stores.size(), 1);
        QVERIFY(doc2.layer(stores[0])->selectionStore);
        doc2.clearSelection();
        QVERIFY(selectionlayer::load(doc2, stores[0]));
        QCOMPARE(doc2.selection().bounds(), sel.bounds());
        QCOMPARE(doc2.selection().valueAt(QPointF(0, 0)), 255);
        QCOMPARE(doc2.selection().valueAt(QPointF(40, 0)), 0);
    }

    void selectionLayerKeepsInvertedSelections()
    {
        Document doc;
        smallCamera(doc);
        QPainterPath path;
        path.addRect(QRectF(-10, -10, 20, 20));
        const SelectionMask inv = SelectionMask::fromPath(path, false).invertedAll(QRectF(-100, -50, 200, 100));
        QVERIFY(inv.outsideSelected);
        doc.setSelection(inv, QStringLiteral("inv"));
        Layer *store = selectionlayer::save(doc);
        QVERIFY(store);
        QVERIFY(store->selectionOutside);
        doc.clearSelection();
        QVERIFY(selectionlayer::load(doc, store->uid));
        QVERIFY(doc.selection().outsideSelected);
        QCOMPARE(doc.selection().valueAt(QPointF(0, 0)), 0);
        QCOMPARE(doc.selection().valueAt(QPointF(60, 30)), 255);
    }

    // --- G182 ------------------------------------------------------------------------

    void correctionLayersCreateSwitchAndList()
    {
        Document doc;
        smallCamera(doc);
        bitmapLayer(doc, QRect(-30, -20, 60, 40), QColor(0, 120, 0));
        doc.setCurrentFrame(5);
        CorrectionInfo info;
        info.role = CorrectionInfo::Role::AnimationDirector;
        info.author = QStringLiteral("Tanaka");
        info.color = QColor(255, 0, 0);
        info.date = QDate(2026, 3, 9);
        const int steps = doc.undoStack()->index();
        Layer *c1 = corrections::create(doc, info);
        QVERIFY(c1);
        QCOMPARE(doc.undoStack()->index(), steps + 1); // Layer and timesheet note: one step
        QVERIFY(c1->correction.has_value());
        QVERIFY(doc.scene().timesheet.memos.value(5).contains(QStringLiteral("Tanaka")));
        QVERIFY(doc.scene().timesheet.memos.value(5).contains(QStringLiteral("Animation Director")));
        QVERIFY(doc.scene().timesheet.memos.value(5).contains(QStringLiteral("2026-03-09")));

        CorrectionInfo second;
        second.role = CorrectionInfo::Role::Custom;
        second.customRole = QStringLiteral("Sakuga Lead");
        second.author = QStringLiteral("Abe");
        Layer *c2 = corrections::create(doc, second);
        QCOMPARE(corrections::authors(doc.scene()), QStringList({ "Abe", "Tanaka" }));
        QCOMPARE(corrections::layers(doc.scene()).size(), 2);
        QVERIFY(corrections::noteText(*c2).startsWith(QStringLiteral("Sakuga Lead (Abe)")));
        QCOMPARE(corrections::noteLines(doc.scene()).size(), 2);

        // Switch as a group.
        const int s2 = doc.undoStack()->index();
        QCOMPARE(corrections::setVisible(doc, false), 2);
        QCOMPARE(doc.undoStack()->index(), s2 + 1);
        QVERIFY(!c1->visible && !c2->visible);
        QCOMPARE(corrections::showOnlyAuthor(doc, QStringLiteral("Tanaka")), 1);
        QVERIFY(c1->visible && !c2->visible);
        QCOMPARE(corrections::setVisible(doc, true, QStringLiteral("Abe")), 1);
        QVERIFY(c2->visible);
        QCOMPARE(corrections::setVisible(doc, true), 0); // Nothing to change: no undo entry
    }

    void correctionLayersAreLeftOutOfOutputByDefault()
    {
        Document doc;
        smallCamera(doc);
        bitmapLayer(doc, QRect(-30, -20, 60, 40), QColor(0, 0, 255));
        Layer *corr = bitmapLayer(doc, QRect(-10, -10, 20, 20), QColor(0, 255, 0));
        CorrectionInfo info;
        info.author = QStringLiteral("Dir");
        info.color = QColor(255, 0, 0);
        doc.modifyLayer(corr->uid, QStringLiteral("corr"), [info](Layer &l) { l.correction = info; });

        // Output (exports): the correction is absent.
        QCOMPARE(at(frame(doc), 0, 0), QColor(0, 0, 255));
        // The canvas draws it in the correction colour.
        QImage img(200, 100, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        {
            QPainter p(&img);
            p.translate(100, 50);
            Renderer::Options o;
            o.drawBackground = false;
            Renderer::drawLayer(p, doc.scene(), *doc.scene().root, 0, o);
        }
        QCOMPARE(img.convertToFormat(QImage::Format_ARGB32).pixelColor(100, 50), QColor(255, 0, 0));
        // Output with corrections switched on.
        QImage out(200, 100, QImage::Format_ARGB32_Premultiplied);
        out.fill(Qt::transparent);
        {
            QPainter p(&out);
            p.translate(100, 50);
            Renderer::Options o;
            o.drawBackground = false;
            o.output = true;
            o.includeCorrections = true;
            Renderer::drawLayer(p, doc.scene(), *doc.scene().root, 0, o);
        }
        QCOMPARE(out.convertToFormat(QImage::Format_ARGB32).pixelColor(100, 50), QColor(0, 255, 0));
    }

    void correctionLayersSurviveSaveAndLoad()
    {
        Document doc;
        smallCamera(doc);
        CorrectionInfo info;
        info.role = CorrectionInfo::Role::Custom;
        info.customRole = QStringLiteral("Check");
        info.author = QStringLiteral("Yamada");
        info.color = QColor(12, 34, 200);
        info.date = QDate(2026, 12, 1);
        Layer *c = corrections::create(doc, info);
        QTemporaryDir dir;
        const QString file = dir.filePath(QStringLiteral("c.wpro"));
        QVERIFY(io::saveScene(doc.scene(), file));
        QString err;
        std::unique_ptr<Scene> s = io::loadScene(file, &err);
        QVERIFY2(s, qPrintable(err));
        const Layer *l = s->findLayer(c->uid);
        QVERIFY(l && l->correction);
        QCOMPARE(l->correction->role, CorrectionInfo::Role::Custom);
        QCOMPARE(l->correction->customRole, QStringLiteral("Check"));
        QCOMPARE(l->correction->author, QStringLiteral("Yamada"));
        QCOMPARE(l->correction->color, QColor(12, 34, 200));
        QCOMPARE(l->correction->date, QDate(2026, 12, 1));
        QCOMPARE(s->timesheet.memos.value(0), doc.scene().timesheet.memos.value(0));
        // Ordinary layers carry no correction.
        QVERIFY(!s->drawingLayers().isEmpty());
        for (const Layer *d : s->drawingLayers())
            if (d->uid != c->uid)
                QVERIFY(!d->correction);
    }

    void canvasCachesStayExactForCorrectionsAndMerges()
    {
        CanvasView::setCacheVerification(true);
        auto off = qScopeGuard([] { CanvasView::setCacheVerification(false); });
        const int before = CanvasView::cacheMismatches();
        Document doc;
        smallCamera(doc);
        Layer *a = bitmapLayer(doc, QRect(-50, -20, 60, 40), QColor(200, 0, 0));
        Layer *b = bitmapLayer(doc, QRect(-20, -20, 60, 40), QColor(0, 0, 200));
        CanvasView canvas(&doc);
        canvas.resize(400, 250);
        (void)canvas.grab();
        CorrectionInfo info;
        info.color = QColor(255, 0, 255);
        Layer *c = corrections::create(doc, info);
        (void)canvas.grab();
        corrections::setVisible(doc, false);
        (void)canvas.grab();
        doc.undoStack()->undo();
        (void)canvas.grab();
        doc.setCurrentFrame(2);
        (void)canvas.grab();
        doc.setCurrentFrame(0);
        QCOMPARE(merge::mergeDown(doc, b->uid), QString());
        (void)canvas.grab();
        doc.undoStack()->undo();
        (void)canvas.grab();
        Q_UNUSED(a)
        Q_UNUSED(c)
        QCOMPARE(CanvasView::cacheMismatches(), before);
    }

    // --- Review fixes ------------------------------------------------------------------

    void mergeInsideGroupsKeepsTheLookExact()
    {
        Document doc;
        smallCamera(doc);
        Layer *group = doc.addLayer(LayerType::Group);
        Layer *lower = doc.addLayer(LayerType::Drawing, QString(), group->uid, 0);
        Layer *upper = doc.addLayer(LayerType::Drawing, QString(), group->uid, 0);
        bitmapLayer(doc, QRect(-60, -30, 80, 60), QColor(200, 30, 30), 0, -1, QString(), lower);
        bitmapLayer(doc, QRect(-20, -10, 80, 50), QColor(20, 40, 220), 0, -1, QString(), upper);
        doc.notifyLayersChanged();
        // A group at 50 % gives its opacity to each child, so the baked art would show it twice:
        // refused, nothing changes.
        doc.modifyLayer(group->uid, QStringLiteral("opacity"),
            [](Layer &l) { l.transform.channel(Channel::Opacity).setBaseValue(50); });
        const QImage half = frame(doc);
        const int steps = doc.undoStack()->index();
        QVERIFY(!merge::mergeDown(doc, upper->uid).isEmpty());
        QCOMPARE(doc.undoStack()->index(), steps);
        QCOMPARE(maxDiff(frame(doc), half), 0);
        // At 100 % the merge inside the group is exact.
        doc.modifyLayer(group->uid, QStringLiteral("opacity"),
            [](Layer &l) { l.transform.channel(Channel::Opacity).setBaseValue(100); });
        const QImage before = frame(doc);
        QCOMPARE(merge::mergeDown(doc, upper->uid), QString());
        QVERIFY(maxDiff(frame(doc), before) <= 2);
        // A source inside a 50 % group merged into a root layer bakes the group's opacity once.
        doc.undoStack()->undo();
        doc.modifyLayer(group->uid, QStringLiteral("opacity"),
            [](Layer &l) { l.transform.channel(Channel::Opacity).setBaseValue(50); });
        doc.removeLayer(lower->uid); // Leaves the 50 % group with the upper layer only
        Layer *root = bitmapLayer(doc, QRect(-80, -40, 100, 60), QColor(10, 200, 10));
        doc.moveLayer(root->uid, doc.scene().root->uid, int(doc.scene().root->children.size()) - 1);
        const QImage mixed = frame(doc);
        QCOMPARE(merge::mergeSelected(doc, { root->uid, upper->uid }), QString());
        QVERIFY2(maxDiff(frame(doc), mixed) <= 3, "the group opacity is baked once");
    }

    void mergeBakesBlendMaskAndEffectsLikeTheComposite()
    {
        Document doc;
        smallCamera(doc);
        Layer *lower = bitmapLayer(doc, QRect(-60, -30, 80, 60), QColor(200, 130, 30));
        Layer *upper = bitmapLayer(doc, QRect(-20, -10, 80, 50), QColor(60, 140, 220));
        doc.modifyLayer(upper->uid, QStringLiteral("look"), [](Layer &l) {
            l.blend = BlendMode::Multiply;
            l.mask = LayerMask();
            l.mask->fill(true);
            // Hide the left part of the layer through the mask.
            QImage m(40, 50, QImage::Format_ARGB32_Premultiplied);
            m.fill(Qt::black); // Painted pixels hide a reveal-all mask
            l.mask->art.bitmap.setImage(m);
            l.mask->art.bitmap.origin = QPointF(-20, -10);
            l.mask->art.bitmap.scale = 1.0;
            LayerEffect e = LayerEffect::create(LayerEffect::Type::Tint);
            e.params[QStringLiteral("color")] = QColor(255, 0, 0);
            e.params[QStringLiteral("amount")] = 0.4;
            l.effects.push_back(e);
        });
        const QImage before = frame(doc);
        QCOMPARE(merge::mergeDown(doc, upper->uid), QString());
        QVERIFY2(maxDiff(frame(doc), before) <= 3, "blend, mask and effect are baked");
        QVERIFY(!doc.layer(lower->uid)->mask);
        QVERIFY(doc.layer(lower->uid)->effects.isEmpty());
    }

    void mergeRefusesHiddenDraftAndCorrectionLayers()
    {
        Document doc;
        smallCamera(doc);
        Layer *a = bitmapLayer(doc, QRect(-60, -30, 60, 60), QColor(255, 0, 0));
        Layer *b = bitmapLayer(doc, QRect(-30, -30, 60, 60), QColor(0, 255, 0));
        const int steps = doc.undoStack()->index();
        doc.modifyLayer(b->uid, QStringLiteral("hide"), [](Layer &l) { l.visible = false; });
        QVERIFY(!merge::mergeDown(doc, b->uid).isEmpty()); // Hidden upper layer
        doc.undoStack()->undo();
        doc.modifyLayer(a->uid, QStringLiteral("hide"), [](Layer &l) { l.visible = false; });
        QVERIFY(!merge::mergeDown(doc, b->uid).isEmpty()); // Hidden target
        doc.undoStack()->undo();
        doc.modifyLayer(b->uid, QStringLiteral("draft"), [](Layer &l) { l.draft = true; });
        QVERIFY(!merge::mergeDown(doc, b->uid).isEmpty());
        QVERIFY(!merge::mergeSelected(doc, { a->uid, b->uid }).isEmpty());
        doc.undoStack()->undo();
        doc.modifyLayer(b->uid, QStringLiteral("corr"), [](Layer &l) { l.correction = CorrectionInfo(); });
        QVERIFY(!merge::mergeDown(doc, b->uid).isEmpty());
        QVERIFY(doc.layer(b->uid) && doc.layer(a->uid));
        doc.undoStack()->undo();
        QCOMPARE(doc.undoStack()->index(), steps); // Refusals added no undo entries
    }

    void flattenLeavesDraftsAndCorrectionsOutOfTheArt()
    {
        Document doc;
        smallCamera(doc);
        bitmapLayer(doc, QRect(-30, -20, 60, 40), QColor(0, 0, 255));
        Layer *corr = bitmapLayer(doc, QRect(-10, -10, 20, 20), QColor(0, 255, 0));
        Layer *draft = bitmapLayer(doc, QRect(20, 10, 10, 10), QColor(255, 255, 0));
        CorrectionInfo info;
        info.color = QColor(255, 0, 0);
        doc.modifyLayer(corr->uid, QStringLiteral("corr"), [info](Layer &l) { l.correction = info; });
        doc.modifyLayer(draft->uid, QStringLiteral("draft"), [](Layer &l) { l.draft = true; });
        Layer *store = selectionlayer::save(doc); // May be null without a selection
        Q_UNUSED(store)
        const QImage before = frame(doc);
        QCOMPARE(at(before, 0, 0), QColor(0, 0, 255));
        QCOMPARE(merge::flatten(doc), QString());
        QVERIFY(doc.layer(corr->uid) && doc.layer(corr->uid)->correction); // Kept, still a correction
        QVERIFY(doc.layer(draft->uid) && doc.layer(draft->uid)->draft);
        QCOMPARE(at(frame(doc), 0, 0), QColor(0, 0, 255)); // The correction is not in the art
        QCOMPARE(at(frame(doc), 25, 15), at(before, 25, 15));
        // Flatten left (flattened + correction + draft) behind.
        int ordinary = 0;
        for (const Layer *l : doc.scene().layersInOrder())
            if (l->isDrawingLayer() && !l->draft && !l->correction)
                ++ordinary;
        QCOMPARE(ordinary, 1);
    }

    void mergeKeepsRetakeFlags()
    {
        Document doc;
        smallCamera(doc);
        Layer *lower = bitmapLayer(doc, QRect(-60, -30, 60, 60), QColor(255, 0, 0));
        Layer *upper = bitmapLayer(doc, QRect(-30, -30, 60, 60), QColor(0, 255, 0));
        const QString name = lower->drawingNameAt(0);
        doc.setDrawingRetake(lower->uid, name, true, 2);
        QCOMPARE(merge::mergeDown(doc, upper->uid), QString());
        const Drawing *d = doc.layer(lower->uid)->findDrawing(lower->drawingNameAt(0));
        QVERIFY(d);
        QVERIFY(d->retake);
        QCOMPARE(d->retakeRound, 2);
    }

    void mergeCancelAndRepaintsNeverSeeTheBakeState()
    {
        Document doc;
        smallCamera(doc);
        Layer *a = bitmapLayer(doc, QRect(-60, -30, 60, 60), QColor(255, 0, 0));
        Layer *b = bitmapLayer(doc, QRect(-30, -30, 60, 60), QColor(0, 255, 0));
        // Two distinct combinations so that the callback runs between renders.
        bitmapLayer(doc, QRect(-30, -30, 60, 60), QColor(0, 200, 0), 5, 9, QStringLiteral("x"), b);
        doc.modifyLayer(a->uid, QStringLiteral("look"), [](Layer &l) { l.blend = BlendMode::Multiply; });
        doc.modifyLayer(b->uid, QStringLiteral("look"), [](Layer &l) { l.clipToBelow = true; });
        const QImage before = frame(doc);
        const int steps = doc.undoStack()->index();
        int calls = 0;
        const QString r = merge::mergeDown(doc, b->uid, [&](int, int) {
            ++calls;
            // Layer state is the real one whenever the callback (event processing) runs.
            if (doc.layer(a->uid)->blend != BlendMode::Multiply || !doc.layer(b->uid)->clipToBelow)
                return false;
            return calls < 2; // Cancel on the second call
        });
        QVERIFY(calls >= 2);
        QVERIFY(!r.isEmpty());
        QCOMPARE(doc.undoStack()->index(), steps);
        QCOMPARE(doc.layer(a->uid)->blend, BlendMode::Multiply);
        QVERIFY(doc.layer(b->uid)->clipToBelow);
        QVERIFY(doc.layer(a->uid)->visible);
        QCOMPARE(maxDiff(frame(doc), before), 0);
    }

    void mergeStopsWhenTheDocumentChangesMidway()
    {
        Document doc;
        smallCamera(doc);
        Layer *a = bitmapLayer(doc, QRect(-60, -30, 60, 60), QColor(255, 0, 0));
        Layer *b = bitmapLayer(doc, QRect(-30, -30, 60, 60), QColor(0, 255, 0));
        bitmapLayer(doc, QRect(-30, -30, 60, 60), QColor(0, 200, 0), 5, 9, QStringLiteral("x"), b);
        const int layers = layerCount(doc);
        bool edited = false;
        const QString r = merge::mergeDown(doc, b->uid, [&](int, int) {
            if (!edited) {
                edited = true;
                return true;
            }
            doc.removeLayer(a->uid); // An edit slipped in
            return true;
        });
        QVERIFY(!r.isEmpty());
        QCOMPARE(layerCount(doc), layers - 1); // Only the edit; nothing merged
        QVERIFY(doc.layer(b->uid));
    }

    void correctionsAndSelectionStoresStayOutOfExports()
    {
        Document doc;
        smallCamera(doc);
        Layer *art = bitmapLayer(doc, QRect(-30, -20, 60, 40), QColor(0, 0, 255));
        Layer *corr = bitmapLayer(doc, QRect(-10, -10, 20, 20), QColor(0, 255, 0));
        art->name = QStringLiteral("ArtLayerAA");
        corr->name = QStringLiteral("CorrLayerBB");
        CorrectionInfo info;
        info.color = QColor(255, 0, 0);
        doc.modifyLayer(corr->uid, QStringLiteral("corr"), [info](Layer &l) { l.correction = info; });
        QPainterPath path;
        path.addRect(QRectF(0, 0, 20, 20));
        doc.setSelection(SelectionMask::fromPath(path, false), QStringLiteral("sel"));
        Layer *store = selectionlayer::save(doc);
        QVERIFY(store && store->selectionStore);
        store->name = QStringLiteral("StoreLayerCC");

        for (const Layer *l : doc.scene().drawingLayers())
            QVERIFY(!l->selectionStore);
        const QVector<Layer *> out = doc.scene().outputDrawingLayers();
        QVERIFY(out.contains(art));
        QVERIFY(!out.contains(corr));

        const QByteArray xd = xdts::write(doc.scene());
        QVERIFY(xd.contains("ArtLayerAA"));
        QVERIFY(!xd.contains("CorrLayerBB"));
        QVERIFY(!xd.contains("StoreLayerCC"));

        QString names;
        for (const io::psd::PsdLayer &pl : io::buildLayeredFrame(doc.scene(), 0, 8).layers)
            names += pl.name + QLatin1Char('|');
        QVERIFY(names.contains(QStringLiteral("ArtLayerAA")));
        QVERIFY(!names.contains(QStringLiteral("CorrLayerBB")));
        QVERIFY(!names.contains(QStringLiteral("StoreLayerCC")));

        // Switched into output, the correction is exported (and rendered) again.
        Scene::setIncludeCorrectionsInOutput(true);
        auto reset = qScopeGuard([] { Scene::setIncludeCorrectionsInOutput(false); });
        QVERIFY(doc.scene().outputDrawingLayers().contains(corr));
        QVERIFY(xdts::write(doc.scene()).contains("CorrLayerBB"));
        QCOMPARE(at(frame(doc), 0, 0), QColor(0, 255, 0));
    }
};

QTEST_MAIN(TestLayersCsp)
#include "tst_layers_csp.moc"
