// Fill and clean-up (roadmap G36, G37, G38, G117, G125, G189, G19, G4 for
// fills): refer-to layers and area scaling, remove dust / fill leftover /
// narrow areas, brightness to opacity, speedfill, range paint and erase,
// fills on a worker thread, and anti-overflow.

#include "TestSupport.h"
#include "app/CommandRegistry.h"
#include "core/BrushLibrary.h"
#include "core/Document.h"
#include "tools/BrushTool.h"
#include "tools/SelectionOps.h"
#include "tools/ToolRegistry.h"
#include "tools/annotate/NoteArt.h"
#include "tools/drawing/EraserTool.h"
#include "tools/drawing/PencilTool.h"
#include "tools/inkpaint/CleanUpOps.h"
#include "tools/inkpaint/FillOps.h"
#include "tools/inkpaint/PaintTool.h"
#include "tools/inkpaint/SpeedFillTool.h"

#include <QComboBox>
#include <QElapsedTimer>
#include <QFile>
#include <QPainter>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUndoStack>

#include <cmath>

using namespace wp;

namespace {

ToolEvent ev(double x, double y)
{
    ToolEvent e;
    e.stagePos = e.viewPos = QPointF(x, y);
    return e;
}

void drag(Tool &t, const QVector<QPointF> &pts)
{
    qint64 ms = 0;
    ToolEvent e = ev(pts.first().x(), pts.first().y());
    t.press(e);
    for (int i = 1; i < pts.size(); ++i) {
        e = ev(pts[i].x(), pts[i].y());
        e.timestampMs = (ms += 8);
        t.move(e);
    }
    e = ev(pts.last().x(), pts.last().y());
    e.timestampMs = ms + 8;
    t.release(e);
}

QVector<QPointF> hline(double x0, double x1, double y, double step = 10)
{
    QVector<QPointF> pts;
    for (double x = x0; x <= x1 + 1e-9; x += step)
        pts.push_back(QPointF(x, y));
    return pts;
}

void smallCamera(Document &doc)
{
    doc.scene().width = 200;
    doc.scene().height = 100;
    doc.notifyLayersChanged();
}

// A drawing layer with one bitmap (stage rectangle) exposed on every frame; it
// becomes the current layer. `paint` draws into the bitmap in pixel coordinates.
Layer *bitmapLayer(Document &doc, const QRect &rect, const QColor &fill,
    const std::function<void(QPainter &)> &paint = {})
{
    Layer *l = doc.addLayer(LayerType::Drawing);
    doc.setCurrentLayer(l->uid);
    const QString name = doc.createDrawing(l->uid, 0);
    doc.exposeDrawing(l->uid, 0, doc.scene().frameCount - 1, name);
    doc.setCurrentArtLayer(ArtLayer::Colour);
    BitmapCanvas &b = l->findDrawing(name)->layer(ArtLayer::Colour).bitmap;
    b.setImage(QImage(rect.size(), QImage::Format_ARGB32_Premultiplied));
    b.edit().fill(fill);
    b.origin = rect.topLeft();
    b.scale = 1.0;
    if (paint) {
        QPainter p(&b.edit());
        paint(p);
    }
    doc.notifyLayersChanged();
    return l;
}

// 160 x 80 ring, 10 px thick black wall, transparent inside (stage -80..80 x -40..40).
Layer *ringLayer(Document &doc, bool reference)
{
    Layer *l = bitmapLayer(doc, QRect(-80, -40, 160, 80), Qt::transparent, [](QPainter &p) {
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.fillRect(0, 0, 160, 80, Qt::black);
        p.fillRect(10, 10, 140, 60, Qt::transparent);
    });
    l->reference = reference;
    return l;
}

// A layer with no drawing at all (the cell is empty), current.
Layer *emptyLayer(Document &doc)
{
    Layer *l = doc.addLayer(LayerType::Drawing);
    doc.setCurrentLayer(l->uid);
    doc.setCurrentArtLayer(ArtLayer::Colour);
    return l;
}

int alphaAt(const BitmapCanvas &bm, double x, double y)
{
    if (bm.isNull())
        return 0;
    const QPointF p = bm.toPixel(QPointF(x + 0.5, y + 0.5));
    const int px = int(std::floor(p.x())), py = int(std::floor(p.y()));
    if (px < 0 || py < 0 || px >= bm.width() || py >= bm.height())
        return 0;
    return qAlpha(bm.image().pixel(px, py));
}

QRgb pixelAtStage(const BitmapCanvas &bm, double x, double y)
{
    const QPointF p = bm.toPixel(QPointF(x + 0.5, y + 0.5));
    return bm.image().pixel(int(std::floor(p.x())), int(std::floor(p.y())));
}

const BitmapCanvas &bitmapOf(const Layer *l, int frame = 0)
{
    return l->drawingAt(frame)->layer(ArtLayer::Colour).bitmap;
}

VectorStroke closedRect(ColorId c, const QRectF &r, double width = 4)
{
    VectorStroke s = noteart::makeStroke(
        { r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft(), r.topLeft() }, c, width, false);
    s.closed = true;
    return s;
}

} // namespace

class TestFillCleanup : public QObject {
    Q_OBJECT

    ColorId black = 0, red = 0, blue = 0;
    QTemporaryDir m_dir;

    void useColours(Document &doc)
    {
        const auto &sw = doc.scene().palettes.palettes[0].swatches;
        black = sw[0].id;
        red = sw[5].id;
        blue = sw[10].id;
        doc.setCurrentColor(red);
    }
    static int undoCount(Document &doc) { return doc.undoStack()->index(); } // Applied steps
    template <class T> void ctx(T &tool, Document &doc) { tool.setContext(&doc, nullptr, nullptr); }
    static fillops::AsyncQueue &queue() { return fillops::AsyncQueue::instance(); }

    // A vector drawing layer with `n` drawings (one per frame) that each hold the
    // given closed rectangles on the Line art; current layer, vector art.
    Layer *vectorDrawings(Document &doc, int n, const QVector<QRectF> &rects)
    {
        Layer *l = doc.addLayer(LayerType::Drawing);
        doc.setCurrentLayer(l->uid);
        for (int f = 0; f < n; ++f) {
            const QString name = doc.createDrawing(l->uid, f);
            for (const QRectF &r : rects)
                l->findDrawing(name)->layer(ArtLayer::Line).strokes.push_back(closedRect(black, r));
        }
        wptest::useVectorArt(doc);
        doc.setCurrentArtLayer(ArtLayer::Line);
        doc.setCurrentFrame(0);
        doc.notifyLayersChanged();
        return l;
    }
    static int fillCount(Layer *l, int frame)
    {
        const Drawing *d = l->drawingAt(frame);
        return d ? int(d->layer(ArtLayer::Colour).fills.size()) : -1;
    }
    static int strokeCount(Layer *l, int frame)
    {
        return int(l->drawingAt(frame)->layer(ArtLayer::Line).strokes.size());
    }

private slots:
    void initTestCase() { BrushLibrary::instance()->setUserFolder(m_dir.path()); }
    void init()
    {
        PaintTool::settings() = PaintSettings();
        PaintTool::settings().gapIndex = 0;
        SpeedFillTool::settings() = SpeedFillTool::Settings();
        queue().cancelAll();
        queue().waitIdle();
    }

    // ---- G36 / G4: refer to other layers --------------------------------------------

    void referReferenceLayerFillsOnAnEmptyLayer()
    {
        Document doc;
        smallCamera(doc);
        useColours(doc);
        Layer *ring = ringLayer(doc, true);
        const Drawing ringBefore = *ring->drawingAt(0);
        Layer *target = emptyLayer(doc);
        QVERIFY(!target->drawingAt(0));
        PaintTool::settings().referTo = 2;
        PaintToolPaint paint;
        ctx(paint, doc);
        const int steps = undoCount(doc);
        QVERIFY(paint.applyAt({ 0, 0 }));
        QCOMPARE(undoCount(doc), steps + 1); // Cell creation and fill are one step
        QVERIFY(target->drawingAt(0));
        const BitmapCanvas &bm = bitmapOf(target);
        QCOMPARE(alphaAt(bm, 0, 0), 255);
        QCOMPARE(QColor(pixelAtStage(bm, 0, 0)).red(), 0xe5);
        QCOMPARE(alphaAt(bm, -69, 0), 255); // Reaches the first pixel of the wall
        QCOMPARE(alphaAt(bm, -75, 0), 0); // ... but not further into it
        QCOMPARE(alphaAt(bm, 100, 0), 0); // Outside the ring is untouched
        // The reference layer is not changed.
        QCOMPARE(ring->drawingAt(0)->layer(ArtLayer::Colour).bitmap.image(),
            ringBefore.layer(ArtLayer::Colour).bitmap.image());
        doc.undoStack()->undo();
        QCOMPARE(undoCount(doc), steps);
        QVERIFY(!target->drawingAt(0)); // The created cell goes with it
        doc.undoStack()->redo();
        QCOMPARE(alphaAt(bitmapOf(target), 0, 0), 255);
    }

    void referToEditingLayerSeesNothingOnAnEmptyLayer()
    {
        Document doc;
        smallCamera(doc);
        useColours(doc);
        ringLayer(doc, true);
        Layer *target = emptyLayer(doc);
        PaintToolPaint paint;
        ctx(paint, doc);
        const int steps = undoCount(doc);
        QVERIFY(!paint.applyAt({ 0, 0 })); // Editing layer: no cell, nothing to fill
        QCOMPARE(undoCount(doc), steps);
        QVERIFY(!target->drawingAt(0));
    }

    void referAllVisibleAndReferenceDiffer()
    {
        Document doc;
        smallCamera(doc);
        useColours(doc);
        ringLayer(doc, false); // Not a reference layer
        Layer *target = emptyLayer(doc);
        PaintToolPaint paint;
        ctx(paint, doc);
        PaintTool::settings().referTo = 2;
        QVERIFY(!paint.applyAt({ 0, 0 })); // Reference layers: there are none, so nothing closes
        PaintTool::settings().referTo = 1;
        QVERIFY(paint.applyAt({ 0, 0 }));
        QCOMPARE(alphaAt(bitmapOf(target), 0, 0), 255);
    }

    void referOpenAreaIsRefused()
    {
        Document doc;
        smallCamera(doc);
        useColours(doc);
        ringLayer(doc, true);
        emptyLayer(doc);
        PaintTool::settings().referTo = 2;
        PaintToolPaint paint;
        ctx(paint, doc);
        const int steps = undoCount(doc);
        QVERIFY(!paint.applyAt({ 120, 0 })); // Outside the ring: reaches the work-area border
        QCOMPARE(undoCount(doc), steps);
    }

    void referDrawnOnOtherLayerIsClippedToSelection()
    {
        Document doc;
        smallCamera(doc);
        useColours(doc);
        ringLayer(doc, true);
        Layer *target = emptyLayer(doc);
        QPainterPath half;
        half.addRect(QRectF(-100, -50, 100, 100)); // Left half only
        doc.setSelection(SelectionMask::fromPath(half, false), QStringLiteral("S"));
        PaintTool::settings().referTo = 2;
        PaintToolPaint paint;
        ctx(paint, doc);
        QVERIFY(paint.applyAt({ -30, 0 }));
        const BitmapCanvas &bm = bitmapOf(target);
        QCOMPARE(alphaAt(bm, -30, 0), 255);
        QCOMPARE(alphaAt(bm, -1, 0), 255);
        QCOMPARE(alphaAt(bm, 0, 0), 0);
        QCOMPARE(alphaAt(bm, 30, 0), 0);
    }

    void areaScalingChangesTheRegion()
    {
        Document doc;
        smallCamera(doc);
        const QRectF area = selops::workArea(doc.scene());
        Layer *ring = ringLayer(doc, true);
        Q_UNUSED(ring)
        const QImage img = selops::renderRefer(doc, selops::Refer::Reference, area);
        const QPointF origin(selops::areaOrigin(area));
        auto region = [&](int scale) {
            const fillops::ReferRegion r = fillops::referRegion(img, origin, QPointF(0, 0), 24, 0, scale, 0);
            return r.mask.bounds();
        };
        QCOMPARE(region(0).width(), 142.0); // 140 interior + one pixel under the wall each side
        QCOMPARE(region(0).height(), 62.0);
        QCOMPARE(region(2).width(), 146.0);
        QCOMPARE(region(2).height(), 66.0);
        QCOMPARE(region(-2).width(), 138.0);
        QCOMPARE(region(-2).height(), 58.0);
    }

    void areaScalingRemovesTheWhiteFringeUnderAntialiasedLines()
    {
        Document doc;
        smallCamera(doc);
        useColours(doc);
        Layer *ring = bitmapLayer(doc, QRect(-100, -50, 200, 100), Qt::transparent, [](QPainter &p) {
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(QPen(Qt::black, 6));
            p.drawEllipse(QPointF(100, 50), 40, 40);
        });
        ring->reference = true;
        Layer *target = emptyLayer(doc);
        // Smallest alpha of the stack (fill under line) inside the wall's opaque core.
        auto minAlpha = [&]() {
            int worst = 255;
            const BitmapCanvas &line = bitmapOf(ring);
            const BitmapCanvas &fill = bitmapOf(target);
            for (int y = -45; y <= 45; ++y)
                for (int x = -45; x <= 45; ++x) {
                    const double d = std::hypot(x + 0.5, y + 0.5);
                    if (d > 41.5)
                        continue;
                    const double a1 = alphaAt(line, x, y) / 255.0, a2 = alphaAt(fill, x, y) / 255.0;
                    worst = std::min(worst, int(std::lround((a1 + a2 * (1 - a1)) * 255)));
                }
            return worst;
        };
        PaintTool::settings().referTo = 2;
        PaintToolPaint paint;
        ctx(paint, doc);
        PaintTool::settings().areaScale = -1; // No growth at all: the fringe stays
        QVERIFY(paint.applyAt({ 0, 0 }));
        QVERIFY2(minAlpha() < 250, "without area scaling the anti-aliased edge is not covered");
        doc.undoStack()->undo();
        PaintTool::settings().areaScale = 0; // The default: one pixel under the line
        QVERIFY(paint.applyAt({ 0, 0 }));
        QVERIFY2(minAlpha() >= 250, qPrintable(QString::number(minAlpha())));
    }

    void vectorReferFillsFromAnotherLayersLines()
    {
        Document doc;
        useColours(doc);
        Layer *lines = vectorDrawings(doc, 1, { QRectF(-100, -50, 200, 100) });
        lines->reference = true;
        Layer *target = doc.addLayer(LayerType::Drawing);
        doc.setCurrentLayer(target->uid);
        doc.setCurrentArtLayer(ArtLayer::Colour);
        wptest::useVectorArt(doc);
        const QString name = doc.createDrawing(target->uid, 0);
        QVERIFY(!name.isEmpty());
        PaintToolPaint paint;
        ctx(paint, doc);
        PaintTool::settings().referTo = 0;
        QVERIFY(!paint.applyAt({ 0, 0 })); // Own lines only: none
        PaintTool::settings().referTo = 2;
        const int steps = undoCount(doc);
        QVERIFY(paint.applyAt({ 0, 0 }));
        QCOMPARE(undoCount(doc), steps + 1);
        QCOMPARE(fillCount(target, 0), 1);
        const QPainterPath &p = target->drawingAt(0)->layer(ArtLayer::Colour).fills[0].path;
        QVERIFY(p.contains(QPointF(0, 0)));
        QVERIFY(!p.contains(QPointF(150, 0)));
    }

    void vectorAreaScalingGrowsAndShrinksTheFill()
    {
        auto widthFor = [&](int scale) {
            Document doc;
            useColours(doc);
            Layer *l = vectorDrawings(doc, 1, { QRectF(-100, -50, 200, 100) });
            doc.setCurrentArtLayer(ArtLayer::Line);
            PaintTool::settings().areaScale = scale;
            PaintToolPaint paint;
            ctx(paint, doc);
            if (!paint.applyAt({ 0, 0 }))
                return -1.0;
            return l->drawingAt(0)->layer(ArtLayer::Colour).fills[0].path.boundingRect().width();
        };
        const double base = widthFor(0), grown = widthFor(5), shrunk = widthFor(-5);
        QVERIFY(base > 0);
        QVERIFY2(std::abs((grown - base) - 10.0) < 0.6, qPrintable(QString::number(grown - base)));
        QVERIFY2(std::abs((base - shrunk) - 10.0) < 0.6, qPrintable(QString::number(base - shrunk)));
    }

    // ---- G37: dust, leftovers, narrow areas ----------------------------------------------

    void removeDustPixelFunction()
    {
        QImage img(40, 40, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.fillRect(2, 2, 3, 3, Qt::black); // 9 px speck
        p.fillRect(10, 2, 2, 1, Qt::black); // 2 px speck
        p.fillRect(14, 14, 1, 1, QColor(0, 0, 0, 40)); // Faint single pixel
        p.fillRect(20, 20, 10, 10, Qt::black); // Real art: 100 px
        p.fillRect(20, 31, 1, 1, Qt::black); // Touches the block diagonally? no: gap row
        p.end();
        QCOMPARE(cleanup::countDust(img, 9), 4); // 9 px, 2 px, faint, and the stray pixel
        QCOMPARE(cleanup::countDust(img, 2), 3);
        QCOMPARE(cleanup::removeDust(img, 9), 4);
        QCOMPARE(qAlpha(img.pixel(3, 3)), 0);
        QCOMPARE(qAlpha(img.pixel(14, 14)), 0);
        QCOMPARE(qAlpha(img.pixel(25, 25)), 255);
        QCOMPARE(cleanup::countDust(img, 9), 0);
        // 8-connected: a diagonal chain is one speck, and it counts as one.
        QImage diag(10, 10, QImage::Format_ARGB32_Premultiplied);
        diag.fill(Qt::transparent);
        for (int i = 0; i < 5; ++i)
            diag.setPixel(i, i, 0xff000000u);
        QCOMPARE(cleanup::countDust(diag, 5), 1);
        QCOMPARE(cleanup::countDust(diag, 4), 0);
    }

    void removeDustOnTheDocument()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = bitmapLayer(doc, QRect(-100, -50, 200, 100), Qt::transparent, [](QPainter &p) {
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.fillRect(20, 20, 3, 3, Qt::black); // Stage (-80,-30): left half
            p.fillRect(170, 20, 3, 3, Qt::black); // Stage (70,-30): right half
            p.fillRect(60, 60, 30, 20, Qt::black);
        });
        const int steps = undoCount(doc);
        const auto fn = [](QImage &i) { return cleanup::removeDust(i, 9); };
        // Selection on the left half: only the left speck goes.
        QPainterPath half;
        half.addRect(QRectF(-100, -50, 100, 100));
        doc.setSelection(SelectionMask::fromPath(half, false), QStringLiteral("S"));
        const int afterSelect = undoCount(doc);
        cleanup::Report r = cleanup::runOnBitmaps(doc, fillops::ApplyTo::Current, QStringLiteral("Remove Dust"), fn);
        QVERIFY(r.applied);
        QCOMPARE(undoCount(doc), afterSelect + 1);
        QCOMPARE(alphaAt(bitmapOf(l), -79, -29), 0);
        QCOMPARE(alphaAt(bitmapOf(l), 71, -29), 255);
        QCOMPARE(alphaAt(bitmapOf(l), -30, 20), 255); // The block stays
        doc.undoStack()->undo();
        QCOMPARE(alphaAt(bitmapOf(l), -79, -29), 255);
        // Nothing to do: no undo entry.
        doc.clearSelection();
        const int steps2 = undoCount(doc);
        r = cleanup::runOnBitmaps(doc, fillops::ApplyTo::Current, QStringLiteral("Remove Dust"), fn);
        QVERIFY(r.applied);
        QCOMPARE(r.items, 2);
        r = cleanup::runOnBitmaps(doc, fillops::ApplyTo::Current, QStringLiteral("Remove Dust"), fn);
        QVERIFY(!r.applied);
        QCOMPARE(undoCount(doc), steps2 + 1);
        Q_UNUSED(steps)
    }

    void cleanUpAcrossTheCellSelection()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = doc.addLayer(LayerType::Drawing);
        doc.setCurrentLayer(l->uid);
        doc.setCurrentArtLayer(ArtLayer::Colour);
        for (int f = 0; f < 3; ++f) {
            const QString name = doc.createDrawing(l->uid, f);
            BitmapCanvas &b = l->findDrawing(name)->layer(ArtLayer::Colour).bitmap;
            b.setImage(QImage(50, 50, QImage::Format_ARGB32_Premultiplied));
            b.edit().fill(Qt::transparent);
            b.origin = QPointF(0, 0);
            b.edit().setPixel(5, 5, 0xff000000u); // A one pixel speck
            b.edit().setPixel(30, 30, 0xff000000u);
            b.edit().setPixel(31, 30, 0xff000000u);
        }
        doc.setCurrentFrame(0);
        CellSelection sel;
        sel.layers = { l->uid };
        sel.from = 0;
        sel.to = 1;
        doc.setCellSelection(sel);
        const int steps = undoCount(doc);
        const cleanup::Report r = cleanup::runOnBitmaps(doc, fillops::ApplyTo::CellRange,
            QStringLiteral("Remove Dust"), [](QImage &i) { return cleanup::removeDust(i, 2); });
        QVERIFY(r.applied);
        QCOMPARE(r.drawings, 2);
        QCOMPARE(r.items, 4);
        QCOMPARE(undoCount(doc), steps + 1); // One step for both drawings
        QCOMPARE(alphaAt(bitmapOf(l, 0), 5, 5), 0);
        QCOMPARE(alphaAt(bitmapOf(l, 1), 5, 5), 0);
        QCOMPARE(alphaAt(bitmapOf(l, 2), 5, 5), 255); // Outside the selection
        doc.undoStack()->undo();
        QCOMPARE(alphaAt(bitmapOf(l, 0), 5, 5), 255);
        QCOMPARE(alphaAt(bitmapOf(l, 1), 5, 5), 255);
    }

    void fillLeftoverPixelFunction()
    {
        QImage img(60, 40, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.fillRect(2, 2, 26, 36, Qt::red);
        p.fillRect(10, 10, 4, 4, Qt::transparent); // Enclosed pinhole: 16 px
        p.fillRect(18, 2, 2, 10, Qt::transparent); // A notch that opens to the top: not enclosed
        p.fillRect(30, 2, 28, 36, Qt::blue);
        p.fillRect(36, 8, 16, 24, Qt::transparent); // Big hole: 384 px
        p.end();
        QCOMPARE(cleanup::fillLeftover(img, 20), 1);
        QCOMPARE(img.pixel(11, 11), QColor(Qt::red).rgba()); // Filled with the surrounding colour
        QCOMPARE(qAlpha(img.pixel(18, 5)), 0); // The notch is open (touches the red edge but not enclosed)
        QCOMPARE(qAlpha(img.pixel(40, 15)), 0); // Too big for the limit
        QCOMPARE(cleanup::fillLeftover(img, 20), 0);
        QCOMPARE(cleanup::fillLeftover(img, 1000), 1);
        QCOMPARE(img.pixel(40, 15), QColor(Qt::blue).rgba());
    }

    void narrowAreaMaskFillsThinGapsOnly()
    {
        QImage img(60, 30, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QImage region(60, 30, QImage::Format_Grayscale8);
        region.fill(0);
        for (int y = 0; y < 30; ++y) {
            img.setPixel(20, y, 0xff000000u);
            img.setPixel(23, y, 0xff000000u);
            for (int x = 0; x < 20; ++x)
                region.scanLine(y)[x] = 255;
        }
        const QImage out = fillops::narrowFillMask(img, region, 6);
        for (int y = 5; y < 25; ++y) {
            QCOMPARE(int(out.constScanLine(y)[21]), 255); // The 2 px sliver
            QCOMPARE(int(out.constScanLine(y)[22]), 255);
            QCOMPARE(int(out.constScanLine(y)[20]), 0); // The line itself
            QCOMPARE(int(out.constScanLine(y)[40]), 0); // The wide area
            QCOMPARE(int(out.constScanLine(y)[5]), 255); // Region kept
        }
        // Without the option nothing is added.
        QCOMPARE(fillops::narrowFillMask(img, region, 0), region);
    }

    void narrowAreaOptionOnABitmapFill()
    {
        auto run = [&](int narrow) {
            Document doc;
            smallCamera(doc);
            useColours(doc);
            Layer *l = bitmapLayer(doc, QRect(-30, -15, 60, 30), Qt::transparent, [](QPainter &p) {
                p.setCompositionMode(QPainter::CompositionMode_Source);
                p.fillRect(0, 0, 60, 30, Qt::black);
                p.fillRect(1, 1, 19, 28, Qt::transparent); // A
                p.fillRect(21, 1, 2, 28, Qt::transparent); // Thin sliver S
                p.fillRect(24, 1, 35, 28, Qt::transparent); // B
            });
            PaintTool::settings().narrow = narrow;
            PaintToolPaint paint;
            ctx(paint, doc);
            // Not inside Q_ASSERT: release builds (CI) compile that out.
            if (!paint.applyAt({ -20, 0 }))
                return QVector<int> { -1, -1, -1, -1 };
            const BitmapCanvas &bm = bitmapOf(l);
            return QVector<int> { alphaAt(bm, -20, 0), alphaAt(bm, -9, 0), alphaAt(bm, -8, 0),
                alphaAt(bm, 10, 0) };
        };
        // Stage x = pixel - 30: A = -29..-11, S = -9..-8, B = -6..28.
        const QVector<int> plain = run(0), narrow = run(6);
        QCOMPARE(plain[0], 255);
        QCOMPARE(plain[1], 0);
        QCOMPARE(plain[2], 0);
        QCOMPARE(narrow[0], 255);
        QCOMPARE(narrow[1], 255);
        QCOMPARE(narrow[2], 255);
        QCOMPARE(narrow[3], 0); // The wide zone is not filled
    }

    // ---- G38: brightness to opacity -------------------------------------------------------

    void brightnessToOpacityPixels()
    {
        QImage img(4, 1, QImage::Format_ARGB32_Premultiplied);
        img.setPixel(0, 0, 0xff000000u); // Black
        img.setPixel(1, 0, 0xffffffffu); // White
        img.setPixel(2, 0, 0xff808080u); // Mid grey
        img.setPixel(3, 0, qPremultiply(qRgba(255, 0, 0, 128))); // Half transparent red
        QImage keep = img;
        cleanup::BrightnessOptions o;
        o.colour = QColor(0, 0, 255);
        QVERIFY(cleanup::brightnessToOpacity(img, o));
        QCOMPARE(qAlpha(img.pixel(0, 0)), 255);
        QCOMPARE(qAlpha(img.pixel(1, 0)), 0);
        QCOMPARE(qAlpha(img.pixel(2, 0)), 127);
        QCOMPARE(QColor(qUnpremultiply(img.pixel(0, 0))).blue(), 255); // Painted in the chosen colour
        QCOMPARE(QColor(qUnpremultiply(img.pixel(0, 0))).red(), 0);
        // Red luminance 76: opacity (255-76)/255 of its own 128.
        QCOMPARE(qAlpha(img.pixel(3, 0)), int(std::lround(128 * (255 - 76) / 255.0)));
        // Keep the colours.
        o.keepColour = true;
        QVERIFY(cleanup::brightnessToOpacity(keep, o));
        QCOMPARE(qAlpha(keep.pixel(3, 0)), qAlpha(img.pixel(3, 0)));
        QCOMPARE(QColor(qUnpremultiply(keep.pixel(3, 0))).red(), 255);
        QCOMPARE(QColor(qUnpremultiply(keep.pixel(3, 0))).blue(), 0);
        // A lower threshold makes mid tones transparent too.
        QImage t(1, 1, QImage::Format_ARGB32_Premultiplied);
        t.setPixel(0, 0, 0xff404040u); // 64
        cleanup::BrightnessOptions low;
        low.threshold = 128;
        QVERIFY(cleanup::brightnessToOpacity(t, low));
        QCOMPARE(qAlpha(t.pixel(0, 0)), 128);
        QImage white(1, 1, QImage::Format_ARGB32_Premultiplied);
        white.setPixel(0, 0, 0xffffffffu);
        QVERIFY(cleanup::brightnessToOpacity(white, cleanup::BrightnessOptions()));
        QVERIFY(!cleanup::brightnessToOpacity(white, cleanup::BrightnessOptions())); // Already transparent
    }

    void brightnessToOpacityOnCels()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = doc.addLayer(LayerType::Drawing);
        doc.setCurrentLayer(l->uid);
        doc.setCurrentArtLayer(ArtLayer::Colour);
        for (int f = 0; f < 2; ++f) {
            const QString name = doc.createDrawing(l->uid, f);
            BitmapCanvas &b = l->findDrawing(name)->layer(ArtLayer::Colour).bitmap;
            b.setImage(QImage(4, 4, QImage::Format_ARGB32_Premultiplied));
            b.edit().fill(0xffffffffu);
            b.edit().setPixel(1, 1, 0xff000000u);
        }
        doc.setCurrentFrame(0);
        CellSelection sel;
        sel.layers = { l->uid };
        sel.from = 0;
        sel.to = 1;
        doc.setCellSelection(sel);
        const int steps = undoCount(doc);
        const cleanup::Report r = cleanup::runOnBitmaps(doc, fillops::ApplyTo::CellRange,
            QStringLiteral("Brightness"), [](QImage &i) {
                return cleanup::brightnessToOpacity(i, cleanup::BrightnessOptions()) ? 1 : 0;
            });
        QVERIFY(r.applied);
        QCOMPARE(r.drawings, 2);
        QCOMPARE(undoCount(doc), steps + 1);
        for (int f = 0; f < 2; ++f) {
            QCOMPARE(alphaAt(bitmapOf(l, f), 1, 1), 255);
            QCOMPARE(alphaAt(bitmapOf(l, f), 2, 2), 0);
        }
        doc.undoStack()->undo();
        QCOMPARE(alphaAt(bitmapOf(l, 1), 2, 2), 255);
    }

    // ---- G117: speedfill -----------------------------------------------------------------------

    void speedfillFillsTheZonesTheScribbleTouches()
    {
        Document doc;
        useColours(doc);
        Layer *l = vectorDrawings(doc, 1,
            { QRectF(-100, -40, 80, 80), QRectF(20, -40, 80, 80), QRectF(140, -40, 60, 80) });
        SpeedFillTool tool;
        ctx(tool, doc);
        const int steps = undoCount(doc);
        QVERIFY(tool.speedFill(hline(-60, 60, 0, 4)));
        QCOMPARE(undoCount(doc), steps + 1);
        QCOMPARE(fillCount(l, 0), 2); // The third square is not touched
        const auto &fills = l->drawingAt(0)->layer(ArtLayer::Colour).fills;
        QVERIFY(fills[0].path.contains(QPointF(-60, 0)));
        QVERIFY(fills[1].path.contains(QPointF(60, 0)));
        QCOMPARE(fills[0].color, red);
        doc.undoStack()->undo();
        QCOMPARE(fillCount(l, 0), 0);
        // The same scribble again fills the same two zones (not four).
        QVERIFY(tool.speedFill(hline(-60, 60, 0, 4)));
        QCOMPARE(fillCount(l, 0), 2);
        QVERIFY(!tool.speedFill(hline(-60, 60, 0, 4))); // Nothing new
    }

    void speedfillCarriesToFollowingDrawings()
    {
        Document doc;
        useColours(doc);
        Layer *l = vectorDrawings(doc, 5, { QRectF(-100, -40, 80, 80), QRectF(20, -40, 80, 80) });
        SpeedFillTool::settings().carryMode = 1;
        SpeedFillTool::settings().carryCount = 2;
        SpeedFillTool tool;
        ctx(tool, doc);
        doc.setCurrentFrame(1);
        const int steps = undoCount(doc);
        QVERIFY(tool.speedFill(hline(-60, 60, 0, 4)));
        QCOMPARE(undoCount(doc), steps + 1);
        QCOMPARE(fillCount(l, 0), 0); // Before the current drawing
        QCOMPARE(fillCount(l, 1), 2);
        QCOMPARE(fillCount(l, 2), 2);
        QCOMPARE(fillCount(l, 3), 2);
        QCOMPARE(fillCount(l, 4), 0); // Beyond the carry count
        doc.undoStack()->undo();
        QCOMPARE(fillCount(l, 2), 0);
        // Carry to the cell selection range.
        SpeedFillTool::settings().carryMode = 2;
        CellSelection sel;
        sel.layers = { l->uid };
        sel.from = 3;
        sel.to = 4;
        doc.setCellSelection(sel);
        QVERIFY(tool.speedFill(hline(-60, 60, 0, 4)));
        QCOMPARE(fillCount(l, 1), 0);
        QCOMPARE(fillCount(l, 3), 2);
        QCOMPARE(fillCount(l, 4), 2);
    }

    void speedfillOnBitmapRooms()
    {
        Document doc;
        smallCamera(doc);
        useColours(doc);
        Layer *l = bitmapLayer(doc, QRect(-100, -50, 200, 100), Qt::transparent, [](QPainter &p) {
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.fillRect(0, 0, 200, 100, Qt::black);
            p.fillRect(10, 10, 70, 80, Qt::transparent); // Room A: stage -90..-20
            p.fillRect(120, 10, 70, 80, Qt::transparent); // Room B: stage 20..90
        });
        SpeedFillTool tool;
        ctx(tool, doc);
        const int steps = undoCount(doc);
        QVERIFY(tool.speedFill(hline(-60, 60, 0, 4)));
        QCOMPARE(undoCount(doc), steps + 1);
        QCOMPARE(alphaAt(bitmapOf(l), -50, 0), 255);
        QCOMPARE(alphaAt(bitmapOf(l), 50, 0), 255);
        QCOMPARE(QColor(pixelAtStage(bitmapOf(l), 50, 0)).red(), 0xe5);
        QCOMPARE(QColor(pixelAtStage(bitmapOf(l), 0, 0)).red(), 0); // The wall stays black
    }

    // ---- G125: paint and erase over a range of cels ---------------------------------------

    void paintOverTheCellSelection()
    {
        Document doc;
        useColours(doc);
        Layer *l = vectorDrawings(doc, 3, { QRectF(-100, -50, 200, 100) });
        CellSelection sel;
        sel.layers = { l->uid };
        sel.from = 0;
        sel.to = 1;
        doc.setCellSelection(sel);
        PaintTool::settings().applyTo = int(fillops::ApplyTo::CellRange);
        PaintToolPaint paint;
        ctx(paint, doc);
        const int steps = undoCount(doc);
        QVERIFY(paint.applyAt({ 0, 0 }));
        QCOMPARE(undoCount(doc), steps + 1);
        QCOMPARE(fillCount(l, 0), 1);
        QCOMPARE(fillCount(l, 1), 1);
        QCOMPARE(fillCount(l, 2), 0);
        doc.undoStack()->undo();
        QCOMPARE(fillCount(l, 0), 0);
        QCOMPARE(fillCount(l, 1), 0);
        // All drawings is the last option and matches the old flag.
        PaintTool::settings().applyTo = int(fillops::ApplyTo::AllDrawings);
        QVERIFY(paint.applyAt({ 0, 0 }));
        QCOMPARE(fillCount(l, 2), 1);
        doc.undoStack()->undo();
        PaintTool::settings().applyTo = 0;
        PaintTool::settings().allDrawings = true;
        QCOMPARE(int(PaintTool::settings().effectiveApplyTo()), int(fillops::ApplyTo::AllDrawings));
        QVERIFY(paint.applyAt({ 0, 0 }));
        QCOMPARE(fillCount(l, 2), 1);
        // The current drawing only.
        doc.undoStack()->undo();
        PaintTool::settings().allDrawings = false;
        QVERIFY(paint.applyAt({ 0, 0 }));
        QCOMPARE(fillCount(l, 0), 1);
        QCOMPARE(fillCount(l, 1), 0);
    }

    void eraseLassoOverTheCellSelection()
    {
        Document doc;
        useColours(doc);
        Layer *l = doc.addLayer(LayerType::Drawing);
        doc.setCurrentLayer(l->uid);
        for (int f = 0; f < 3; ++f) {
            const QString n = doc.createDrawing(l->uid, f);
            l->findDrawing(n)->layer(ArtLayer::Line).strokes.push_back(
                noteart::makeStroke({ QPointF(-50, 0), QPointF(50, 0) }, black, 4, false));
        }
        wptest::useVectorArt(doc);
        doc.setCurrentArtLayer(ArtLayer::Line);
        doc.setCurrentFrame(0);
        CellSelection sel;
        sel.layers = { l->uid };
        sel.from = 0;
        sel.to = 1;
        doc.setCellSelection(sel);
        EraserTool eraser;
        ctx(eraser, doc);
        eraser.settings().applyTo = int(fillops::ApplyTo::CellRange);
        const QVector<QPointF> lasso = { { -10, -10 }, { 10, -10 }, { 10, 10 }, { -10, 10 } };
        const int steps = undoCount(doc);
        QVERIFY(eraser.eraseLasso(lasso));
        QCOMPARE(undoCount(doc), steps + 1);
        QCOMPARE(strokeCount(l, 0), 2);
        QCOMPARE(strokeCount(l, 1), 2);
        QCOMPARE(strokeCount(l, 2), 1); // Outside the range
        doc.undoStack()->undo();
        for (int f = 0; f < 3; ++f)
            QCOMPARE(strokeCount(l, f), 1);
    }

    void eraserStrokeOverAllDrawings()
    {
        Document doc;
        useColours(doc);
        Layer *l = doc.addLayer(LayerType::Drawing);
        doc.setCurrentLayer(l->uid);
        for (int f = 0; f < 3; ++f) {
            const QString n = doc.createDrawing(l->uid, f);
            l->findDrawing(n)->layer(ArtLayer::Line).strokes.push_back(
                noteart::makeStroke({ QPointF(-50, 0), QPointF(50, 0) }, black, 4, false));
        }
        wptest::useVectorArt(doc);
        doc.setCurrentArtLayer(ArtLayer::Line);
        doc.setCurrentFrame(1);
        EraserTool eraser;
        ctx(eraser, doc);
        eraser.settings().applyTo = int(fillops::ApplyTo::AllDrawings);
        eraser.settings().size = 20;
        eraser.settings().pressureSize = false;
        const int steps = undoCount(doc);
        drag(eraser, { QPointF(0, -30), QPointF(0, -10), QPointF(0, 10), QPointF(0, 30) });
        QCOMPARE(undoCount(doc), steps + 1);
        for (int f = 0; f < 3; ++f)
            QCOMPARE(strokeCount(l, f), 2);
        doc.undoStack()->undo();
        for (int f = 0; f < 3; ++f)
            QCOMPARE(strokeCount(l, f), 1);
        // Current drawing only (the default).
        eraser.settings().applyTo = 0;
        drag(eraser, { QPointF(0, -30), QPointF(0, -10), QPointF(0, 10), QPointF(0, 30) });
        QCOMPARE(strokeCount(l, 1), 2);
        QCOMPARE(strokeCount(l, 0), 1);
        QCOMPARE(strokeCount(l, 2), 1);
    }

    void eraserBitmapOverTheRange()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = doc.addLayer(LayerType::Drawing);
        doc.setCurrentLayer(l->uid);
        doc.setCurrentArtLayer(ArtLayer::Colour);
        for (int f = 0; f < 2; ++f) {
            const QString n = doc.createDrawing(l->uid, f);
            BitmapCanvas &b = l->findDrawing(n)->layer(ArtLayer::Colour).bitmap;
            b.setImage(QImage(100, 40, QImage::Format_ARGB32_Premultiplied));
            b.edit().fill(0xff000000u);
            b.origin = QPointF(-50, -20);
        }
        doc.setCurrentFrame(0);
        EraserTool eraser;
        ctx(eraser, doc);
        eraser.settings().applyTo = int(fillops::ApplyTo::AllDrawings);
        eraser.settings().size = 16;
        eraser.settings().pressureSize = false;
        eraser.settings().eraseMode = EraserTool::Lasso;
        const int steps = undoCount(doc);
        QVERIFY(eraser.eraseLasso({ { -10, -10 }, { 10, -10 }, { 10, 10 }, { -10, 10 } }));
        QCOMPARE(undoCount(doc), steps + 1);
        for (int f = 0; f < 2; ++f) {
            QCOMPARE(alphaAt(bitmapOf(l, f), 0, 0), 0);
            QCOMPARE(alphaAt(bitmapOf(l, f), 30, 0), 255);
        }
    }

    // ---- Review fixes -----------------------------------------------------------------------

    static void solid(BitmapCanvas &b, const QRect &r)
    {
        b.setImage(QImage(r.size(), QImage::Format_ARGB32_Premultiplied));
        b.edit().fill(0xff000000u);
        b.origin = r.topLeft();
        b.scale = 1.0;
    }

    void eraserRangeReachesTheSubLayerArt()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = doc.addLayer(LayerType::Drawing);
        doc.setCurrentLayer(l->uid);
        doc.setCurrentArtLayer(ArtLayer::Colour);
        const Uid sub = doc.addSubLayer(
            l->uid, QStringLiteral("S"), SubLayerDef::Role::Normal, ArtLayer::Colour, ArtMode::Bitmap);
        for (int f = 0; f < 2; ++f) {
            const QString n = doc.createDrawing(l->uid, f);
            Drawing *d = l->findDrawing(n);
            solid(d->layer(ArtLayer::Colour).bitmap, QRect(-50, -20, 100, 40));
            solid(d->subArt[sub].bitmap, QRect(-50, -20, 100, 40));
        }
        doc.setCurrentSubLayer(sub);
        doc.setCurrentFrame(0);
        EraserTool eraser;
        ctx(eraser, doc);
        eraser.settings().applyTo = int(fillops::ApplyTo::AllDrawings);
        eraser.settings().eraseMode = EraserTool::Lasso;
        QVERIFY(eraser.eraseLasso({ { -10, -10 }, { 10, -10 }, { 10, 10 }, { -10, 10 } }));
        for (int f = 0; f < 2; ++f) {
            const Drawing *d = l->drawingAt(f);
            QCOMPARE(alphaAt(d->subArt.at(sub).bitmap, 0, 0), 0);
            QCOMPARE(qAlpha(d->layer(ArtLayer::Colour).bitmap.image().pixel(50, 20)), 255);
        }
    }

    void eraserRangeInOtherArtLayersIsKeptAndClipped()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = doc.addLayer(LayerType::Drawing);
        doc.setCurrentLayer(l->uid);
        doc.setCurrentArtLayer(ArtLayer::Colour);
        for (int f = 0; f < 2; ++f) {
            const QString n = doc.createDrawing(l->uid, f);
            // Only the Line art holds pixels; the anchored Colour art is empty.
            solid(l->findDrawing(n)->layer(ArtLayer::Line).bitmap, QRect(-50, -20, 100, 40));
        }
        l->artMode.fill(ArtMode::Bitmap);
        doc.setCurrentFrame(0);
        QPainterPath r;
        r.addRect(QRectF(-100, -50, 100, 100)); // Left half only
        doc.setSelection(SelectionMask::fromPath(r, false), QStringLiteral("S"));
        EraserTool eraser;
        ctx(eraser, doc);
        eraser.settings().applyTo = int(fillops::ApplyTo::AllDrawings);
        eraser.settings().allArtLayers = true;
        eraser.settings().eraseMode = EraserTool::Lasso;
        QVERIFY(eraser.eraseLasso({ { -20, -10 }, { 20, -10 }, { 20, 10 }, { -20, 10 } }));
        const BitmapCanvas &b1 = l->drawingAt(1)->layer(ArtLayer::Line).bitmap;
        QCOMPARE(alphaAt(b1, -10, 0), 0); // Inside the selection: erased in the other drawing
        QCOMPARE(alphaAt(b1, 10, 0), 255); // Outside the selection: kept
    }

    void aFillIsDroppedAfterUndoAndANewEdit()
    {
        Document doc;
        useColours(doc);
        Layer *l = bitmapLayer(doc, QRect(-800, -500, 1600, 1000), Qt::transparent, [](QPainter &p) {
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.fillRect(0, 0, 1600, 1000, Qt::black);
            p.fillRect(10, 10, 1580, 980, Qt::transparent);
        });
        QPainterPath r;
        r.addRect(QRectF(-5, -5, 10, 10));
        doc.setSelection(SelectionMask::fromPath(r, false), QStringLiteral("S1"));
        PaintToolPaint paint;
        ctx(paint, doc);
        QVERIFY(paint.applyAtAsync({ 0, 0 }));
        // Undo + a different edit brings QUndoStack::index() back to its old value.
        doc.undoStack()->undo();
        doc.setSelection(SelectionMask::fromPath(r, false), QStringLiteral("S2"));
        const int steps = undoCount(doc);
        QVERIFY(queue().waitIdle(60000));
        QCOMPARE(undoCount(doc), steps);
        QCOMPARE(alphaAt(bitmapOf(l), 0, 0), 0);
    }

    // ---- G189: fills on a worker thread ------------------------------------------------------------

    void bigBitmapFillRunsOnAWorker()
    {
        Document doc;
        useColours(doc);
        // 3600 x 2400 px ring: the flood fill covers more than 8 million pixels.
        Layer *l = bitmapLayer(doc, QRect(-1800, -1200, 3600, 2400), Qt::transparent, [](QPainter &p) {
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.fillRect(0, 0, 3600, 2400, Qt::black);
            p.fillRect(10, 10, 3580, 2380, Qt::transparent);
        });
        PaintToolPaint paint;
        ctx(paint, doc);
        const int steps = undoCount(doc);
        QElapsedTimer timer;
        timer.start();
        QVERIFY(paint.applyAtAsync({ 0, 0 }));
        const qint64 callMs = timer.elapsed();
        QVERIFY2(callMs < 200, qPrintable(QStringLiteral("call took %1 ms").arg(callMs)));
        QVERIFY(PaintTool::fillBusy());
        QCOMPARE(undoCount(doc), steps); // Not applied yet
        // The event loop keeps running while the worker works.
        int ticks = 0;
        QTimer tick;
        tick.setInterval(5);
        connect(&tick, &QTimer::timeout, this, [&ticks]() { ++ticks; });
        tick.start();
        QVERIFY(queue().waitIdle(60000));
        tick.stop();
        QVERIFY2(ticks >= 2, qPrintable(QString::number(ticks)));
        QCOMPARE(undoCount(doc), steps + 1); // One undo step
        QCOMPARE(alphaAt(bitmapOf(l), 0, 0), 255);
        QCOMPARE(alphaAt(bitmapOf(l), 1700, 1100), 255);
        QCOMPARE(alphaAt(bitmapOf(l), -1795, 0), 255); // The wall stays
        doc.undoStack()->undo();
        QCOMPARE(alphaAt(bitmapOf(l), 0, 0), 0);
    }

    void secondClickWhileAFillRunsWaitsItsTurn()
    {
        Document doc;
        useColours(doc);
        Layer *l = bitmapLayer(doc, QRect(-1200, -800, 2400, 1600), Qt::transparent, [](QPainter &p) {
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.fillRect(0, 0, 2400, 1600, Qt::black);
            p.fillRect(10, 10, 2380, 1580, Qt::transparent);
        });
        PaintToolPaint paint;
        ctx(paint, doc);
        const int steps = undoCount(doc);
        doc.setCurrentColor(red);
        QVERIFY(paint.applyAtAsync({ 0, 0 }));
        doc.setCurrentColor(blue); // The second click keeps the colour of its own moment
        QVERIFY(paint.applyAtAsync({ 0, 0 }));
        QVERIFY(PaintTool::fillBusy());
        QVERIFY(queue().pending() >= 1);
        QVERIFY(queue().waitIdle(60000));
        QCOMPARE(undoCount(doc), steps + 2); // In order, one step each
        QCOMPARE(QColor(pixelAtStage(bitmapOf(l), 0, 0)).rgb(), doc.scene().palettes.colorOf(blue).rgb());
        doc.undoStack()->undo();
        QCOMPARE(QColor(pixelAtStage(bitmapOf(l), 0, 0)).red(), 0xe5); // The first (red) fill
    }

    void aFillIsDroppedWhenTheDocumentChangedMeanwhile()
    {
        Document doc;
        useColours(doc);
        Layer *l = bitmapLayer(doc, QRect(-800, -500, 1600, 1000), Qt::transparent, [](QPainter &p) {
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.fillRect(0, 0, 1600, 1000, Qt::black);
            p.fillRect(10, 10, 1580, 980, Qt::transparent);
        });
        PaintToolPaint paint;
        ctx(paint, doc);
        QVERIFY(paint.applyAtAsync({ 0, 0 }));
        // An undoable edit lands before the worker's result is applied.
        QPainterPath r;
        r.addRect(QRectF(-5, -5, 10, 10));
        doc.setSelection(SelectionMask::fromPath(r, false), QStringLiteral("S"));
        const int steps = undoCount(doc);
        QVERIFY(queue().waitIdle(60000));
        QCOMPARE(undoCount(doc), steps); // Dropped, nothing half applied
        QCOMPARE(alphaAt(bitmapOf(l), 0, 0), 0);
    }

    void referRenderForBigFramesAlsoRunsOnTheWorker()
    {
        Document doc; // Default 1920 x 1080 scene
        useColours(doc);
        Layer *ring = bitmapLayer(doc, QRect(-950, -530, 1900, 1060), Qt::transparent, [](QPainter &p) {
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.fillRect(0, 0, 1900, 1060, Qt::black);
            p.fillRect(8, 8, 1884, 1044, Qt::transparent);
        });
        ring->reference = true;
        Layer *target = emptyLayer(doc);
        PaintTool::settings().referTo = 2;
        PaintToolPaint paint;
        ctx(paint, doc);
        QElapsedTimer timer;
        timer.start();
        QVERIFY(paint.applyAtAsync({ 0, 0 }));
        QVERIFY2(timer.elapsed() < 200, qPrintable(QString::number(timer.elapsed())));
        QVERIFY(queue().waitIdle(60000));
        QVERIFY(target->drawingAt(0));
        QCOMPARE(alphaAt(bitmapOf(target), 900, 500), 255);
        QCOMPARE(alphaAt(bitmapOf(target), 0, 0), 255);
    }

    void vectorLassoHasNoTimeBudget()
    {
        Document doc;
        useColours(doc);
        QVector<QRectF> rects;
        for (int y = 0; y < 6; ++y)
            for (int x = 0; x < 6; ++x)
                rects.push_back(QRectF(x * 40, y * 40, 28, 28));
        Layer *l = vectorDrawings(doc, 1, rects);
        PaintToolPaint paint;
        ctx(paint, doc);
        QVERIFY(paint.applyLassoAsync({ { -10, -10 }, { 250, -10 }, { 250, 250 }, { -10, 250 } }));
        QVERIFY(queue().waitIdle(60000));
        QCOMPARE(fillCount(l, 0), 36);
    }

    void cancelDropsQueuedFills()
    {
        Document doc;
        useColours(doc);
        Layer *l = vectorDrawings(doc, 1, { QRectF(-100, -50, 200, 100) });
        PaintToolPaint paint;
        ctx(paint, doc);
        QVERIFY(paint.applyAtAsync({ 0, 0 }));
        queue().cancelAll(); // Before the result was applied
        QVERIFY(queue().waitIdle(60000));
        QCOMPARE(fillCount(l, 0), 0);
    }

    // ---- G19: anti-overflow ----------------------------------------------------------------------------

    void brushStaysInsideTheRegionUnderTheStart()
    {
        Document doc;
        smallCamera(doc);
        useColours(doc);
        ringLayer(doc, true);
        Layer *target = emptyLayer(doc);
        BrushTool brush;
        ctx(brush, doc);
        brush.setBrushSize(8);
        brush.flushPreset();
        brush.settings().stayInside = true;
        brush.settings().stayInsideRefer = 0;
        drag(brush, hline(0, 140, 0));
        const BitmapCanvas &bm = bitmapOf(target);
        QVERIFY(alphaAt(bm, 30, 0) > 0);
        QVERIFY(alphaAt(bm, 60, 0) > 0);
        QCOMPARE(alphaAt(bm, 76, 0), 0); // Inside the wall
        QCOMPARE(alphaAt(bm, 110, 0), 0); // Outside the ring
        QCOMPARE(alphaAt(bm, 140, 0), 0);
        // Without the option the stroke runs through.
        doc.undoStack()->undo();
        brush.settings().stayInside = false;
        drag(brush, hline(0, 140, 0));
        QVERIFY(alphaAt(bitmapOf(target), 110, 0) > 0);
    }

    void brushStartingOnALineOrOutsideIsNotLimited()
    {
        Document doc;
        smallCamera(doc);
        useColours(doc);
        ringLayer(doc, true);
        Layer *target = emptyLayer(doc);
        BrushTool brush;
        ctx(brush, doc);
        brush.setBrushSize(8);
        brush.flushPreset();
        brush.settings().stayInside = true;
        drag(brush, hline(75, 140, 0)); // Starts on the wall
        QVERIFY(alphaAt(bitmapOf(target), 120, 0) > 0);
        doc.undoStack()->undo();
        drag(brush, hline(100, 140, 0)); // Starts in the open area (not closed)
        QVERIFY(alphaAt(bitmapOf(target), 120, 0) > 0);
    }

    void brushAntiOverflowWithOtherVisibleLayersAndSelection()
    {
        Document doc;
        smallCamera(doc);
        useColours(doc);
        ringLayer(doc, false); // Not a reference layer, but visible
        Layer *target = emptyLayer(doc);
        BrushTool brush;
        ctx(brush, doc);
        brush.setBrushSize(8);
        brush.flushPreset();
        brush.settings().stayInside = true;
        brush.settings().stayInsideRefer = 1;
        QPainterPath half;
        half.addRect(QRectF(-100, -50, 120, 100)); // Right edge at x = 20
        doc.setSelection(SelectionMask::fromPath(half, false), QStringLiteral("S"));
        drag(brush, hline(-40, 140, 0));
        const BitmapCanvas &bm = bitmapOf(target);
        QVERIFY(alphaAt(bm, -20, 0) > 0);
        QVERIFY(alphaAt(bm, 10, 0) > 0);
        QCOMPARE(alphaAt(bm, 40, 0), 0); // Outside the selection
        QCOMPARE(alphaAt(bm, 110, 0), 0);
        // With only the reference layers there is nothing to refer to: not limited by the ring.
        doc.undoStack()->undo();
        brush.settings().stayInsideRefer = 0;
        doc.clearSelection();
        drag(brush, hline(-40, 140, 0));
        QVERIFY(alphaAt(bitmapOf(target), 110, 0) > 0);
    }

    void pencilStaysInsideToo()
    {
        Document doc;
        smallCamera(doc);
        useColours(doc);
        ringLayer(doc, true);
        Layer *target = emptyLayer(doc);
        PencilTool pencil;
        ctx(pencil, doc);
        pencil.settings().size = 4;
        pencil.settings().stayInside = true;
        drag(pencil, hline(0, 140, 0));
        const BitmapCanvas &bm = bitmapOf(target);
        QVERIFY(alphaAt(bm, 30, 0) > 0);
        QCOMPARE(alphaAt(bm, 76, 0), 0);
        QCOMPARE(alphaAt(bm, 110, 0), 0);
        doc.undoStack()->undo();
        pencil.settings().stayInside = false;
        drag(pencil, hline(0, 140, 0));
        QVERIFY(alphaAt(bitmapOf(target), 110, 0) > 0);
    }

    // ---- lock transparent pixels, undo hygiene, registration ----------------------------------------------

    void fillRespectsLockTransparentPixels()
    {
        Document doc;
        smallCamera(doc);
        useColours(doc);
        Layer *l = ringLayer(doc, false);
        doc.modifyLayer(l->uid, "lock", [](Layer &x) { x.lockAlpha = true; });
        PaintToolPaint paint;
        ctx(paint, doc);
        const int steps = undoCount(doc);
        QVERIFY(!paint.applyAt({ 0, 0 })); // Nothing may be painted on transparent pixels
        QCOMPARE(undoCount(doc), steps);
        QCOMPARE(alphaAt(bitmapOf(l), 0, 0), 0);
    }

    void noEmptyUndoEntries()
    {
        Document doc;
        useColours(doc);
        Layer *l = vectorDrawings(doc, 1, { QRectF(-100, -50, 200, 100) });
        PaintToolPaint paint;
        ctx(paint, doc);
        QVERIFY(paint.applyAt({ 0, 0 }));
        const int steps = undoCount(doc);
        QVERIFY(!paint.applyAt({ 0, 0 })); // Same colour already
        QCOMPARE(undoCount(doc), steps);
        PaintToolUnpaint unpaint;
        ctx(unpaint, doc);
        QVERIFY(unpaint.applyAt({ 0, 0 }));
        QVERIFY(!unpaint.applyAt({ 0, 0 }));
        QCOMPARE(undoCount(doc), steps + 1);
        QCOMPARE(fillCount(l, 0), 0);
    }

    void toolsAndCommandsAreRegistered()
    {
        bool tool = false;
        for (const auto &make : ToolRegistry::factories()) {
            Tool *t = make();
            tool |= t->id() == QLatin1String("speedfill");
            delete t;
        }
        QVERIFY(tool);
        QVERIFY(QFile::exists(QStringLiteral(":/icons/tools/speedfill.svg")));
        QVERIFY(QFile::exists(QStringLiteral(":/icons/tools/speedfill-active.svg")));
        QStringList ids;
        for (const CommandInfo &c : CommandRegistry::commands())
            ids << c.id;
        QVERIFY(ids.contains(QStringLiteral("drawing.cleanup.removeDust")));
        QVERIFY(ids.contains(QStringLiteral("drawing.cleanup.fillLeftover")));
        QVERIFY(ids.contains(QStringLiteral("drawing.cleanup.brightnessToOpacity")));
    }

    void optionsBarAndPropertiesStayInSync()
    {
        Document doc;
        PaintToolPaint paint;
        ctx(paint, doc);
        auto referCombo = [](QWidget *w) -> QComboBox * {
            for (QComboBox *c : w->findChildren<QComboBox *>())
                if (c->count() == 3 && c->itemText(2) == QObject::tr("Reference layers"))
                    return c;
            return nullptr;
        };
        QWidget *bar = paint.createOptionsBar(nullptr);
        QComboBox *barCombo = referCombo(bar);
        QVERIFY(barCombo);
        QSignalSpy spy(&paint, &Tool::optionsChanged);
        barCombo->setCurrentIndex(2); // Change it in the options bar ...
        emit barCombo->activated(2); // (the bar reacts to user choices)
        QCOMPARE(PaintTool::settings().referTo, 2);
        QVERIFY(spy.wait(2000)); // ... which announces it, so Tool Properties re-reads
        QWidget *form = paint.createOptionsWidget(nullptr);
        QComboBox *formCombo = referCombo(form);
        QVERIFY(formCombo);
        QCOMPARE(formCombo->currentIndex(), 2);
        spy.clear();
        formCombo->setCurrentIndex(1); // And the other way round
        QCOMPARE(PaintTool::settings().referTo, 1);
        QVERIFY(spy.wait(2000));
        QWidget *bar2 = paint.createOptionsBar(nullptr);
        QCOMPARE(referCombo(bar2)->currentIndex(), 1);
        delete bar;
        delete form;
        delete bar2;
    }
};

QTEST_MAIN(TestFillCleanup)
#include "tst_fill_cleanup.moc"
