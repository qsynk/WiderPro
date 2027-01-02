// Fingers on the canvas: one draws, two move, zoom and turn, taps undo and
// redo, a held finger picks the colour, the palm is ignored near the pen, and
// no gesture leaves a dot.

#include "app/Preferences.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "tools/ToolManager.h"
#include "tools/drawing/PencilTool.h"

#include <QApplication>
#include <QLineF>
#include <QPointingDevice>
#include <QTabletEvent>
#include <QTest>
#include <QUndoStack>
#include <QtMath>

#include <memory>

using namespace wp;

namespace {

QPointingDevice *screen()
{
    static QPointingDevice *device = QTest::createTouchDevice();
    return device;
}

struct Stage {
    Document doc;
    std::unique_ptr<CanvasView> canvas;
    std::unique_ptr<ToolManager> tools;

    Stage()
    {
        doc.setSceneSettings(640, 360, 24, 1, Qt::white);
        doc.undoStack()->clear();
        canvas = std::make_unique<CanvasView>(&doc);
        tools = std::make_unique<ToolManager>(&doc, canvas.get());
        canvas->setToolManager(tools.get());
        canvas->resize(800, 600);
        canvas->show();
        tools->setCurrentTool(QStringLiteral("pencil"));
        qobject_cast<PencilTool *>(tools->currentTool())->settings() = PencilTool::Settings();
        canvas->setZoom(1);
    }
    QTest::QTouchEventWidgetSequence touch()
    {
        return QTest::touchEvent(canvas.get(), screen(), false);
    }
    int strokes() { return doc.undoStack()->index(); }
    void oneFingerLine(int y = 300)
    {
        auto t = touch();
        t.press(0, { 300, y }, canvas.get()).commit();
        for (int i = 1; i <= 10; ++i)
            t.move(0, { 300 + 10 * i, y }, canvas.get()).commit();
        t.release(0, { 400, y }, canvas.get()).commit();
    }
    void tap(int fingers)
    {
        auto t = touch();
        for (int i = 0; i < fingers; ++i) {
            for (int k = 0; k < i; ++k)
                t.stationary(k);
            t.press(i, { 300 + 80 * i, 300 }, canvas.get()).commit();
        }
        for (int i = 0; i < fingers; ++i)
            t.release(i, { 300 + 80 * i, 300 }, canvas.get());
        t.commit();
    }
    // Two fingers from one pair of places to another, in steps.
    void two(QPointF a, QPointF b, QPointF toA, QPointF toB)
    {
        auto t = touch();
        t.press(0, a.toPoint(), canvas.get()).commit();
        t.stationary(0).press(1, b.toPoint(), canvas.get()).commit();
        for (int i = 1; i <= 20; ++i)
            t.move(0, (a + (toA - a) * i / 20.0).toPoint(), canvas.get())
                .move(1, (b + (toB - b) * i / 20.0).toPoint(), canvas.get())
                .commit();
        t.release(0, toA.toPoint(), canvas.get()).release(1, toB.toPoint(), canvas.get()).commit();
    }
};

} // namespace

class TestTouch : public QObject {
    Q_OBJECT

private slots:
    void init() { Preferences::instance()->settings().remove(QStringLiteral("touch")); }

    void oneFingerDrawsTheWholeLine()
    {
        Stage s;
        s.oneFingerLine();
        QCOMPARE(s.strokes(), 1);
        // From where the finger came down, not from where it was clearly a line.
        const auto &b = s.doc.currentDrawing()->art[int(s.doc.currentArtLayer())].bitmap;
        const QPointF start = b.toPixel(s.canvas->mapToStage({ 301, 300 }));
        QVERIFY(qAlpha(b.image().pixel(start.toPoint())) > 100);
    }

    void oneFingerMovesThePageWhenChosen()
    {
        Preferences::instance()->setValue(QStringLiteral("touch/oneFinger"), QStringLiteral("move"));
        Stage s;
        const QPointF before = s.canvas->mapToView({ 0, 0 });
        s.oneFingerLine();
        QCOMPARE(s.strokes(), 0);
        QVERIFY(QLineF(s.canvas->mapToView({ 0, 0 }), before + QPointF(100, 0)).length() < 1);
        s.tap(1);
        QCOMPARE(s.strokes(), 0); // No dot either
    }

    void twoFingersMoveAndZoom()
    {
        Stage s;
        const QPointF held = s.canvas->mapToStage({ 400, 300 });
        s.two({ 350, 300 }, { 450, 300 }, { 300, 340 }, { 500, 340 });
        QCOMPARE(s.strokes(), 0);
        QVERIFY(!s.doc.currentDrawing()); // Not a dot
        QVERIFY(std::abs(s.canvas->zoom() - 2) < 0.03);
        QVERIFY(QLineF(s.canvas->mapToView(held), QPointF(400, 340)).length() < 3);
        QCOMPARE(s.canvas->rotation(), 0.0);
    }

    void turningSnapsUprightAndSideways()
    {
        Stage s;
        // A quarter turn, a few degrees short: sideways.
        const QPointF c(400, 300);
        const auto at = [&](double degrees) {
            return c + QPointF(std::cos(qDegreesToRadians(degrees)), std::sin(qDegreesToRadians(degrees))) * 120;
        };
        auto t = s.touch();
        t.press(0, at(0).toPoint(), s.canvas.get()).commit();
        t.stationary(0).press(1, at(180).toPoint(), s.canvas.get()).commit();
        for (int a = 2; a <= 100; a += 2)
            t.move(0, at(a).toPoint(), s.canvas.get()).move(1, at(180 + a).toPoint(), s.canvas.get()).commit();
        // The first degrees only tell that a turn is meant.
        t.release(0, at(100).toPoint(), s.canvas.get()).release(1, at(280).toPoint(), s.canvas.get()).commit();
        QCOMPARE(s.canvas->rotation(), 90.0);
    }

    void tapsUndoAndRedo()
    {
        Stage s;
        s.oneFingerLine(200);
        s.oneFingerLine(300);
        QCOMPARE(s.strokes(), 2);
        s.tap(2);
        QCOMPARE(s.strokes(), 1);
        s.tap(2);
        QCOMPARE(s.strokes(), 0);
        s.tap(3);
        QCOMPARE(s.strokes(), 1);
        QCOMPARE(s.doc.undoStack()->count(), 2); // No tap drew anything
        Preferences::instance()->setValue(QStringLiteral("touch/tapUndo"), false);
        s.tap(2);
        QCOMPARE(s.strokes(), 1);
    }

    void aSecondFingerTakesTheLineBack()
    {
        Stage s;
        auto t = s.touch();
        t.press(0, { 300, 300 }, s.canvas.get()).commit();
        for (int i = 1; i <= 10; ++i)
            t.move(0, { 300 + 10 * i, 300 }, s.canvas.get()).commit();
        t.stationary(0).press(1, { 500, 300 }, s.canvas.get()).commit();
        t.release(0, { 400, 300 }, s.canvas.get()).release(1, { 500, 300 }, s.canvas.get()).commit();
        QCOMPARE(s.strokes(), 0);
        QVERIFY(!s.doc.currentDrawing());
    }

    void aHeldFingerPicksTheColour()
    {
        Stage s;
        const ColorId black = s.doc.currentColor();
        s.oneFingerLine();
        const ColorId other = s.doc.scene().palettes.palettes.first().swatches.last().id;
        QVERIFY(other != black);
        s.doc.setCurrentColor(other);
        auto t = s.touch();
        t.press(0, { 350, 300 }, s.canvas.get()).commit();
        QTest::qWait(700);
        t.release(0, { 350, 300 }, s.canvas.get()).commit();
        QCOMPARE(s.strokes(), 1); // Nothing drawn
        QCOMPARE(s.doc.currentColor(), black);
        QCOMPARE(s.tools->currentTool()->id(), QStringLiteral("pencil"));
    }

    void thePalmRestsWhileThePenIsNear()
    {
        Stage s;
        static const QPointingDevice pen(QStringLiteral("test pen"), 5, QInputDevice::DeviceType::Stylus,
            QPointingDevice::PointerType::Pen,
            QInputDevice::Capability::Position | QInputDevice::Capability::Pressure, 1, 2);
        QTabletEvent hover(QEvent::TabletMove, &pen, { 100, 100 }, { 100, 100 }, 0, 0, 0, 0, 0, 0,
            Qt::NoModifier, Qt::NoButton, Qt::NoButton);
        QApplication::sendEvent(s.canvas.get(), &hover);
        s.oneFingerLine();
        s.tap(2);
        QCOMPARE(s.strokes(), 0);
        QTest::qWait(600); // The pen went
        s.oneFingerLine();
        QCOMPARE(s.strokes(), 1);
    }
};

QTEST_MAIN(TestTouch)
#include "tst_touch.moc"
