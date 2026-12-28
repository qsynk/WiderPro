// The Navigator: its maths, value check and view frame.

#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "panels/navigator/NavigatorPanel.h"

#include <QApplication>
#include <QCheckBox>
#include <QMainWindow>
#include <QSignalSpy>
#include <QSlider>
#include <QSpinBox>
#include <QTest>
#include <QToolButton>

#include <cmath>

using namespace wp;

class TestCspUi : public QObject {
    Q_OBJECT

private slots:
    void navigatorMaths()
    {
        const QRectF stage(-960, -540, 1920, 1080);
        const QRectF thumb(10, 20, 192, 108);
        const QTransform t = navigator::stageToThumb(stage, thumb);
        QCOMPARE(t.map(stage.topLeft()), thumb.topLeft());
        QCOMPARE(t.map(stage.bottomRight()), thumb.bottomRight());
        QCOMPARE(t.map(QPointF(0, 0)), thumb.center());

        // A view of 800x600 at zoom 0.5 centred on the stage origin shows 1600x1200 units.
        QTransform stageToView;
        stageToView.translate(400, 300);
        stageToView.scale(0.5, 0.5);
        const QPolygonF poly
            = navigator::viewPolygon(stageToView.inverted(), QSizeF(800, 600), t);
        QCOMPARE(poly.size(), 5); // QPolygonF(QRectF) is closed
        const QRectF bb = poly.boundingRect();
        QVERIFY(std::abs(bb.width() - 1600 * 0.1) < 1e-6);
        QVERIFY(std::abs(bb.height() - 1200 * 0.1) < 1e-6);
        QVERIFY(std::abs(bb.center().x() - thumb.center().x()) < 1e-6);

        // Click-to-pan: moving the stage point (100, 50) to the view centre.
        const QPointF stagePt(100, 50);
        const QPointF delta = navigator::panDeltaToCentre(stageToView, QSizeF(800, 600), stagePt);
        QTransform moved;
        moved.translate(400 + delta.x(), 300 + delta.y());
        moved.scale(0.5, 0.5);
        const QPointF atCentre = moved.map(stagePt);
        QVERIFY(std::abs(atCentre.x() - 400) < 1e-9 && std::abs(atCentre.y() - 300) < 1e-9);

        // Zoom slider scale
        for (double z : { 0.02, 0.1, 1.0, 8.0, 64.0 })
            QVERIFY(std::abs(navigator::positionToZoom(navigator::zoomToPosition(z)) - z) < 1e-9);
    }

    void navigatorValueCheck()
    {
        Document doc;
        doc.scene().backgroundColor = QColor(255, 0, 0, 128);
        AppContext ctx;
        ctx.doc = &doc;
        NavigatorPanel panel(ctx);
        panel.resize(320, 320);
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        panel.refreshNow();
        auto *toggle = panel.findChild<QCheckBox *>("navigatorValueCheck");
        QVERIFY(toggle && !toggle->isChecked());
        const QImage original = panel.thumbnail();
        QVERIFY(!original.isNull());
        QCOMPARE(original.pixelColor(0, 0), doc.scene().backgroundColor);
        toggle->click();
        QCOMPARE(panel.thumbnail().pixel(0, 0), qRgba(27, 27, 27, 128));
        QCOMPARE(doc.scene().backgroundColor, QColor(255, 0, 0, 128));
        toggle->click();
        QCOMPARE(panel.thumbnail(), original);
        toggle->click();
        doc.scene().backgroundColor = Qt::green;
        doc.setCurrentFrame(1);
        QTRY_COMPARE(panel.thumbnail().pixelColor(0, 0), QColor(182, 182, 182));
    }

    void navigatorWithRotatedCamera()
    {
        Document doc;
        doc.scene().camera.channel(Channel::Rotation).setBaseValue(30);
        CanvasView canvas(&doc);
        canvas.resize(800, 600);
        canvas.show();
        AppContext ctx;
        ctx.doc = &doc;
        ctx.canvas = &canvas;
        NavigatorPanel panel(ctx);
        panel.resize(300, 300);
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        canvas.setZoom(1.0);
        // The thumbnail is the (upright) output frame: its top-left corner is the camera
        // frame's top-left corner in stage space, which a rotated camera maps elsewhere.
        const QRectF r = panel.thumbRect();
        QVERIFY(std::abs(r.width() / r.height() - doc.scene().width / double(doc.scene().height)) < 1e-6);
        panel.panToThumbPoint(r.topLeft());
        const Scene &s = doc.scene();
        const QPointF expect
            = s.cameraMatrixAt(doc.currentFrame()).map(QPointF(-s.width / 2.0, -s.height / 2.0));
        const QPointF centre = canvas.mapToStage(QPointF(canvas.width() / 2.0, canvas.height() / 2.0));
        QVERIFY(std::abs(centre.x() - expect.x()) < 1.0);
        QVERIFY(std::abs(centre.y() - expect.y()) < 1.0);
    }

    void navigatorPanToCanvas()
    {
        Document doc;
        CanvasView canvas(&doc);
        canvas.resize(800, 600);
        canvas.show();
        AppContext ctx;
        ctx.doc = &doc;
        ctx.canvas = &canvas;
        NavigatorPanel panel(ctx);
        panel.resize(300, 300);
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        canvas.setZoom(1.0);
        QVERIFY(!panel.thumbRect().isEmpty());
        QVERIFY(!panel.viewOutline().isEmpty());
        panel.refreshNow();
        QVERIFY(!panel.thumbnail().isNull());

        // Clicking the top-left corner of the thumbnail centres the view on the
        // top-left of the camera frame.
        const QRectF r = panel.thumbRect();
        panel.panToThumbPoint(r.topLeft());
        const Scene &s = doc.scene();
        const QPointF centre = canvas.mapToStage(QPointF(canvas.width() / 2.0, canvas.height() / 2.0));
        QVERIFY(std::abs(centre.x() - (-s.width / 2.0)) < 1.0);
        QVERIFY(std::abs(centre.y() - (-s.height / 2.0)) < 1.0);

        // The zoom field and the slider follow the canvas, and drive it.
        canvas.setZoom(2.0);
        QCOMPARE(panel.zoomField()->value(), 200);
        panel.zoomField()->setValue(50);
        QVERIFY(std::abs(canvas.zoom() - 0.5) < 1e-9);
        panel.rotationSlider()->setValue(30);
        QVERIFY(std::abs(canvas.rotation() - 30) < 1e-9);
        panel.flipButton()->click();
        QVERIFY(canvas.isMirrored());
    }
};

QTEST_MAIN(TestCspUi)
#include "tst_csp_ui.moc"
