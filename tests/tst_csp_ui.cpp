// Clip Studio style UI: tool sliders, Navigator maths, panel strips.

#include "app/cspui/PanelStrip.h"
#include "app/cspui/ToolSliders.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "panels/navigator/NavigatorPanel.h"
#include "tools/Tool.h"

#include <QApplication>
#include <QCheckBox>
#include <QDockWidget>
#include <QMainWindow>
#include <QSignalSpy>
#include <QSlider>
#include <QSpinBox>
#include <QTest>
#include <QToolButton>

#include <cmath>

using namespace wp;

namespace {

class FakeBrushTool : public Tool {
public:
    QString id() const override { return QStringLiteral("fake"); }
    QString name() const override { return QStringLiteral("Fake"); }
    Category category() const override { return Category::Drawing; }
    bool hasBrushSize() const override { return true; }
    double brushSize() const override { return m_size; }
    void setBrushSize(double s) override
    {
        m_size = s;
        emit optionsChanged();
    }
    double brushSizeMaximum() const override { return 300; }
    bool hasBrushOpacity() const override { return true; }
    double brushOpacity() const override { return m_opacity; }
    void setBrushOpacity(double o) override
    {
        m_opacity = o;
        emit optionsChanged();
    }
    double m_size = 12;
    double m_opacity = 1;
};

class PlainTool : public Tool {
public:
    QString id() const override { return QStringLiteral("plain"); }
    QString name() const override { return QStringLiteral("Plain"); }
    Category category() const override { return Category::Utilities; }
};

} // namespace

class TestCspUi : public QObject {
    Q_OBJECT

private slots:
    void sizeScaleRoundTrip()
    {
        for (double max : { 100.0, 300.0, 500.0 })
            for (double size : { 0.5, 1.0, 3.0, 12.0, 50.0, 100.0 }) {
                if (size > max)
                    continue;
                const double pos = cspui::sizeToPosition(size, max);
                QVERIFY(pos >= 0 && pos <= 1);
                QVERIFY(std::abs(cspui::positionToSize(pos, max) - size) < 1e-6);
            }
        QCOMPARE(cspui::sizeToPosition(0.5, 300), 0.0);
        QVERIFY(qFuzzyCompare(cspui::sizeToPosition(300, 300), 1.0));
        // Logarithmic: the middle of the slider is the geometric mean, not 150.
        QVERIFY(std::abs(cspui::positionToSize(0.5, 200) - std::sqrt(0.5 * 200)) < 1e-6);
        // Monotonic
        QVERIFY(cspui::sizeToPosition(2, 300) < cspui::sizeToPosition(3, 300));
        QCOMPARE(cspui::presetSizes().size(), 12);
        QCOMPARE(cspui::presetSizes().first(), 1.0);
        QCOMPARE(cspui::presetSizes().last(), 200.0);
    }

    void slidersBindToTool()
    {
        FakeBrushTool tool;
        PlainTool plain;
        ToolSliders sliders;
        sliders.bindTool(&plain);
        QVERIFY(!sliders.sizeSlider()->isEnabled());
        QVERIFY(!sliders.opacitySlider()->isEnabled());

        sliders.bindTool(&tool);
        QVERIFY(sliders.sizeSlider()->isEnabled());
        QCOMPARE(sliders.sizeText(), QStringLiteral("12"));
        QCOMPARE(sliders.opacityText(), QStringLiteral("100%"));
        QVERIFY(std::abs(sliders.sizeSlider()->value() - cspui::sizeToPosition(12, 300)) < 1e-9);

        // The tool changes: the sliders follow.
        tool.setBrushSize(50);
        QCOMPARE(sliders.sizeText(), QStringLiteral("50"));
        tool.setBrushOpacity(0.4);
        QCOMPARE(sliders.opacityText(), QStringLiteral("40%"));
        QVERIFY(qFuzzyCompare(sliders.opacitySlider()->value(), 0.4));

        // The slider changes: the tool follows.
        sliders.sizeSlider()->setValue(0.5);
        QMetaObject::invokeMethod(sliders.sizeSlider(), "valueChanged", Q_ARG(double, 0.5));
        QVERIFY(std::abs(tool.m_size - std::sqrt(0.5 * 300)) < 0.6);
        QMetaObject::invokeMethod(sliders.opacitySlider(), "valueChanged", Q_ARG(double, 0.25));
        QVERIFY(qFuzzyCompare(tool.m_opacity, 0.25));

        // A tool without the API disables them again, and the old one is released.
        sliders.bindTool(&plain);
        QVERIFY(!sliders.sizeSlider()->isEnabled());
        tool.setBrushSize(5);
        QCOMPARE(sliders.sizeText(), QStringLiteral("-"));
    }

    void presetPopupPaints()
    {
        FakeBrushTool tool;
        ToolSliders sliders;
        sliders.bindTool(&tool);
        sliders.show();
        QVERIFY(QTest::qWaitForWindowExposed(&sliders));
        sliders.showPresets();
        QWidget *popup = QApplication::activePopupWidget();
        QVERIFY(popup);
        const QImage img = popup->grab().toImage();
        QVERIFY(!img.isNull());
        QVERIFY(img.pixelColor(img.width() / 2, 2) != QColor(Qt::black));
        popup->close();
    }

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

    void stripSyncsWithDocks()
    {
        QMainWindow win;
        win.setCentralWidget(new QWidget);
        QHash<QString, QDockWidget *> docks;
        for (const char *id : { "layers", "colour" }) {
            auto *d = new QDockWidget(QString::fromLatin1(id), &win);
            d->setWidget(new QWidget);
            win.addDockWidget(Qt::RightDockWidgetArea, d);
            docks.insert(QString::fromLatin1(id), d);
        }
        auto *strip = new PanelStrip(&win, Qt::RightDockWidgetArea, &docks, nullptr, &win);
        win.addToolBar(Qt::RightToolBarArea, strip);
        win.show();
        QVERIFY(QTest::qWaitForWindowExposed(&win));
        QVERIFY(strip->panelIds().contains(QStringLiteral("layers")));
        QVERIFY(strip->panelIds().contains(QStringLiteral("colour")));
        QToolButton *layers = strip->buttonFor(QStringLiteral("layers"));
        QToolButton *colour = strip->buttonFor(QStringLiteral("colour"));
        QVERIFY(layers && colour);
        QVERIFY(layers->isChecked());

        // Hiding a dock unchecks its button...
        docks["layers"]->hide();
        QVERIFY(!layers->isChecked());
        // ...and the button shows it again.
        layers->click();
        QVERIFY(docks["layers"]->isVisible());
        QVERIFY(layers->isChecked());
        layers->click();
        QVERIFY(docks["layers"]->isHidden());

        // Collapse hides all, expand brings back those that were open.
        layers->click();
        strip->collapseButton()->click();
        QVERIFY(strip->isCollapsed());
        QVERIFY(docks["layers"]->isHidden() && docks["colour"]->isHidden());
        QVERIFY(!colour->isChecked());
        strip->collapseButton()->click();
        QVERIFY(!strip->isCollapsed());
        QVERIFY(docks["layers"]->isVisible() && docks["colour"]->isVisible());

        // Opening a panel by other means ends the collapsed state.
        strip->setCollapsed(true);
        docks["colour"]->show();
        QVERIFY(!strip->isCollapsed());
    }

    void panelStripCollapsesTabifiedDocks()
    {
        QMainWindow win;
        win.setCentralWidget(new QWidget);
        QHash<QString, QDockWidget *> docks;
        for (const char *id : { "layers", "colour", "effects" }) {
            auto *d = new QDockWidget(QString::fromLatin1(id), &win);
            d->setWidget(new QWidget);
            win.addDockWidget(Qt::RightDockWidgetArea, d);
            if (!docks.isEmpty())
                win.tabifyDockWidget(docks.value(QStringLiteral("layers")), d);
            docks.insert(QString::fromLatin1(id), d);
        }
        auto *strip = new PanelStrip(&win, Qt::RightDockWidgetArea, &docks, nullptr, &win);
        win.addToolBar(Qt::RightToolBarArea, strip);
        win.show();
        QVERIFY(QTest::qWaitForWindowExposed(&win));
        docks["layers"]->raise();
        QCoreApplication::processEvents();
        strip->setCollapsed(true);
        QVERIFY(strip->isCollapsed());
        // No sibling tab may pop up when the current tab is hidden.
        for (QDockWidget *d : std::as_const(docks))
            QVERIFY2(!d->isVisible(), qPrintable(d->windowTitle()));
        strip->setCollapsed(false);
        QVERIFY(docks["layers"]->isVisible());
    }
};

QTEST_MAIN(TestCspUi)
#include "tst_csp_ui.moc"
