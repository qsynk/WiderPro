#include "core/Document.h"
#include "tools/BrushTool.h"
#include "tools/drawing/HoldShape.h"

#include <QtTest>

#include <cmath>

using namespace wp;
using holdshape::Kind;

namespace {

constexpr double kPi = 3.14159265358979323846;

// A polyline through the corners, drawn with a slightly shaky hand.
QVector<QPointF> shaky(const QVector<QPointF> &corners, double wobble = 1.5)
{
    QVector<QPointF> out;
    int n = 0;
    for (int i = 1; i < corners.size(); ++i)
        for (int k = 0; k < 30; ++k, ++n) {
            const QPointF p = corners[i - 1] + (corners[i] - corners[i - 1]) * (k / 30.0);
            out.push_back(p + QPointF(std::sin(n * 1.7), std::cos(n * 2.3)) * wobble);
        }
    out.push_back(corners.last());
    return out;
}

QVector<QPointF> arc(double rx, double ry, double from, double to)
{
    QVector<QPointF> out;
    for (int i = 0; i <= 90; ++i) {
        const double a = from + (to - from) * i / 90;
        out.push_back(QPointF(rx * std::cos(a), ry * std::sin(a))
            + QPointF(std::sin(i * 1.3), std::cos(i * 2.1)));
    }
    return out;
}

void setup(Document &doc, ArtMode mode)
{
    doc.setSceneSettings(640, 480, 24, 20, Qt::white);
    Layer *layer = doc.currentLayer();
    doc.setCurrentArtLayer(ArtLayer::Line);
    layer->artMode[int(ArtLayer::Line)] = mode;
    doc.exposeDrawing(layer->uid, 0, 20, doc.createDrawing(layer->uid, 0));
}

ToolEvent eventAt(double x, double y)
{
    ToolEvent e;
    e.stagePos = QPointF(x, y);
    return e;
}

ArtContent &art(Document &d) { return d.currentDrawing()->layer(ArtLayer::Line); }

} // namespace

class TestHoldShape : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { holdshape::setHoldTimeMs(200); }
    void cleanupTestCase() { holdshape::setHoldTimeMs(550); }

    void shapes_data()
    {
        QTest::addColumn<QVector<QPointF>>("points");
        QTest::addColumn<int>("kind");
        QTest::newRow("line") << shaky({ { 0, 0 }, { 300, 90 } }) << int(Kind::Line);
        QTest::newRow("arc") << arc(150, 150, 0, kPi * 0.8) << int(Kind::Arc);
        QTest::newRow("roof") << shaky({ { 0, 100 }, { 100, 0 }, { 200, 100 } }) << int(Kind::Corners);
        QTest::newRow("circle") << arc(100, 100, 0, kPi * 2) << int(Kind::Ellipse);
        QTest::newRow("ellipse") << arc(160, 70, 0.4, 0.4 + kPi * 2) << int(Kind::Ellipse);
        QTest::newRow("rectangle")
            << shaky({ { 0, 0 }, { 220, 4 }, { 216, 130 }, { -3, 126 }, { 2, 3 } })
            << int(Kind::Rectangle);
        QTest::newRow("triangle")
            << shaky({ { 0, 160 }, { 100, 0 }, { 210, 160 }, { 3, 158 } }) << int(Kind::Polygon);
        QVector<QPointF> wave;
        for (int i = 0; i <= 200; ++i)
            wave.push_back({ i * 2.0, 45 * std::sin(i * 0.1) });
        QTest::newRow("wave") << wave << int(Kind::None);
    }
    void shapes()
    {
        QFETCH(QVector<QPointF>, points);
        QFETCH(int, kind);
        QCOMPARE(holdshape::kindName(holdshape::fit(points).kind),
            holdshape::kindName(Kind(kind)));
    }

    void rectangleHasTrueCorners()
    {
        const auto fit = holdshape::fit(
            shaky({ { 0, 0 }, { 220, 4 }, { 216, 130 }, { -3, 126 }, { 2, 3 } }));
        QVERIFY(fit.closed);
        // Level, because it was drawn nearly level: every point lies on the box.
        QRectF box(fit.points.first(), QSizeF(0, 0));
        for (const QPointF &p : fit.points) {
            box.setLeft(std::min(box.left(), p.x()));
            box.setRight(std::max(box.right(), p.x()));
            box.setTop(std::min(box.top(), p.y()));
            box.setBottom(std::max(box.bottom(), p.y()));
        }
        for (const QPointF &p : fit.points)
            QVERIFY(std::min({ p.x() - box.left(), box.right() - p.x(), p.y() - box.top(),
                        box.bottom() - p.y() })
                < 0.01);
    }

    void brushHoldsAndScales()
    {
        for (ArtMode mode : { ArtMode::Vector, ArtMode::Bitmap }) {
            Document d;
            setup(d, mode);
            BrushTool tool;
            tool.setContext(&d, nullptr, nullptr);
            tool.press(eventAt(0, 0));
            for (int i = 1; i <= 20; ++i)
                tool.move(eventAt(i * 5, std::sin(i) * 1.5));
            QTRY_VERIFY(tool.isShapeHeld());
            // Still down: moving away from the start stretches the line.
            tool.move(eventAt(200, 0));
            tool.release(eventAt(200, 0));
            const ArtContent &content = art(d);
            if (mode == ArtMode::Vector) {
                QCOMPARE(content.strokes.size(), 1);
                const auto &pts = content.strokes.first().points;
                QVERIFY(std::abs(pts.last().pos.x() - 200) < 3);
                for (const auto &p : pts)
                    QVERIFY(std::abs(p.pos.y()) < 0.5);
            } else {
                const QRectF painted = content.bitmap.bounds();
                QVERIFY(painted.right() > 190);
            }
            d.undoStack()->undo();
            QVERIFY(art(d).strokes.isEmpty());
        }
    }

    void movingOnKeepsTheStroke()
    {
        Document d;
        setup(d, ArtMode::Vector);
        BrushTool tool;
        tool.setContext(&d, nullptr, nullptr);
        tool.press(eventAt(0, 0));
        for (int i = 1; i <= 8; ++i) {
            QTest::qWait(60);
            tool.move(eventAt(i * 20, (i % 2) * 40));
        }
        QVERIFY(!tool.isShapeHeld());
        tool.cancel();
    }
};

QTEST_MAIN(TestHoldShape)
#include "tst_hold_shape.moc"
