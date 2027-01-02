// Shaping on the canvas: choosing parts, moving them, steps that stay
// adjustable, the knife and the brushes.

#include "app/space/SpaceDoc.h"
#include "app/space/SpaceInsert.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "panels/PanelRegistry.h"
#include "tools/ToolManager.h"
#include "tools/space/SpaceTool.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/Panel.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QUndoStack>
#include <QtTest>

#include <memory>

using namespace wp;
using space::SpaceTool;

namespace {

    struct Desk {
        Document doc;
        CanvasView canvas { &doc };
        ToolManager tools { &doc, &canvas };
        SpaceTool *tool = nullptr;
        int cube = 0;

        Desk(const char *kind = "cube")
        {
            canvas.setToolManager(&tools);
            canvas.resize(1200, 800);
            canvas.show();
            canvas.setZoom(0.5);
            tools.setCurrentTool(QStringLiteral("space"));
            tool = SpaceTool::of(&tools);
            cube = space::insertShape(doc, kind);
            tool->choose(cube);
            tool->setMode(SpaceTool::Mode::Shape);
        }
        QJsonObject info() const
        {
            return space::object(*doc.scene().findLayer(tool->layer())->generator.space, cube);
        }
        int faces() const { return info().value("faces").toInt(); }
        // Where a point of the world is on the canvas.
        QPointF at(double x, double y, double z) const { return *tool->scene().project({ x, y, z }); }
        ToolEvent event(const QPointF &p, Qt::KeyboardModifiers mods = {}) const
        {
            ToolEvent e;
            e.viewPos = p;
            e.button = Qt::LeftButton;
            e.buttons = Qt::LeftButton;
            e.modifiers = mods;
            return e;
        }
        void drag(const QPointF &from, const QPointF &to, Qt::KeyboardModifiers mods = {})
        {
            tool->press(event(from, mods));
            tool->move(event((from + to) / 2, mods));
            tool->move(event(to, mods));
            tool->release(event(to, mods));
        }
        void click(const QPointF &p, Qt::KeyboardModifiers mods = {})
        {
            tool->press(event(p, mods));
            tool->release(event(p, mods));
        }
        double top() const { return info().value("box").toArray().at(1).toArray().at(1).toDouble(); }
    };

} // namespace

class TestSpaceModel : public QObject {
    Q_OBJECT

private slots:
    void aClickChoosesAFaceAndADragMovesIt()
    {
        Desk d;
        const int steps = d.doc.undoStack()->count();
        d.click(d.at(0, 1, 0)); // The top
        QCOMPARE(d.tool->chosenParts(), 1);
        const QPointF top = d.at(0, 1, 0);
        d.drag(top, top + QPointF(0, -60));
        QVERIFY2(d.top() > 1.1, qPrintable(QString::number(d.top())));
        QCOMPARE(d.faces(), 6);
        // Choosing and moving: one step each.
        QVERIFY(d.doc.undoStack()->count() <= steps + 2);
        d.doc.undoStack()->undo();
        QVERIFY(std::abs(d.top() - 1) < 1e-6);
    }

    void aStepStaysAdjustableAndIsOneUndo()
    {
        Desk d;
        d.click(d.at(0, 1, 0));
        const int steps = d.doc.undoStack()->count();
        SpaceTool::Step pull;
        pull.name = "Pull out";
        pull.amounts = { { "Distance", -1, 1, 0.3, 2 } };
        pull.script = [](const QVector<double> &v) { return QStringLiteral("ext %1").arg(v[0]); };
        QVERIFY(d.tool->run(pull));
        QCOMPARE(d.faces(), 10);
        QVERIFY(std::abs(d.top() - 1.3) < 1e-4);
        QVERIFY(d.tool->lastStep());
        d.tool->adjust(0, 0.5);
        d.tool->adjust(0, 0.8);
        d.tool->adjusted();
        QVERIFY2(std::abs(d.top() - 1.8) < 1e-4, qPrintable(QString::number(d.top())));
        QCOMPARE(d.faces(), 10);
        QCOMPARE(d.doc.undoStack()->count(), steps + 1);
        d.doc.undoStack()->undo();
        QCOMPARE(d.faces(), 6);
        QVERIFY(!d.tool->lastStep());
    }

    void aBoxChoosesPointsAndDeleteTakesThem()
    {
        Desk d;
        d.tool->setElement(SpaceTool::Element::Points);
        d.tool->setBoxSelects(true);
        d.drag({ 0, 0 }, { 1200, 800 });
        QCOMPARE(d.tool->chosenParts(), 8);
        d.tool->select("sel less");
        d.tool->setBoxSelects(false);
        d.drag({ 0, 0 }, { 5, 5 }, Qt::ControlModifier);
        QCOMPARE(d.tool->chosenParts(), 0);
    }

    void theKnifeCutsAlongTheLineDrawn()
    {
        Desk d;
        d.tool->lookFrom(0, 0);
        d.tool->startKnife();
        d.drag(d.at(-0.8, 0.5, 0), d.at(0.8, 0.5, 0));
        QVERIFY2(d.faces() > 6, qPrintable(QString::number(d.faces())));
    }

    void brushesShapeASurfaceInOneStep()
    {
        Desk d("sphere");
        d.tool->lookFrom(0, 0);
        const auto depth = [&] { return d.info().value("box").toArray().at(1).toArray().at(2).toDouble(); };
        const double before = depth();
        d.tool->setBrush(SpaceTool::Brush::Draw);
        d.tool->setBrushRadius(0.25);
        d.tool->setBrushStrength(1);
        const int steps = d.doc.undoStack()->count();
        const QPointF middle = d.at(0, 0.5, 0.5);
        d.drag(middle, middle + QPointF(25, 10));
        QVERIFY2(depth() > before + 0.005, qPrintable(QString::number(depth() - before)));
        QCOMPARE(d.doc.undoStack()->count(), steps + 1);
        d.tool->setBrush(SpaceTool::Brush::Grab);
        const double was = depth();
        d.tool->lookFrom(90, 0);
        const QPointF front = d.at(0, 0.5, was);
        d.drag(front + QPointF(3, 0), front + QPointF(-60, 0));
        QVERIFY(depth() > was + 0.05);
    }

    void aCageIsShapedUnderItsModifiers()
    {
        Desk d;
        QVERIFY(d.tool->select("mod + sub 2"));
        d.click(d.at(0, 1, 0));
        // The cage's face, not one of the smooth surface's.
        QCOMPARE(d.tool->chosenParts(), 1);
        QCOMPARE(d.info().value("modifiers").toArray().size(), 1);
    }

    void thePanelPageOffersTheStepsAndBrushes()
    {
        Desk d;
        QWidget window;
        const AppContext ctx { &d.doc, &d.tools, &d.canvas, nullptr, nullptr };
        QWidget *panel = nullptr;
        for (const PanelInfo &info : PanelRegistry::panels())
            if (info.id == "space3d")
                panel = info.create(ctx, &window);
        QVERIFY(panel);
        panel->resize(270, 900);
        window.resize(280, 920);
        window.show();
        auto *tabs = window.findChild<kit::Chips *>();
        d.tool->setMode(SpaceTool::Mode::Move);
        emit tabs->picked("shape");
        QCOMPARE(d.tool->mode(), SpaceTool::Mode::Shape);
        d.click(d.at(0, 1, 0));
        d.tool->select("mod + arr 2 1.5 0 0");
        QTest::qWait(50);
        QVERIFY(window.findChildren<SliderSpin *>().size() >= 4);
    }
};

QTEST_MAIN(TestSpaceModel)
#include "tst_space_model.moc"
