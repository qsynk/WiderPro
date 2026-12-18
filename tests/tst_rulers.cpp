#include "core/CanvasSize.h"
#include "guides/GuideMath.h"
#include "io/ProjectIO.h"
#include "tools/ToolManager.h"
#include "tools/guide/GuideTool.h"

#include <QLineF>
#include <QStandardPaths>
#include <QTest>
#include <QUndoStack>

using namespace wp;

class TestRulers : public QObject {
    Q_OBJECT
    using T = Guide::Type;

    static ToolEvent at(QPointF p)
    {
        ToolEvent e;
        e.stagePos = e.viewPos = p;
        return e;
    }
private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }
    void guideArea()
    {
        Guide g = Guide::create(T::Ruler);
        g.angle = 0;
        g.origin = {};
        g.area = QRectF(-20, -10, 40, 20);
        QCOMPARE(guides::constrain({ g }, { 0, 0 }, { 10, 4 }), QPointF(10, 0));
        QCOMPARE(guides::constrain({ g }, { 0, 0 }, { 30, 4 }), QPointF(30, 4));
        QCOMPARE(guides::constrain({ g }, { 30, 0 }, { 5, 4 }), QPointF(5, 4));
        QCOMPARE(io::guideFromJson(io::guideToJson(g)).area, g.area);
        QImage view(100, 100, QImage::Format_ARGB32_Premultiplied);
        view.fill(Qt::transparent);
        QPainter painter(&view);
        guides::paint(painter, { g }, QTransform::fromTranslate(50, 50), view.rect(), false);
        painter.end();
        QVERIFY(qAlpha(view.pixel(50, 50)) > 0);
        QCOMPARE(qAlpha(view.pixel(90, 50)), 0);
        g.type = T::SymmetryVertical;
        QCOMPARE(guides::symmetryTransforms({ g }, { 0, 0 }).size(), 1);
        QVERIFY(guides::symmetryTransforms({ g }, { 100, 0 }).isEmpty());
        g.type = T::Circle;
        g.radii = { 100, 100 };
        QCOMPARE(guides::constrain({ g }, { 0, 0 }, { 5, 4 }), QPointF(5, 4));
    }

    void rotationalGuide()
    {
        Guide g = Guide::create(T::SymmetryRotation);
        g.origin = { 40, -15 };
        g.angle = 21;
        g.sectors = 7;
        g.area = QRectF(0, -50, 100, 100);
        const auto point = g.origin + QPointF(20, 0);
        const auto transforms = guides::symmetryTransforms({ g }, point);
        QCOMPARE(transforms.size(), 6);
        for (int i = 0; i < transforms.size(); ++i) {
            QVERIFY(QLineF(transforms[i].map(g.origin), g.origin).length() < 1.e-6);
            const auto target = g.origin + QLineF::fromPolar(20, -360. * (i + 1) / 7.).p2();
            QVERIFY(QLineF(transforms[i].map(point), target).length() < 1.e-6);
        }
        QCOMPARE(guides::constrain({ g }, point, { 18, 7 }), QPointF(18, 7));
        QVERIFY(guides::symmetryTransforms({ g }, { 150, 80 }).isEmpty());
        const auto saved = io::guideToJson(g);
        const auto restored = io::guideFromJson(saved);
        QCOMPARE(restored.type, g.type);
        QCOMPARE(restored.sectors, 7);
        QCOMPARE(restored.angle, 21.);
        QCOMPARE(restored.area, g.area);
        auto invalid = saved;
        invalid["sectors"] = 1000000;
        QCOMPARE(io::guideFromJson(invalid).sectors, Guide::maxSectors);
        invalid["sectors"] = -7;
        QCOMPARE(io::guideFromJson(invalid).sectors, 2);
        g.enabled = false;
        QVERIFY(guides::symmetryTransforms({ g }, point).isEmpty());
    }

    void rotatedFigures()
    {
        Guide g = Guide::create(T::Ellipse);
        g.origin = { 20, 40 };
        g.angle = 90;
        g.radii = { 40, 10 };
        QCOMPARE(guides::handles(g).size(), 3);
        QCOMPARE(guides::handles(g)[1], QPointF(20, 80));
        guides::setHandle(g, 2, { 5, 40 });
        QCOMPARE(g.radii, QPointF(40, 15));
        QCOMPARE(guides::constrain({ g }, { 40, 40 }, { 40, 40 }), QPointF(35, 40));
        g.type = T::Rectangle;
        QCOMPARE(guides::constrain({ g }, { 20, 80 }, { 45, 90 }), QPointF(35, 80));
        g.type = T::Circle;
        guides::setHandle(g, 1, { 20, 60 });
        QCOMPARE(g.radii, QPointF(20, 20));
        QCOMPARE(guides::constrain({ g }, { 20, 60 }, { 20, 0 }), QPointF(20, 20));
        g.enabled = false;
        QCOMPARE(guides::constrain({ g }, { 20, 60 }, { 20, 0 }), QPointF(20, 0));
    }
    void special()
    {
        Guide g = Guide::create(T::RadialLine);
        QCOMPARE(guides::constrain({ g }, { 10, 10 }, { 30, 10 }), QPointF(20, 20));
        g.type = T::ConcentricCircle;
        QCOMPARE(guides::constrain({ g }, { 10, 0 }, { 0, 20 }), QPointF(0, 10));
        g.points = { { 0, 0 }, { 100, 0 } };
        g.type = T::ParallelCurve;
        QCOMPARE(guides::constrain({ g }, { 10, 13 }, { 30, 40 }), QPointF(30, 13));
        g.type = T::MultipleCurve;
        g.spacing = 20;
        QCOMPARE(guides::constrain({ g }, { 10, 18 }, { 30, 60 }), QPointF(30, 20));
        g.type = T::RadialCurve;
        QCOMPARE(guides::constrain({ g }, { 0, 30 }, { 20, 60 }), QPointF(0, 60));
        g.type = T::Curve;
        g.origin = { 10, 10 };
        g.angle = 90;
        guides::setHandle(g, 2, { 10, 60 });
        QCOMPARE(g.points.last(), QPointF(50, 0));
        QCOMPARE(guides::constrain({ g }, { 11, 30 }, { 30, 100 }), QPointF(10, 60));
    }
    void penAndHandles()
    {
        Document doc;
        ToolManager tools(&doc, nullptr);
        tools.setCurrentTool("ruler-pen");
        auto *pen = tools.currentTool();
        QVERIFY(pen && pen->id() == "ruler-pen");
        pen->press(at({ 10, 20 }));
        pen->cancel();
        pen->release(at({ 40, 100 }));
        QVERIFY(doc.scene().guides.isEmpty());
        pen->press(at({ 10, 20 }));
        pen->move(at({ 70, 20 }));
        pen->release(at({ 70, 80 }));
        QCOMPARE(doc.scene().guides.size(), 1);
        const auto g = doc.scene().guides.first();
        QCOMPARE(g.type, T::RulerPen);
        QCOMPARE(g.points.size(), 3);
        QCOMPARE(g.origin + g.points.last(), QPointF(70, 80));
        QCOMPARE(guides::constrain({ g }, { 10, 20 }, { 42, 25 }), QPointF(42, 20));
        doc.undoStack()->undo();
        QVERIFY(doc.scene().guides.isEmpty());
        doc.undoStack()->redo();
        tools.setCurrentTool("guide");
        auto *tool = qobject_cast<GuideTool *>(tools.currentTool());
        QVERIFY(tool);
        tool->press(at({ 70, 80 }));
        tool->move(at({ 80, 100 }));
        tool->release(at({ 80, 100 }));
        QCOMPARE(guides::handles(doc.scene().guides.first()).last(), QPointF(80, 100));
        doc.scene().guides.first().locked = true;
        tool->press(at({ 80, 100 }));
        QVERIFY(!tool->isDragging());
    }
    void persistenceAndOverlay()
    {
        Document doc;
        doc.setSceneSettings(200, 100, 24, 4, Qt::white);
        for (int i = int(T::Ellipse); i <= int(T::MultipleCurve); ++i) {
            auto g = Guide::create(T(i));
            g.origin = { 20, 10 };
            g.radii = { 30, 20 };
            g.area = QRectF(-200, -100, 400, 200);
            g.angle = 25.;
            if (g.isCurve())
                g.points.last() = { 123, 25 };
            doc.scene().guides.append(g);
            QImage img(600, 600, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::transparent);
            const auto empty = img.copy();
            QPainter p(&img);
            guides::paint(p, { g }, QTransform::fromTranslate(300, 300), img.rect(), false);
            p.end();
            QVERIFY(img != empty);
        }
        auto restored = io::sceneFromJson(io::sceneToJson(doc.scene()));
        QVERIFY(restored);
        QCOMPARE(restored->guides.size(), doc.scene().guides.size());
        for (int i = 0; i < restored->guides.size(); ++i) {
            const auto &g = restored->guides[i];
            QCOMPARE(g.type, doc.scene().guides[i].type);
            QCOMPARE(g.points, doc.scene().guides[i].points);
            if (g.isFigure())
                QCOMPARE(g.radii, QPointF(30, 20));
        }
        QVERIFY(canvasSize::resample(doc, 400).isEmpty());
        QCOMPARE(doc.scene().guides.first().radii, QPointF(60, 40));
        QCOMPARE(doc.scene().guides.first().area, QRectF(-400, -200, 800, 400));
        QCOMPARE(doc.scene().guides.last().points.last(), QPointF(246, 50));
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().guides.last().points.last(), QPointF(123, 25));
        QCOMPARE(doc.scene().guides.first().area, QRectF(-200, -100, 400, 200));
    }
};
QTEST_MAIN(TestRulers)
#include "tst_rulers.moc"
