// Drawing ahead of the pen: the guess lies where the pen is going, stays close
// to it, leaves no trace when the pen rests, and never changes the drawing.

#include "app/Preferences.h"
#include "app/pen/StrokePredictor.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "tools/ToolManager.h"
#include "tools/drawing/PencilTool.h"

#include <QApplication>
#include <QLineF>
#include <QPointingDevice>
#include <QScreen>
#include <QTabletEvent>
#include <QTest>

#include <cmath>

using namespace wp;

namespace {

void pen(QWidget *w, QEvent::Type type, const QPointF &at, quint64 ms)
{
    static const QPointingDevice device(QStringLiteral("test pen"), 3, QInputDevice::DeviceType::Stylus,
        QPointingDevice::PointerType::Pen,
        QInputDevice::Capability::Position | QInputDevice::Capability::Pressure, 1, 2);
    const bool up = type == QEvent::TabletRelease;
    QTabletEvent e(type, &device, at, w->mapToGlobal(at), up ? 0.0 : 0.8, 0, 0, 0, 0, 0, Qt::NoModifier,
        type == QEvent::TabletMove ? Qt::NoButton : Qt::LeftButton, up ? Qt::NoButton : Qt::LeftButton);
    e.setTimestamp(ms);
    QApplication::sendEvent(w, &e);
    QApplication::sendPostedEvents(nullptr, QEvent::UpdateRequest);
}

// Dark pixels right of `x` on the screen: ink, real or guessed.
int inkRightOf(CanvasView &canvas, double x)
{
    const QImage shot = canvas.screen()->grabWindow(canvas.winId()).toImage();
    const QPointF camera = canvas.mapToView(QPointF(0, 0));
    int n = 0;
    for (int y = int(camera.y()) - 20; y < int(camera.y()) + 20; ++y)
        for (int i = int(std::ceil(x)); i < int(camera.x()) + 150 && i < shot.width(); ++i)
            if (qGray(shot.pixel(i, y)) < 100)
                ++n;
    return n;
}

} // namespace

class TestPenPredict : public QObject {
    Q_OBJECT

private slots:
    void goesOnAlongALine()
    {
        StrokePredictor p;
        p.begin(16);
        QVERIFY(p.guess().isEmpty()); // Just landed
        for (int i = 0; i <= 8; ++i)
            p.add({ i * 4.0, i * 2.0 }, 100 + i * 4);
        const auto guess = p.guess();
        QVERIFY(!guess.isEmpty());
        // 16 ms at this pace is 16 across and 8 down from (32, 16).
        QVERIFY2(QLineF(guess.last(), QPointF(48, 24)).length() < 1.5, "the guess is not where the pen goes");
    }

    void staysNearAFastPen()
    {
        StrokePredictor p;
        p.begin(16);
        for (int i = 0; i <= 8; ++i)
            p.add({ i * 80.0, 0 }, i * 4);
        const auto guess = p.guess();
        QVERIFY(!guess.isEmpty());
        QVERIFY(guess.last().x() - 640 <= StrokePredictor::kReach + 0.01);
    }

    void doesNotGuess()
    {
        StrokePredictor p;
        p.begin(8);
        for (int i = 0; i <= 8; ++i)
            p.add({ 10.0 + 0.01 * i, 10 }, i * 4);
        QVERIFY(p.guess().isEmpty()); // Resting
        p.begin(8);
        for (int i = 0; i <= 8; ++i)
            p.add({ i < 6 ? i * 4.0 : 40.0 - i * 4.0, 0 }, i * 4);
        QVERIFY(p.guess().isEmpty()); // Turned back
        p.begin(0);
        for (int i = 0; i <= 8; ++i)
            p.add({ i * 4.0, 0 }, i * 4);
        QVERIFY(p.guess().isEmpty()); // Off
    }

    // On the screen the line runs ahead of the pen while it moves, not after it
    // rests; the drawing is the same as without guessing.
    void leadsOnScreenOnly()
    {
        QImage drawings[2];
        for (const int ahead : { 16, 0 }) {
            Preferences::instance()->setValue(QStringLiteral("pen/predictMs"), ahead);
            Document doc;
            doc.setSceneSettings(640, 360, 24, 1, Qt::white);
            CanvasView canvas(&doc);
            ToolManager tools(&doc, &canvas);
            canvas.setToolManager(&tools);
            canvas.resize(640, 400);
            canvas.show();
            QVERIFY(QTest::qWaitForWindowExposed(&canvas));
            tools.setCurrentTool(QStringLiteral("pencil"));
            auto *pencil = qobject_cast<PencilTool *>(tools.currentTool());
            pencil->settings() = PencilTool::Settings();
            pencil->settings().size = 6;
            pencil->settings().stabilizerMode = 0;
            canvas.setZoom(1);
            QTest::qWait(200);
            const QPointF from = canvas.mapToView(QPointF(-150, 0));
            quint64 ms = 100;
            pen(&canvas, QEvent::TabletPress, from, ms);
            QPointF at = from;
            for (int i = 1; i <= 20; ++i) {
                at = from + QPointF(8.0 * i, 0);
                pen(&canvas, QEvent::TabletMove, at, ms += 4);
            }
            // Beyond the round end of the real line.
            const int leading = inkRightOf(canvas, at.x() + 8);
            if (ahead) {
                QVERIFY2(leading > 30, "nothing is drawn ahead of the moving pen");
                QTRY_COMPARE(inkRightOf(canvas, at.x() + 8), 0); // The pen rests
            } else {
                QCOMPARE(leading, 0);
            }
            pen(&canvas, QEvent::TabletRelease, at, ms += 4);
            QCOMPARE(inkRightOf(canvas, at.x() + 8), 0);
            const Drawing *d = doc.currentDrawing();
            QVERIFY(d);
            drawings[ahead ? 0 : 1] = d->art[int(ArtLayer::Line)].bitmap.image();
        }
        QVERIFY(drawings[0] == drawings[1]);
        Preferences::instance()->setValue(QStringLiteral("pen/predictMs"), 8);
    }
};

QTEST_MAIN(TestPenPredict)
#include "tst_pen_predict.moc"
