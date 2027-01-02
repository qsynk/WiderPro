// Shift takes ten steps in number fields (G205) and a selected area of pixels
// outlives a look round with another tool (G197).
#include "app/SpinSteps.h"
#include "core/Document.h"
#include "tools/select/SelectTool.h"
#include "widgets/kit/Kit.h"

#include <QDoubleSpinBox>
#include <QPainter>
#include <QtTest>

using namespace wp;

class tst_SmallComforts : public QObject {
    Q_OBJECT

private slots:
    void shiftStepsByTen()
    {
        SpinSteps steps;
        QDoubleSpinBox box;
        box.setRange(0, 100);
        box.setValue(30);
        box.installEventFilter(&steps);
        QTest::keyClick(&box, Qt::Key_Up, Qt::ShiftModifier);
        QCOMPARE(box.value(), 40.0);
        QTest::keyClick(&box, Qt::Key_Down);
        QCOMPARE(box.value(), 39.0);

        kit::SliderBar bar(QStringLiteral("Size"), 0, 100, 30, 0);
        QTest::keyClick(&bar, Qt::Key_Up, Qt::ShiftModifier);
        QCOMPARE(bar.value(), 40.0);
    }

    void draggingOffTheRowIsFiner()
    {
        const auto moved = [](int y) {
            kit::SliderBar bar(QStringLiteral("Size"), 0, 1000, 0, 0);
            bar.resize(220, bar.sizeHint().height());
            const auto send = [&bar](QEvent::Type type, const QPointF &at, Qt::MouseButtons held) {
                QMouseEvent e(type, at, at, Qt::LeftButton, held, Qt::NoModifier);
                QCoreApplication::sendEvent(&bar, &e);
            };
            const double row = bar.height() / 2.0;
            send(QEvent::MouseButtonPress, { 40, row }, Qt::LeftButton);
            send(QEvent::MouseMove, { 50, row + y }, Qt::LeftButton);
            send(QEvent::MouseMove, { 90, row + y }, Qt::LeftButton);
            const double value = bar.value();
            send(QEvent::MouseButtonRelease, { 90, row + y }, Qt::NoButton);
            return value;
        };
        const double on = moved(0), off = moved(150);
        QVERIFY2(off > 0 && off < on / 2, qPrintable(QStringLiteral("%1 %2").arg(on).arg(off)));
    }

    void theAreaStaysWhileAnotherToolLooksRound()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        const Uid layer = doc.currentLayer()->uid;
        doc.createDrawing(layer, 0);
        SelectTool tool;
        tool.setContext(&doc, nullptr, nullptr);
        tool.activate();
        QPainterPath area;
        area.addRect(0, 0, 50, 50);
        tool.selectInArea(area);
        QVERIFY(tool.hasBitmapRegion());
        tool.deactivate();
        tool.activate();
        QVERIFY(tool.hasBitmapRegion());
    }
};

QTEST_MAIN(tst_SmallComforts)
#include "tst_small_comforts.moc"
