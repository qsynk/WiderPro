#include "PerfSupport.h"
#include "TestSupport.h"

#include "geom/ShapeInbetween.h"
#include "tools/inbetween/InbetweenOps.h"

#include <QtTest>

#include <cmath>

using namespace wp;

namespace {

VectorStroke line(const QPointF &from, const QPointF &to)
{
    VectorStroke s;
    s.uid = newUid();
    for (int i = 0; i <= 10; ++i) {
        StrokePoint p;
        p.pos = from + (to - from) * i / 10.0;
        s.points << p;
    }
    return s;
}

// A figure of two arms and a head; `dx` moves it, `turn` swings the right arm.
Drawing figure(const QString &name, double dx, double turn, bool reversed = false)
{
    Drawing d;
    d.name = name;
    ArtContent &art = d.layer(ArtLayer::Line);
    const QPointF hip(dx, 0);
    const double a = turn * 3.14159265358979 / 180;
    VectorStroke left = line(hip, hip + QPointF(-100, 0));
    VectorStroke right = line(hip, hip + QPointF(100 * std::cos(a), 100 * std::sin(a)));
    FillRegion head;
    head.uid = newUid();
    head.path.addEllipse(hip + QPointF(0, -80), 30, 30);
    art.fills << head;
    if (reversed) {
        std::reverse(right.points.begin(), right.points.end());
        art.strokes << right << left;
    } else {
        art.strokes << left << right;
    }
    return d;
}

double lengthOf(const VectorStroke &s)
{
    double total = 0;
    for (int i = 1; i < s.points.size(); ++i)
        total += QLineF(s.points[i - 1].pos, s.points[i].pos).length();
    return total;
}

// The stroke whose middle is on the right of the figure at `hip`.
VectorStroke rightArm(const Drawing &d, double hip)
{
    for (const VectorStroke &s : d.layer(ArtLayer::Line).strokes)
        if (s.points[s.points.size() / 2].pos.x() > hip)
            return s;
    return {};
}

// The outline of an ellipse of `count` points, begun at `start` of the way round.
VectorStroke ellipse(const QPointF &at, double rx, double ry, int count, double start = 0, bool back = false)
{
    VectorStroke s;
    s.uid = newUid();
    s.closed = true;
    for (int i = 0; i < count; ++i) {
        const double a = 2 * 3.14159265358979 * (start + double(back ? -i : i) / count);
        StrokePoint p;
        p.pos = at + QPointF(rx * std::cos(a), ry * std::sin(a));
        s.points << p;
    }
    return s;
}

Drawing with(const VectorStroke &s)
{
    Drawing d;
    d.layer(ArtLayer::Line).strokes << s;
    return d;
}

Drawing with(const QPainterPath &path)
{
    Drawing d;
    FillRegion f;
    f.uid = newUid();
    f.path = path;
    d.layer(ArtLayer::Colour).fills << f;
    return d;
}

QRectF boxOf(const VectorStroke &s)
{
    QPolygonF all;
    for (const StrokePoint &p : s.points)
        all << p.pos;
    return all.boundingRect();
}

} // namespace

class TestInbetween : public QObject {
    Q_OBJECT

private slots:
    void pairsByPlaceNotOnlyByOrder();
    void aSwingingArmStaysAsLong();
    void correctionsAreKept();
    void easing();
    void fillsTheHoldOfTheFirstKey();
    void aChartSetsTheSpacing();
    void saysWhyItCannot();
    void aCircleBecomesAnEllipseWithoutPoints();
    void cornersStayCorners();
    void holesStayHoles();
    void aFullDrawingTakesNoTime();
};

// However the two were drawn: a wide ellipse has most of its length in the flat
// sides, and still its tip belongs to the side of the circle.
void TestInbetween::aCircleBecomesAnEllipseWithoutPoints()
{
    const QPointF from(0, 0), to(400, 60);
    for (const auto &[count, start, back] : { std::tuple(48, 0.0, false), std::tuple(70, 0.37, false), std::tuple(64, 0.6, true) }) {
        const Drawing a = with(ellipse(from, 50, 50, 48)), b = with(ellipse(to, 300, 50, count, start, back));
        for (const double t : { 0.25, 0.5, 0.75 }) {
            const Drawing d = geom::between(a, b, geom::pairShapes(a, b), t);
            const VectorStroke &s = d.layer(ArtLayer::Line).strokes.first();
            const double rx = 50 * (1 - t) + 300 * t;
            const QPointF mid = to * t;
            const QRectF box = boxOf(s);
            QVERIFY2(std::abs(box.width() - 2 * rx) < rx * 0.03 && std::abs(box.height() - 100) < 3,
                qPrintable(QString("%1 %2: %3x%4").arg(count).arg(t).arg(box.width()).arg(box.height())));
            for (const StrokePoint &p : s.points) {
                const QPointF q = p.pos - mid;
                const double r = std::hypot(q.x() / rx, q.y() / 50);
                QVERIFY2(std::abs(r - 1) < 0.045, qPrintable(QString("%1 %2: %3").arg(count).arg(t).arg(r)));
            }
        }
    }
}

void TestInbetween::cornersStayCorners()
{
    const auto box = [](double w, double h, int each) {
        VectorStroke s;
        s.uid = newUid();
        s.closed = true;
        const QPointF corner[] { { 0, 0 }, { w, 0 }, { w, h }, { 0, h } };
        for (int side = 0; side < 4; ++side)
            for (int i = 0; i < each; ++i) {
                StrokePoint p;
                p.pos = corner[side] + (corner[(side + 1) % 4] - corner[side]) * i / each;
                s.points << p;
            }
        return s;
    };
    const Drawing a = with(box(100, 100, 1)), b = with(box(500, 100, 13));
    const Drawing d = geom::between(a, b, geom::pairShapes(a, b), 0.5);
    const VectorStroke &s = d.layer(ArtLayer::Line).strokes.first();
    QCOMPARE(boxOf(s).size().toSize(), QSize(300, 100));
    for (const QPointF &corner : { QPointF(0, 0), QPointF(300, 0), QPointF(300, 100), QPointF(0, 100) }) {
        double nearest = 1e9;
        for (const StrokePoint &p : s.points)
            nearest = std::min(nearest, QLineF(p.pos, corner).length());
        QVERIFY2(nearest < 2, qPrintable(QString("%1 %2: %3").arg(corner.x()).arg(corner.y()).arg(nearest)));
    }
}

void TestInbetween::holesStayHoles()
{
    const auto ring = [](const QPointF &at, double r, bool curves) {
        QPainterPath p;
        for (const double k : { 1.0, 0.5 }) {
            QPainterPath one;
            one.addEllipse(at, r * k, r * k);
            if (curves)
                p.addPath(one);
            else
                p.addPolygon(one.toFillPolygon());
        }
        return p;
    };
    for (const bool curves : { true, false }) {
        const Drawing a = with(ring({ 0, 0 }, 40, true)), b = with(ring({ 200, 0 }, 80, curves));
        const Drawing d = geom::between(a, b, geom::pairShapes(a, b), 0.5);
        const QPainterPath &path = d.layer(ArtLayer::Colour).fills.first().path;
        QVERIFY(!path.contains(QPointF(100, 0)));
        QVERIFY(path.contains(QPointF(100 + 45, 0)) && path.contains(QPointF(100, -45)));
        QVERIFY(!path.contains(QPointF(100 + 64, 0)));
        if (curves)
            QCOMPARE(path.elementCount(), a.layer(ArtLayer::Colour).fills.first().path.elementCount());
    }
}

void TestInbetween::aFullDrawingTakesNoTime()
{
    Drawing a, b;
    for (int i = 0; i < 300; ++i) {
        const QPointF at((i % 20) * 60, (i / 20) * 60);
        a.layer(ArtLayer::Line).strokes << ellipse(at, 20, 20, 60);
        b.layer(ArtLayer::Line).strokes << ellipse(at + QPointF(30, 10), 25, 18, 71, 0.2);
    }
    const auto pairs = geom::pairShapes(a, b);
    QElapsedTimer clock;
    clock.start();
    const Drawing d = geom::between(a, b, pairs, 0.5);
    const qint64 ms = clock.elapsed();
    QCOMPARE(d.layer(ArtLayer::Line).strokes.size(), 300);
    qInfo() << "300 lines:" << ms << "ms";
    QVERIFY(ms < wptest::perfLimitMs(250));
}

void TestInbetween::pairsByPlaceNotOnlyByOrder()
{
    const Drawing a = figure(QStringLiteral("1"), 0, 0);
    const Drawing b = figure(QStringLiteral("2"), 300, 40, true);
    const QVector<geom::ShapePair> pairs = geom::pairShapes(a, b);
    QCOMPARE(pairs.size(), 3);
    for (const geom::ShapePair &p : pairs) {
        QCOMPARE(p.from.fill, p.to.fill);
        if (!p.from.fill)
            QCOMPARE(p.to.index, 1 - p.from.index); // Left stays left though listed the other way
    }
    const Drawing mid = geom::between(a, b, pairs, 0.5);
    QCOMPARE(mid.mark, DrawingMark::InBetween);
    const VectorStroke arm = rightArm(mid, 150);
    QVERIFY(std::abs(arm.points.first().pos.x() - 150) < 8 || std::abs(arm.points.last().pos.x() - 150) < 8);
    const QPointF head = mid.layer(ArtLayer::Line).fills.first().path.boundingRect().center();
    QVERIFY(QLineF(head, QPointF(150, -80)).length() < 3);
}

void TestInbetween::aSwingingArmStaysAsLong()
{
    const Drawing a = figure(QStringLiteral("1"), 0, 0), b = figure(QStringLiteral("2"), 0, 120);
    const QVector<geom::ShapePair> pairs = geom::pairShapes(a, b);
    for (const double t : { 0.25, 0.5, 0.75 }) {
        double longest = 0, shortest = 1e9;
        const Drawing mid = geom::between(a, b, pairs, t);
        for (const VectorStroke &s : mid.layer(ArtLayer::Line).strokes) {
            longest = std::max(longest, lengthOf(s));
            shortest = std::min(shortest, lengthOf(s));
        }
        QVERIFY(shortest > 96 && longest < 104);
    }
}

void TestInbetween::correctionsAreKept()
{
    const Drawing a = figure(QStringLiteral("1"), 0, 0), b = figure(QStringLiteral("2"), 0, 20);
    const geom::ShapePair swapped { { int(ArtLayer::Line), false, 0 }, { int(ArtLayer::Line), false, 1 } };
    const QVector<geom::ShapePair> pairs = geom::pairShapes(a, b, { swapped });
    QVERIFY(pairs.contains(swapped));
    QVERIFY(pairs.contains({ { int(ArtLayer::Line), false, 1 }, { int(ArtLayer::Line), false, 0 } }));
}

void TestInbetween::easing()
{
    QCOMPARE(geom::eased(geom::Ease::Even, 0.25), 0.25);
    QVERIFY(geom::eased(geom::Ease::SlowOut, 0.25) < 0.25);
    QVERIFY(geom::eased(geom::Ease::SlowIn, 0.25) > 0.25);
    QCOMPARE(geom::eased(geom::Ease::Both, 0.5), 0.5);
}

namespace {

// Key 1 held for eight frames, then key 2 to the end.
Layer *keys(Document &doc)
{
    Layer *l = doc.scene().layersInOrder().first();
    l->artMode.fill(ArtMode::Vector);
    l->drawings["1"] = figure(QStringLiteral("1"), 0, 0);
    l->drawings["2"] = figure(QStringLiteral("2"), 400, 40);
    l->exposure = QVector<QString>(doc.scene().frameCount, QStringLiteral("2"));
    for (int f = 0; f < 8; ++f)
        l->exposure[f] = QStringLiteral("1");
    return l;
}

double headAt(const Layer &l, int frame)
{
    return l.drawingAt(frame)->layer(ArtLayer::Line).fills.first().path.boundingRect().center().x();
}

} // namespace

void TestInbetween::fillsTheHoldOfTheFirstKey()
{
    Document doc;
    Layer *l = keys(doc);
    inbetween::Options options;
    options.step = 2;
    QCOMPARE(inbetween::make(doc, l->uid, 3, options), 3);
    const QStringList want { "1", "1", "1.1", "1.1", "1.2", "1.2", "1.3", "1.3", "2" };
    QCOMPARE(QStringList(l->exposure.mid(0, 9)), want);
    QVERIFY(std::abs(headAt(*l, 2) - 100) < 2);
    QVERIFY(std::abs(headAt(*l, 4) - 200) < 2);
    // Again on ones replaces them.
    options.step = 1;
    QCOMPARE(inbetween::make(doc, l->uid, 5, options), 7);
    QCOMPARE(l->drawings.size(), 9);
    doc.undoStack()->undo();
    QCOMPARE(l->drawings.size(), 5);
    doc.undoStack()->undo();
    QCOMPARE(l->drawings.size(), 2);
    QCOMPARE(l->exposure[4], QStringLiteral("1"));
}

void TestInbetween::aChartSetsTheSpacing()
{
    Document doc;
    Layer *l = keys(doc);
    l->charts << InbetweenChart { "1", "2", { 0.1, 0.2, 0.9 } };
    QCOMPARE(inbetween::make(doc, l->uid, 0, {}), 3);
    QVERIFY(std::abs(headAt(*l, 2) - 40) < 2);
    QVERIFY(std::abs(headAt(*l, 6) - 360) < 2);
}

void TestInbetween::saysWhyItCannot()
{
    Document doc;
    Layer *l = keys(doc);
    QString why;
    QCOMPARE(inbetween::make(doc, l->uid, 20, {}, &why), 0); // No later key
    QVERIFY(!why.isEmpty());
    l->exposure = QVector<QString>(doc.scene().frameCount, QStringLiteral("2"));
    l->exposure[0] = QStringLiteral("1");
    why.clear();
    QCOMPARE(inbetween::make(doc, l->uid, 0, {}, &why), 0); // No room
    QVERIFY(!why.isEmpty());
    QCOMPARE(doc.undoStack()->count(), 0);
}

QTEST_MAIN(TestInbetween)
#include "tst_inbetween.moc"
