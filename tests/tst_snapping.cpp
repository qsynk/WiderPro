// Snapping to the edges, middles, points and spacings of other things while a
// selection or the corner of a shape is moved (roadmap G17).
#include "geom/Snapping.h"
#include "tools/select/SnapCollect.h"

#include "core/Document.h"

#include <QImage>
#include <QtTest>

using namespace wp;

class tst_Snapping : public QObject {
    Q_OBJECT

    static snapping::Targets boxes(std::initializer_list<QRectF> list)
    {
        snapping::Targets t;
        for (const QRectF &r : list) {
            t.addBox(r);
            t.boxes << r;
        }
        return t;
    }

private slots:
    void catchesEdgesAndMiddlesOnTheirOwn()
    {
        const auto t = boxes({ QRectF(100, 100, 40, 40) });
        // Left edge near the other's left edge, far from anything downwards.
        const auto s = snapping::snapMove(QRectF(103, 300, 20, 20), {}, t, 5);
        QCOMPARE(s.offset, QPointF(-3, 0));
        QCOMPARE(*s.x, 100.0);
        QVERIFY(!s.y);
        // Middle to middle.
        const auto m = snapping::snapMove(QRectF(300, 112, 10, 20), {}, t, 5);
        QCOMPARE(m.offset.y(), -2.0);
        // Too far: nothing.
        QCOMPARE(snapping::snapMove(QRectF(300, 300, 10, 10), {}, t, 5).offset, QPointF());
    }

    void aLineEndWinsOverEdges()
    {
        snapping::Targets t = boxes({ QRectF(0, 0, 100, 100) });
        t.points << QPointF(205, 57);
        const auto s = snapping::snapMove(QRectF(99, 50, 100, 10), { QPointF(202, 55) }, t, 6);
        QCOMPARE(s.offset, QPointF(3, 2));
        QVERIFY(s.point);
    }

    void catchesEqualGaps()
    {
        // Two boxes 30 apart; a third goes 30 after them.
        const auto t = boxes({ QRectF(0, 0, 20, 20), QRectF(50, 0, 20, 20) });
        const auto after = snapping::snapMove(QRectF(103, 5, 14, 14), {}, t, 5);
        QCOMPARE(after.offset.x(), -3.0);
        QCOMPARE(after.gaps.size(), 2);
        // Between two that are far apart: the same room on both sides.
        const auto wide = boxes({ QRectF(0, 0, 20, 20), QRectF(220, 0, 20, 20) });
        const auto mid = snapping::snapMove(QRectF(98, 2, 40, 16), {}, wide, 5);
        QCOMPARE(mid.offset.x(), 2.0);
        QCOMPARE(mid.gaps.size(), 2);
    }

    void targetsAreTheOtherThingsAndTheCamera()
    {
        Document doc;
        const Layer *layer = doc.currentLayer();
        QVERIFY(layer);
        const QString name = doc.createDrawing(layer->uid, 0);
        Drawing d = *doc.currentDrawing();
        VectorStroke line;
        line.uid = newUid();
        line.points = { StrokePoint { QPointF(10, 20) }, StrokePoint { QPointF(60, 80) } };
        VectorStroke moved = line;
        moved.uid = newUid();
        moved.points = { StrokePoint { QPointF(-300, -200) }, StrokePoint { QPointF(-250, -200) } };
        d.art[int(ArtLayer::Line)].strokes = { line, moved };
        QVERIFY(!name.isEmpty());
        doc.setDrawing(layer->uid, d, QStringLiteral("test"));

        sel::ItemSet skip;
        skip.add(ArtLayer::Line, moved.uid);
        const auto t = collectSnapTargets(doc, skip);
        QVERIFY(t.points.contains(QPointF(10, 20)));
        QVERIFY(!t.points.contains(QPointF(-300, -200)));
        QCOMPARE(t.boxes.size(), 1);
        QVERIFY(t.xs.contains(-doc.scene().width / 2.0));
        QVERIFY(t.xs.contains(0.0));

        const auto ends = snapPointsOf(doc, skip);
        QCOMPARE(ends.size(), 2);
    }

    void paintedBoundsLeaveOutEmptyPaper()
    {
        QImage img(200, 100, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QVERIFY(paintedBounds(img).isEmpty());
        img.setPixelColor(30, 40, Qt::black);
        img.setPixelColor(90, 60, Qt::black);
        QCOMPARE(paintedBounds(img), QRect(QPoint(30, 40), QPoint(90, 60)));
    }
};

QTEST_MAIN(tst_Snapping)
#include "tst_snapping.moc"
