// Pens and tablets: side buttons and the eraser end do what was chosen, each
// device can have its own curve, calibrating sets where the curve starts and
// tops out, and the Windows driver is chosen sensibly.

#include "app/Preferences.h"
#include "app/pen/HandSide.h"
#include "app/shell/ToolStrip.h"
#include "widgets/kit/Kit.h"
#include "app/pen/PenButtons.h"
#include "app/pen/PenPressureDialog.h"
#include "app/pen/TabletDriver.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "tools/ToolManager.h"
#include "tools/drawing/PencilTool.h"

#include <QApplication>
#include <QMenu>
#include <QPointingDevice>
#include <QTabletEvent>
#include <QTest>
#include <QUndoStack>

#include <memory>

using namespace wp;

namespace {

const QPointingDevice &device(const QString &name, QPointingDevice::PointerType end)
{
    static std::vector<std::unique_ptr<QPointingDevice>> made;
    for (const auto &d : made)
        if (d->name() == name && d->pointerType() == end)
            return *d;
    made.push_back(std::make_unique<QPointingDevice>(name, 10 + qint64(made.size()),
        QInputDevice::DeviceType::Stylus, end,
        QInputDevice::Capability::Position | QInputDevice::Capability::Pressure, 1, 3));
    return *made.back();
}

struct Stage {
    Document doc;
    std::unique_ptr<CanvasView> canvas;
    std::unique_ptr<ToolManager> tools;
    QString pen = QStringLiteral("Test tablet");
    QPointingDevice::PointerType end = QPointingDevice::PointerType::Pen;

    Stage()
    {
        doc.setSceneSettings(640, 360, 24, 1, Qt::white);
        doc.undoStack()->clear();
        canvas = std::make_unique<CanvasView>(&doc);
        tools = std::make_unique<ToolManager>(&doc, canvas.get());
        canvas->setToolManager(tools.get());
        canvas->resize(640, 400);
        tools->setCurrentTool(QStringLiteral("pencil"));
        qobject_cast<PencilTool *>(tools->currentTool())->settings() = PencilTool::Settings();
    }
    void send(QEvent::Type type, const QPointF &at, Qt::MouseButton button, Qt::MouseButtons buttons)
    {
        QTabletEvent e(type, &device(pen, end), at, at, type == QEvent::TabletRelease ? 0 : 0.7, 0, 0, 0, 0, 0,
            Qt::NoModifier, button, buttons);
        QApplication::sendEvent(canvas.get(), &e);
    }
    void stroke(Qt::MouseButton button = Qt::LeftButton, double y = 200)
    {
        send(QEvent::TabletPress, { 200, y }, button, button);
        for (int i = 1; i <= 10; ++i)
            send(QEvent::TabletMove, { 200.0 + 12 * i, y }, Qt::NoButton, button);
        send(QEvent::TabletRelease, { 320, y }, button, Qt::NoButton);
    }
};

} // namespace

class TestPenDevices : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        Preferences *p = Preferences::instance();
        p->settings().remove(QStringLiteral("pen"));
        p->settings().remove(QStringLiteral("penDevices"));
        p->setValue(QStringLiteral("pen/predictMs"), 0);
        p->setPenDevice(QString());
        p->setPressureCurve(ResponseCurve::linear());
    }

    void eraserEndErasesForTheStrokeOnly()
    {
        Stage s;
        s.stroke();
        QCOMPARE(s.doc.undoStack()->count(), 1);
        s.end = QPointingDevice::PointerType::Eraser;
        s.stroke();
        QCOMPARE(s.doc.undoStack()->count(), 2);
        QCOMPARE(s.tools->currentTool()->id(), QStringLiteral("pencil")); // Back again
        const auto &b = s.doc.currentDrawing()->art[int(s.doc.currentArtLayer())].bitmap;
        const QPointF mid = b.toPixel(s.canvas->mapToStage({ 260, 200 }));
        QCOMPARE(qAlpha(b.image().pixel(mid.toPoint())), 0);
    }

    void sideButtons()
    {
        using penbuttons::Action;
        using penbuttons::Part;
        Stage s;
        s.stroke();
        penbuttons::setAction(Part::Lower, Action::Undo);
        s.stroke(Qt::RightButton);
        QCOMPARE(s.doc.undoStack()->index(), 0); // Undone, nothing drawn
        QCOMPARE(s.doc.undoStack()->count(), 1);

        const QPointF before = s.canvas->mapToView({ 0, 0 });
        s.stroke(Qt::MiddleButton); // The upper button moves the page
        QCOMPARE(s.canvas->mapToView({ 0, 0 }), before + QPointF(120, 0));
        QCOMPARE(s.doc.undoStack()->count(), 1);

        penbuttons::setAction(Part::Lower, Action::Nothing);
        s.stroke(Qt::RightButton);
        QCOMPARE(s.doc.undoStack()->count(), 1);
        // The tip still draws afterwards.
        s.stroke(Qt::LeftButton, 260);
        QCOMPARE(s.doc.undoStack()->index(), 1);

        penbuttons::setAction(Part::Lower, Action::PickColour);
        s.stroke(Qt::RightButton);
        QCOMPARE(s.tools->currentTool()->id(), QStringLiteral("pencil"));
    }

    void offsetMovesTheLine()
    {
        Preferences::instance()->setPenOffset({ 0, 30 });
        Stage s;
        s.stroke(Qt::LeftButton, 170);
        const auto &b = s.doc.currentDrawing()->art[int(s.doc.currentArtLayer())].bitmap;
        const QPointF shown = b.toPixel(s.canvas->mapToStage({ 260, 200 }));
        QVERIFY(qAlpha(b.image().pixel(shown.toPoint())) > 100);
    }

    void eachDeviceItsCurve()
    {
        Preferences *p = Preferences::instance();
        p->setPenDevice(QStringLiteral("Small/tablet"));
        p->setDeviceCurveEnabled(true);
        p->setPressureCurve(pressurePresetCurve(PressurePreset::Firm));
        const double firm = p->mapPressure(0.4);
        p->setPenDevice(QStringLiteral("Screen"));
        QCOMPARE(p->mapPressure(0.4), 0.4);
        p->setPenDevice(QStringLiteral("Small/tablet"));
        QCOMPARE(p->mapPressure(0.4), firm);
        // The canvas follows the pen that is used.
        p->setPenDevice(QString());
        Stage s;
        s.pen = QStringLiteral("Small/tablet");
        s.send(QEvent::TabletMove, { 10, 10 }, Qt::NoButton, Qt::NoButton);
        QCOMPARE(p->penDevice(), s.pen);
        p->setDeviceCurveEnabled(false);
        QCOMPARE(p->mapPressure(0.4), 0.4);
    }

    void thresholdIgnoresTheLightest()
    {
        Preferences *p = Preferences::instance();
        p->setPressureThreshold(0.1);
        QCOMPARE(p->mapPressure(0.05), 0.0);
        QCOMPARE(p->mapPressure(1.0), 1.0);
        QVERIFY(qAbs(p->mapPressure(0.55) - 0.5) < 1e-9);
    }

    void calibrate()
    {
        PenPressureDialog dlg;
        dlg.startCalibration();
        dlg.addCalibrationStroke(QVector<double>(30, 0.1));
        QVERIFY(dlg.isCalibrating());
        dlg.addCalibrationStroke(QVector<double>(30, 0.12)); // Not harder: again
        QVERIFY(dlg.isCalibrating());
        dlg.addCalibrationStroke(QVector<double>(30, 0.6));
        QVERIFY(!dlg.isCalibrating());
        QCOMPARE(dlg.curve().map(0.04), 0.0);
        QVERIFY(dlg.curve().map(0.1) > 0.02 && dlg.curve().map(0.1) < 0.3);
        QCOMPARE(dlg.curve().map(0.6), 1.0);
    }

    void menusKeepClearOfTheHand()
    {
        const QRect screen(0, 0, 1000, 800);
        const QSize menu(200, 300);
        QCOMPARE(HandSide::beside({ 500, 100 }, menu, screen, false), QPoint(294, 100));
        QCOMPARE(HandSide::beside({ 500, 100 }, menu, screen, true), QPoint(506, 100));
        // At an edge it goes where there is room, and stays on the screen.
        QCOMPARE(HandSide::beside({ 50, 700 }, menu, screen, false), QPoint(56, 500));
        QCOMPARE(HandSide::beside({ 950, 100 }, menu, screen, true), QPoint(744, 100));
        // A menu opened by a pen press moves; one opened by itself does not.
        HandSide hand;
        qApp->installEventFilter(&hand);
        QMenu m;
        m.addAction(QStringLiteral("Something to do"));
        m.popup({ 400, 300 });
        QCOMPARE(m.pos(), QPoint(400, 300));
        m.close();
        QWidget target;
        QTabletEvent press(QEvent::TabletPress, &device(QStringLiteral("t"), QPointingDevice::PointerType::Pen),
            { 1, 1 }, { 400, 300 }, 0.5, 0, 0, 0, 0, 0, Qt::NoModifier, Qt::LeftButton, Qt::LeftButton);
        QApplication::sendEvent(&target, &press);
        m.popup({ 400, 300 });
        QVERIFY(m.geometry().right() < 400);
        m.close();
    }

    // A second click on the chosen tool, and so a double click on any, opens
    // its options; so does holding the pen or a finger on it.
    void toolOptionsOpenFromTheStrip()
    {
        Document doc;
        CanvasView canvas(&doc);
        ToolManager tools(&doc, &canvas);
        canvas.setToolManager(&tools);
        QWidget window;
        window.resize(600, 800);
        ToolStrip strip(&doc, &tools, &window);
        strip.resize(strip.sizeHint().width(), 780);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        kit::IconButton *brush = strip.button(QStringLiteral("brush"));
        kit::IconButton *eraser = strip.button(QStringLiteral("eraser"));
        QVERIFY(brush && eraser);
        const auto close = [&] {
            if (strip.optionsOpen())
                strip.toggleOptions();
            QTRY_VERIFY(!strip.optionsOpen());
        };
        tools.setCurrentTool(QStringLiteral("brush"));
        QTest::mouseClick(eraser, Qt::LeftButton);
        QTest::mouseClick(eraser, Qt::LeftButton);
        QVERIFY(strip.optionsOpen());
        close();
        for (kit::IconButton *button : { brush, eraser }) {
            QTest::mousePress(button, Qt::LeftButton);
            QTRY_VERIFY(strip.optionsOpen()); // Held
            QTest::mouseRelease(button, Qt::LeftButton);
            close();
        }
    }

    void driverChoice()
    {
        using tabletdriver::wintab;
        QVERIFY(wintab(QStringLiteral("wintab"), false, true));
        QVERIFY(!wintab(QStringLiteral("ink"), true, false));
        QVERIFY(wintab(QStringLiteral("auto"), true, false));
        QVERIFY(!wintab(QStringLiteral("auto"), true, true));
        QVERIFY(!wintab(QStringLiteral("auto"), false, false));
        Preferences::instance()->setUseWintab(true);
        QCOMPARE(tabletdriver::chosen(Preferences::instance()->settings()), QStringLiteral("wintab"));
    }
};

QTEST_MAIN(TestPenDevices)
#include "tst_pen_devices.moc"
