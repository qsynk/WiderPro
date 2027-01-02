// Layers mixed with others: blend modes, clipping, masks, groups and what a
// sample costs there.

#include "PartialRepaint.h"

class TestPartialMixed : public QObject {
    Q_OBJECT

private slots:
    void mixedLayersLookTheSame_data()
    {
        QTest::addColumn<int>("what");
        const char *names[] = { "blend mode above", "current multiplies", "clipped", "clip base",
            "mask", "monochrome", "group blur", "adjustment above", "blur on another" };
        for (int i = 0; i < 9; ++i)
            QTest::addRow("%s", names[i]) << i;
    }
    void mixedLayersLookTheSame()
    {
        QFETCH(int, what);
        Document doc;
        const QVector<Uid> ids = setUp(doc, 720, 540);
        Layer *current = doc.scene().findLayer(ids[1]);
        // The front-most of the three.
        Layer *above = doc.scene().layersInOrder().first();
        if (above == current)
            above = doc.scene().layersInOrder().last();
        LayerEffect blur = LayerEffect::create(LayerEffect::Type::Blur);
        blur.params[QStringLiteral("radius")] = 9;
        switch (what) {
        case 0:
            above->blend = BlendMode::Multiply;
            break;
        case 1:
            current->blend = BlendMode::Multiply;
            break;
        case 2:
            current->clipToBelow = true;
            break;
        case 3:
            above->clipToBelow = true;
            break;
        case 4: {
            current->mask.emplace();
            BitmapCanvas &b = current->mask->art.bitmap;
            b.ensureCovers(QRectF(-100, -100, 200, 200));
            QPainter p(&b.edit());
            p.fillRect(QRectF(b.toPixel(QPointF(-40, -90)), QSizeF(80, 180)), Qt::black);
            break;
        }
        case 5:
            current->monochrome = true;
            break;
        case 6: {
            Layer *group = doc.addLayer(LayerType::Group);
            group->effects.push_back(blur);
            const Uid groupUid = group->uid;
            doc.moveLayer(ids[1], groupUid, 0);
            doc.setCurrentLayer(ids[1]);
            break;
        }
        case 7: {
            Layer *adjust = doc.addLayer(LayerType::Adjustment);
            adjust->effects.push_back(blur);
            const Uid adjustUid = adjust->uid;
            doc.moveLayer(adjustUid, doc.scene().root->uid, 0);
            doc.setCurrentLayer(ids[1]);
            break;
        }
        case 8:
            above->effects.push_back(blur);
            above->blend = BlendMode::Screen;
            break;
        }
        doc.notifyLayersChanged();
        int wrong = 0;
        const double share = stroke(doc, &wrong);
        QCOMPARE(wrong, 0);
        QVERIFY2(share < 0.4, qPrintable(QString::number(share)));
    }

    void tonesLookTheSame()
    {
        // The pattern is worked out for each pixel from its place on the page.
        for (const int toned : { 0, 1, 2 }) {
            Document doc;
            const QVector<Uid> ids = setUp(doc, 900, 700);
            for (int i = 0; i < ids.size(); ++i)
                if (i == toned || toned == 2)
                    comic::setTone(doc, ids[i], comic::Tone());
            doc.setCurrentLayer(ids[1]);
            int mismatches = 0;
            const double share = stroke(doc, &mismatches);
            QVERIFY(share >= 0);
            QCOMPARE(mismatches, 0);
            QVERIFY2(share < 0.3, qPrintable(QString::number(share)));
        }
    }

    void aSampleCostsAroundThePen()
    {
        double times[2] = {};
        for (int effect = 0; effect < 2; ++effect) {
            Document doc;
            const QVector<Uid> ids = setUp(doc, 3840, 2160);
            if (effect)
                doc.scene().findLayer(ids[1])->effects.push_back(
                    LayerEffect::create(LayerEffect::Type::Glow));
            doc.notifyLayersChanged();
            const double share = stroke(doc, nullptr, &times[effect], false);
            QVERIFY(share >= 0 && share < 0.4);
        }
        qInfo("sample on a 4K layer: plain %.2f ms, with a glow %.2f ms", times[0], times[1]);
        QVERIFY2(times[1] < wptest::perfLimitMs(8), "drawing on a layer with an effect lags");
    }
};

QTEST_MAIN(TestPartialMixed)
#include "tst_partial_mixed.moc"
