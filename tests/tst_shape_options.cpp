#include "core/Document.h"
#include "tools/shapes/ShapeTool.h"

#include <QKeyEvent>
#include <QTest>
#include <QUndoStack>

using namespace wp;

namespace {

void setup(Document &doc, ArtMode mode)
{
    doc.setSceneSettings(640, 480, 24, 20, Qt::white);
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

void drag(Tool &tool, QPointF from, QPointF to)
{
    tool.press(at(from.x(), from.y()));
    tool.move(at(to.x(), to.y()));
    tool.release(at(to.x(), to.y()));
}

ArtContent &art(Document &d, ArtLayer a = ArtLayer::Line) { return d.currentDrawing()->layer(a); }

} // namespace

class TestShapeOptions : public QObject {
    Q_OBJECT

private slots:
    void init() { ShapeTool::settings() = ShapeSettings(); }

    void lineFillOrBoth()
    {
        for (int paint = 0; paint < 3; ++paint) {
            Document d;
            setup(d, ArtMode::Vector);
            ShapeTool::settings().autoFill = paint != 0;
            ShapeTool::settings().outline = paint != 1;
            RectangleTool tool;
            tool.setContext(&d, nullptr, nullptr);
            drag(tool, { -50, -40 }, { 50, 40 });
            QCOMPARE(art(d).strokes.size(), paint == 1 ? 0 : 1);
            const auto &fills = art(d, ArtLayer::Colour).fills;
            QCOMPARE(fills.size(), paint == 0 ? 0 : 1);
            if (paint)
                QCOMPARE(fills.first().color,
                    paint == 1 ? d.currentColor() : d.secondaryColor());
        }
    }

    void roundAndBevelledCorners()
    {
        RectangleTool tool;
        ShapeTool::settings().cornerSize = 10;
        ShapeTool::settings().corner = 1;
        QCOMPARE(tool.build({ 0, 0 }, { 100, 60 }, {}).points.size(), 8);
        ShapeTool::settings().corner = 2;
        const auto round = tool.build({ 0, 0 }, { 100, 60 }, {});
        QVERIFY(!round.points.contains(QPointF(0, 0)));
        QVERIFY(round.points.size() > 40);
    }

    void polygonHasItsSides()
    {
        PolygonTool tool;
        ShapeTool::settings().sides = 6;
        const auto g = tool.build({ 0, 0 }, { 100, 100 }, Qt::AltModifier);
        QCOMPARE(g.points.size(), 6);
        QVERIFY(g.closed);
        for (const QPointF &p : g.points)
            QVERIFY(std::abs(QLineF(QPointF(0, 0), p).length() - 100) < 0.01);
    }

    void taperedEndsAreThin()
    {
        Document d;
        setup(d, ArtMode::Vector);
        ShapeTool::settings().cap = 3;
        LineTool tool;
        tool.setContext(&d, nullptr, nullptr);
        drag(tool, { -100, 0 }, { 100, 0 });
        const auto &s = art(d).strokes.first();
        QCOMPARE(s.points.first().pressure, 0.f);
        QCOMPARE(s.points.last().pressure, 0.f);
        QCOMPARE(s.points.at(s.points.size() / 2).pressure, 1.f);
        QCOMPARE(s.minWidth, 0.f);
    }

    void curveBendsWhereClicked()
    {
        for (int bends = 1; bends <= 2; ++bends) {
            Document d;
            setup(d, ArtMode::Vector);
            d.undoStack()->clear();
            ShapeTool::settings().controls = bends;
            CurveTool tool;
            tool.setContext(&d, nullptr, nullptr);
            drag(tool, { -100, 0 }, { 100, 0 });
            for (int i = 0; i < bends; ++i) {
                QVERIFY(art(d).strokes.isEmpty());
                tool.hover(at(0, -80));
                QVERIFY(tool.geometry().points.at(32).y() < -20);
                drag(tool, { 0, -80 }, { 0, -80 });
            }
            QCOMPARE(art(d).strokes.size(), 1);
            QCOMPARE(d.undoStack()->count(), 1);
        }
    }
};

QTEST_MAIN(TestShapeOptions)
#include "tst_shape_options.moc"
