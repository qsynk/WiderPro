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
};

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
