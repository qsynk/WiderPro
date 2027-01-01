#include "core/Document.h"
#include "tools/inkpaint/PaintTool.h"
#include "tools/shapes/ShapeTool.h"

#include <QKeyEvent>
#include <QTest>
#include <QUndoStack>

using namespace wp;

namespace {

void setup(Document &doc, ArtMode mode)
{
    doc.setSceneSettings(320, 240, 24, 20, Qt::white);
    Layer *layer = doc.currentLayer();
    doc.setCurrentArtLayer(ArtLayer::Line);
    layer->artMode[int(ArtLayer::Line)] = mode;
    layer->artMode[int(ArtLayer::Colour)] = mode;
    doc.exposeDrawing(layer->uid, 0, 20, doc.createDrawing(layer->uid, 0));
}

ToolEvent at(double x, double y)
{
    ToolEvent e;
    e.stagePos = QPointF(x, y);
    return e;
}

void box(Document &d, QPointF a, QPointF b)
{
    ShapeTool::settings() = ShapeSettings();
    RectangleTool r;
    r.setContext(&d, nullptr, nullptr);
    r.press(at(a.x(), a.y()));
    r.release(at(b.x(), b.y()));
}

// Is there paint (not a line) at this point, on whatever art layer?
bool painted(Document &d, QPointF p)
{
    for (int i = 0; i < kArtLayerCount; ++i) {
        ArtContent &c = d.currentDrawing()->layer(ArtLayer(i));
        for (const FillRegion &f : std::as_const(c.fills))
            if (f.path.contains(p))
                return true;
        if (c.bitmap.isNull())
            continue;
        const QPoint px = c.bitmap.toPixel(p).toPoint();
        if (c.bitmap.image.rect().contains(px) && qAlpha(c.bitmap.image.pixel(px)) > 128)
            return true;
    }
    return false;
}

void modes()
{
    QTest::addColumn<int>("mode");
    QTest::newRow("vector") << int(ArtMode::Vector);
    QTest::newRow("bitmap") << int(ArtMode::Bitmap);
}

} // namespace

class TestFillPreview : public QObject {
    Q_OBJECT

private slots:
    void init() { PaintTool::settings() = PaintSettings(); }

    void hoveringShowsTheAreaWithoutPaintingIt_data() { modes(); }
    void hoveringShowsTheAreaWithoutPaintingIt()
    {
        QFETCH(int, mode);
        Document d;
        setup(d, ArtMode(mode));
        box(d, { -60, -40 }, { 60, 40 });
        d.undoStack()->clear();
        PaintTool tool(paintops::PaintMode::Paint);
        tool.setContext(&d, nullptr, nullptr);
        tool.hover(at(0, 0));
        QTRY_VERIFY(!tool.preview().image().isNull());
        const QRectF shown(tool.preview().origin(), QSizeF(tool.preview().image().size()));
        QVERIFY(shown.contains(QPointF(0, 0)));
        QVERIFY(shown.width() < 130 && shown.width() > 100);
        QCOMPARE(d.undoStack()->count(), 0);
        QVERIFY(!painted(d, { 0, 0 }));
        tool.deactivate();
        QVERIFY(tool.preview().image().isNull());
    }

    void theDrawnShapeIsFilled_data() { modes(); }
    void theDrawnShapeIsFilled()
    {
        QFETCH(int, mode);
        Document d;
        setup(d, ArtMode(mode));
        d.undoStack()->clear();
        PaintTool tool(paintops::PaintMode::Paint);
        tool.setContext(&d, nullptr, nullptr);
        QVERIFY(tool.applyShape({ { 0, 0 }, { 80, 0 }, { 40, 60 } }));
        QVERIFY(painted(d, { 40, 20 }));
        QVERIFY(!painted(d, { 5, 50 }));
        QCOMPARE(d.undoStack()->count(), 1);
        d.undoStack()->undo();
        QVERIFY(!painted(d, { 40, 20 }));
    }

    void polygonIsClickedCornerByCorner()
    {
        Document d;
        setup(d, ArtMode::Vector);
        PaintTool::settings().drag = 2;
        PaintTool tool(paintops::PaintMode::Paint);
        tool.setContext(&d, nullptr, nullptr);
        for (const QPointF &p : { QPointF(-50, -50), QPointF(50, -50), QPointF(0, 50) }) {
            tool.press(at(p.x(), p.y()));
            tool.release(at(p.x(), p.y()));
        }
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QVERIFY(tool.keyPress(&enter));
        QTRY_VERIFY(painted(d, { 0, 0 }));
    }

    void allClosedAreasAtOnce_data() { modes(); }
    void allClosedAreasAtOnce()
    {
        QFETCH(int, mode);
        Document d;
        setup(d, ArtMode(mode));
        box(d, { -100, -40 }, { -20, 40 });
        box(d, { 20, -40 }, { 100, 40 });
        PaintTool tool(paintops::PaintMode::Paint);
        tool.setContext(&d, nullptr, nullptr);
        QVERIFY(tool.fillAllAreas());
        QVERIFY(painted(d, { -60, 0 }));
        QVERIFY(painted(d, { 60, 0 }));
        QVERIFY(!painted(d, { 0, 0 }));
    }
};

QTEST_MAIN(TestFillPreview)
#include "tst_fill_preview.moc"
