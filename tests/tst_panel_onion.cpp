#include "core/Document.h"
#include "core/OnionSkins.h"
#include "panels/onion/OnionSkinPanel.h"
#include "widgets/OptionsForm.h"

#include <QCheckBox>
#include <QComboBox>
#include <QPushButton>
#include <QTest>

using namespace wp;

class TestPanelOnion : public QObject {
    Q_OBJECT

private slots:
    void fallOffDecidesHowFartherSkinsFade()
    {
        OnionSkinSettings s;
        s.previous = 4;
        s.opacity = 0.8;
        QCOMPARE(OnionOffsetBars::effectiveOpacity(s, -3), 0.4);
        s.falloff = 0.0;
        QCOMPARE(OnionOffsetBars::effectiveOpacity(s, -3), 0.8);
    }

    void aSkinCanBeMovedAsideAndPutBack()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        OnionSkinPanel panel(ctx);
        auto *ghost = panel.findChild<QComboBox *>("onionGhost");
        auto *x = panel.findChild<SliderSpin *>("onionShiftX");
        auto *reset = panel.findChild<QPushButton *>("onionShiftReset");
        QVERIFY(ghost && x && reset);
        QCOMPARE(ghost->count(), 4); // Two before, two after
        QCOMPARE(ghost->currentData().toInt(), -1);
        QVERIFY(!reset->isEnabled());

        emit x->valueChanged(120.0);
        QCOMPARE(doc.onionSkin().shift(true, 1), QPointF(120, 0));
        QCOMPARE(doc.onionSkin().shift(false, 1), QPointF());
        QVERIFY(reset->isEnabled());

        // Another skin has its own place.
        ghost->setCurrentIndex(ghost->findData(2));
        QCOMPARE(x->value(), 0.0);

        reset->click();
        QCOMPARE(doc.onionSkin().shift(true, 1), QPointF());
    }

    void theOrderAndSwitchAreSet()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        OnionSkinPanel panel(ctx);
        panel.findChild<QCheckBox *>("onionEnabled")->click();
        QVERIFY(doc.onionSkin().enabled);
        panel.findChild<QComboBox *>("onionOrder")->setCurrentIndex(1);
        QVERIFY(doc.onionSkin().behind);
    }
};

QTEST_MAIN(TestPanelOnion)
#include "tst_panel_onion.moc"
