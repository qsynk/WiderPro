// Every effect on the layer being drawn on.

#include "PartialRepaint.h"

class TestPartialRepaint : public QObject {
    Q_OBJECT

private slots:
    void everyEffectLooksTheSame_data()
    {
        QTest::addColumn<int>("type");
        QTest::addColumn<bool>("turnedUp");
        for (LayerEffect::Type type : LayerEffect::allTypes())
            for (bool turnedUp : { false, true })
                QTest::addRow("%s%s", qPrintable(LayerEffect::typeName(type)), turnedUp ? ", turned up" : "")
                    << int(type) << turnedUp;
    }
    void everyEffectLooksTheSame()
    {
        QFETCH(int, type);
        QFETCH(bool, turnedUp);
        const auto t = LayerEffect::Type(type);
        const LayerEffect effect = turnedUp ? strong(t) : LayerEffect::create(t);
        Document doc;
        const QVector<Uid> ids = setUp(doc, 720, 540);
        doc.scene().findLayer(ids[1])->effects.push_back(effect);
        doc.notifyLayersChanged();
        // Where the whole picture is drawn at every sample, a few samples show
        // as much as many.
        const auto spill = effectSpill(effect, 1.0);
        int wrong = 0;
        const double share = stroke(doc, &wrong, nullptr, true, spill && *spill < 80 ? 30 : 4);
        QCOMPARE(wrong, 0);
        // A small effect that stays near its art costs only around the pen.
        if (spill && *spill < 40)
            QVERIFY2(share < 0.4, qPrintable(QString::number(share)));
    }

};

QTEST_MAIN(TestPartialRepaint)
#include "tst_partial_repaint.moc"
