// Bounce and elastic curves between two keys (G157).
#include "core/EaseShapes.h"

#include <QtTest>

using namespace wp;

class tst_EaseShapes : public QObject {
    Q_OBJECT

    static AnimatedValue make(ease::Shape shape, int frames)
    {
        Keyframe a, b;
        a.frame = 0;
        a.value = 0;
        b.frame = frames;
        b.value = 100;
        AnimatedValue v;
        for (const Keyframe &k : ease::keys(a, b, shape))
            v.setKey(k);
        return v;
    }

private slots:
    void aBounceFallsAndHopsWithoutGoingThrough()
    {
        const AnimatedValue v = make(ease::Shape::Bounce, 48);
        QCOMPARE(v.valueAt(0), 0.0);
        QCOMPARE(v.valueAt(48), 100.0);
        double highestHop = 100;
        int touches = 0;
        for (int f = 1; f <= 48; ++f) {
            const double y = v.valueAt(f);
            QVERIFY2(y <= 100.001 && y >= -0.001, qPrintable(QString::number(y)));
            if (f > 18)
                highestHop = std::min(highestHop, y);
            touches += y > 99.99;
        }
        QVERIFY(touches >= 3);
        QVERIFY(highestHop > 65 && highestHop < 80);
        // Speeding up on the way down.
        QVERIFY(v.valueAt(17) - v.valueAt(13) > v.valueAt(5) - v.valueAt(1));
    }

    void elasticShootsPastAndComesToRest()
    {
        const AnimatedValue v = make(ease::Shape::Elastic, 40);
        double high = 0;
        for (int f = 0; f <= 40; ++f)
            high = std::max(high, v.valueAt(f));
        QVERIFY(high > 128 && high < 140);
        QVERIFY(v.valueAt(21) < 90);
        QCOMPARE(v.valueAt(40), 100.0);
        QVERIFY(std::abs(v.valueAt(36) - 100) < 4);
    }

    void aShortStretchStaysAsItIs()
    {
        Keyframe a, b;
        b.frame = 3;
        b.value = 5;
        QCOMPARE(ease::keys(a, b, ease::Shape::Bounce).size(), 2);
    }
};

QTEST_APPLESS_MAIN(tst_EaseShapes)
#include "tst_ease_shapes.moc"
