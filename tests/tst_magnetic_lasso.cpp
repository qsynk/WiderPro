// The magnetic lasso keeps to the edges of what is drawn, and the bar at a
// selection does the usual next steps (roadmap G18).
#include "TestSupport.h"
#include "app/shell/SelectionBar.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "geom/LiveWire.h"
#include "tools/ToolManager.h"
#include "tools/select/MagneticLassoTool.h"

#include <QPainter>
#include <QtTest>

#include <cmath>

using namespace wp;

namespace {

ToolEvent ev(const QPointF &p)
{
    ToolEvent e;
    e.stagePos = p;
    e.viewPos = p;
    return e;
}

// A raster drawing with a black square from (-100,-100) to (100,100).
void paintSquare(Document &doc)
{
    const Uid layer = doc.currentLayer()->uid;
    doc.createDrawing(layer, 0);
    Drawing d = *doc.currentDrawing();
    BitmapCanvas &bm = d.art[int(ArtLayer::Line)].bitmap;
    bm.ensureCovers(QRectF(-200, -200, 400, 400));
    QPainter p(&bm.image);
    p.setTransform(QTransform::fromScale(1 / bm.scale, 1 / bm.scale));
    p.translate(-bm.origin);
    p.fillRect(QRectF(-100, -100, 200, 200), Qt::black);
    p.end();
    doc.setDrawing(layer, d, QStringLiteral("square"));
}

int alphaAt(const Drawing &d, const QPointF &at)
{
    const BitmapCanvas &bm = d.art[int(ArtLayer::Line)].bitmap;
    const QPointF p = (at - bm.origin) / bm.scale;
    return bm.image.rect().contains(p.toPoint()) ? qAlpha(bm.image.pixel(p.toPoint())) : 0;
}

void selectRect(Document &doc, const QRectF &r)
{
    QPainterPath path;
    path.addRect(r);
    doc.setSelection(SelectionMask::fromPath(path), QStringLiteral("select"));
}

} // namespace

class tst_MagneticLasso : public QObject {
    Q_OBJECT

private slots:
    void thePathFollowsTheEdge()
    {
        QImage img(200, 200, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::white);
        QPainter p(&img);
        p.fillRect(QRect(50, 50, 100, 100), Qt::black);
        p.end();
        // Two corners of the top edge, straight and bent: it stays on the edge.
        const QVector<QPoint> way = livewire::path(img, QPoint(50, 50), QPoint(149, 149));
        QVERIFY(way.size() > 150); // Round the corner, not across the middle
        for (const QPoint &at : way)
            QVERIFY2(livewire::edgeStrength(img, at) > 0,
                qPrintable(QStringLiteral("off the edge at %1,%2").arg(at.x()).arg(at.y())));
        const QPoint pulled = livewire::nearestEdge(img, QPoint(100, 42), 12);
        QVERIFY(std::abs(pulled.y() - 50) <= 1);
        QCOMPARE(livewire::nearestEdge(img, QPoint(10, 10), 5), QPoint(10, 10));
    }

    void tracingASquareSelectsIt()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        paintSquare(doc);
        MagneticLassoTool tool;
        tool.setContext(&doc, nullptr, nullptr);
        // A careless loop, a few pixels outside the square, then let go.
        tool.press(ev({ -106, -106 }));
        for (const QPointF &at : { QPointF(-50, -108), QPointF(0, -93), QPointF(50, -107),
                 QPointF(106, -104), QPointF(108, -50), QPointF(94, 0), QPointF(107, 50),
                 QPointF(104, 106), QPointF(50, 94), QPointF(0, 108), QPointF(-50, 95),
                 QPointF(-106, 106), QPointF(-94, 50), QPointF(-108, 0), QPointF(-95, -50),
                 QPointF(-105, -100) })
            tool.move(ev(at));
        tool.release(ev({ -105, -103 }));
        QVERIFY(!tool.isTracing());
        QVERIFY(doc.hasSelection());
        const QRectF b = doc.selection().bounds();
        QVERIFY2(std::abs(b.left() + 100) <= 2 && std::abs(b.right() - 100) <= 2
                && std::abs(b.top() + 100) <= 2 && std::abs(b.bottom() - 100) <= 2,
            qPrintable(QStringLiteral("%1 %2 %3 %4").arg(b.left()).arg(b.top()).arg(b.right()).arg(b.bottom())));
        QVERIFY(doc.selection().coverageAt({ 0, 0 }) > 0.99);
    }

    void clickingSetsPointsAndBackspaceTakesThemBack()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        paintSquare(doc);
        MagneticLassoTool tool;
        tool.setContext(&doc, nullptr, nullptr);
        const auto click = [&tool](const QPointF &at) {
            tool.press(ev(at));
            tool.release(ev(at));
        };
        click({ -101, -101 });
        click({ 101, -101 });
        click({ 101, 101 });
        QVERIFY(tool.isTracing());
        const int points = int(tool.outline().size());
        QKeyEvent back(QEvent::KeyPress, Qt::Key_Backspace, Qt::NoModifier);
        tool.keyPress(&back);
        QVERIFY(tool.outline().size() < points);
        click({ 101, 101 });
        click({ -101, 101 });
        click({ -100, -100 }); // At the start: closed
        QVERIFY(!tool.isTracing());
        QVERIFY(doc.selection().coverageAt({ 0, 0 }) > 0.99);
    }

    void theBarClearsFillsAndCopies()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        paintSquare(doc);
        QWidget holder;
        CanvasView canvas(&doc, &holder);
        SelectionBar bar(&doc, &canvas, &holder);
        QVERIFY(!bar.run(QStringLiteral("fill"))); // Nothing selected

        selectRect(doc, QRectF(-100, -100, 100, 200));
        const int layers = int(doc.scene().drawingLayers().size());
        QVERIFY(bar.run(QStringLiteral("copy")));
        QCOMPARE(doc.scene().drawingLayers().size(), layers + 1);
        const Layer *copy = nullptr;
        for (const Layer *l : doc.scene().drawingLayers())
            if (l->name.endsWith(QStringLiteral("copy")))
                copy = l;
        QVERIFY(copy && copy->drawingAt(0));
        QCOMPARE(alphaAt(*copy->drawingAt(0), { -50, 0 }), 255);
        QCOMPARE(alphaAt(*copy->drawingAt(0), { 50, 0 }), 0);
        doc.undoStack()->undo();

        QVERIFY(bar.run(QStringLiteral("clear")));
        QCOMPARE(alphaAt(*doc.currentDrawing(), { -50, 0 }), 0);
        QCOMPARE(alphaAt(*doc.currentDrawing(), { 50, 0 }), 255);
        doc.undoStack()->undo();
        QCOMPARE(alphaAt(*doc.currentDrawing(), { -50, 0 }), 255);

        selectRect(doc, QRectF(120, -20, 40, 40));
        QVERIFY(bar.run(QStringLiteral("fill")));
        QCOMPARE(alphaAt(*doc.currentDrawing(), { 140, 0 }), 255);
        QCOMPARE(alphaAt(*doc.currentDrawing(), { 170, 0 }), 0);

        QVERIFY(bar.run(QStringLiteral("deselect")));
        QVERIFY(!doc.hasSelection());
    }
};

QTEST_MAIN(tst_MagneticLasso)
#include "tst_magnetic_lasso.moc"
