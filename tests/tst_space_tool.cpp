// 3D on the canvas, as one who draws uses it: put things in, drag them, turn
// the view, draw over it.

#include "app/DropTarget.h"
#include "app/space/SpaceDoc.h"
#include "app/space/SpaceInsert.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "io/ProjectIO.h"
#include "tools/ToolManager.h"
#include "tools/space/SpaceTool.h"

#include <QFile>
#include <QKeyEvent>
#include <QMimeData>
#include <QTemporaryDir>
#include <QUndoStack>
#include <QUrl>
#include <QtTest>

using namespace wp;
using space::SpaceTool;
using wp::space::operator-;

namespace {

    struct Desk {
        Document doc;
        CanvasView canvas { &doc };
        ToolManager tools { &doc, &canvas };
        SpaceTool *tool = nullptr;

        Desk()
        {
            canvas.setToolManager(&tools);
            canvas.resize(1200, 800);
            canvas.show();
            canvas.setZoom(0.5);
            tools.setCurrentTool(QStringLiteral("space"));
            tool = SpaceTool::of(&tools);
        }
        ToolEvent at(const QPointF &view, Qt::KeyboardModifiers mods = {},
            Qt::MouseButton button = Qt::LeftButton) const
        {
            ToolEvent e;
            e.viewPos = view;
            e.stagePos = canvas.mapToStage(view);
            e.button = button;
            e.buttons = button;
            e.modifiers = mods;
            return e;
        }
        void drag(const QPointF &from, const QPointF &to, Qt::KeyboardModifiers mods = {})
        {
            tool->press(at(from, mods));
            tool->move(at((from + to) / 2, mods));
            tool->move(at(to, mods));
            tool->release(at(to, mods));
        }
        void key(int k, const QString &text = {})
        {
            QKeyEvent e(QEvent::KeyPress, k, Qt::NoModifier, text);
            tool->keyPress(&e);
        }
        // Where a bone begins now, in metres.
        space::Vec joint(const char *human) const
        {
            const Layer *l = doc.scene().findLayer(tool->layer());
            const auto now = space::posed(*l, doc.currentFrame());
            const int figure = space::objects(*now).first().toObject().value("id").toInt();
            for (const QJsonValue &b : space::bones(*now, figure))
                if (b.toObject().value("human").toString() == QLatin1String(human))
                    return space::vecOf(b.toObject().value("head"));
            return {};
        }
        space::Camera camera() const { return tool->scene().camera(); }
    };

    double apart(const space::Vec &a, const space::Vec &b) { return space::length(a - b); }

} // namespace

class TestSpaceTool : public QObject {
    Q_OBJECT

private slots:
    void aMannequinIsPutUnderTheDrawing()
    {
        Desk d;
        const Uid drawing = d.doc.currentLayerUid();
        const int steps = d.doc.undoStack()->count();
        QVERIFY(space::insertShape(d.doc, "mannequin"));
        QCOMPARE(d.doc.undoStack()->count(), steps + 1);
        const Layer *made = d.doc.currentLayer();
        QVERIFY(space::isSpaceLayer(made));
        // Under the layer drawn on.
        QCOMPARE(made->indexInParent(), d.doc.layer(drawing)->indexInParent() + 1);
        // It is seen, and inside the picture.
        d.tool->scene();
        for (const char *hand : { "leftHand", "rightFoot", "head" }) {
            const auto p = d.tool->jointInView(hand);
            QVERIFY(p);
            QVERIFY(d.canvas.rect().contains(p->toPoint()));
        }
        d.doc.undoStack()->undo();
        QVERIFY(!d.doc.layer(made->uid));
        d.doc.undoStack()->redo();

        // A second object goes into the same layer, beside the first.
        QVERIFY(space::insertShape(d.doc, "cube"));
        QCOMPARE(d.tool->layer(), d.doc.currentLayerUid());
        QCOMPARE(d.tool->scene().items().size(), 2);
        QVERIFY(d.tool->scene().items()[1].low[0] > d.tool->scene().items()[0].pos[0] + 0.2);
    }

    void draggingAHandPosesInOneStepAndEscapeTakesItBack()
    {
        Desk d;
        space::insertShape(d.doc, "mannequin");
        const space::Vec hand = d.joint("leftHand"), shoulder = d.joint("leftUpperArm");
        const QPointF from = *d.tool->jointInView("leftHand");
        const int steps = d.doc.undoStack()->count();

        d.tool->press(d.at(from));
        d.tool->move(d.at(from + QPointF(30, -60)));
        d.tool->move(d.at(from + QPointF(40, -100)));
        // Nothing of the drawing changes while the hand is held.
        QCOMPARE(d.doc.undoStack()->count(), steps);
        d.key(Qt::Key_Escape);
        d.tool->release(d.at(from + QPointF(40, -100)));
        QCOMPARE(d.doc.undoStack()->count(), steps);
        QVERIFY(apart(d.joint("leftHand"), hand) < 1e-6);

        d.drag(from, from + QPointF(40, -100));
        QCOMPARE(d.doc.undoStack()->count(), steps + 1);
        QVERIFY(d.joint("leftHand")[1] > hand[1] + 0.1);
        // The arm bends to it; the body stays.
        QVERIFY(apart(d.joint("leftUpperArm"), shoulder) < 1e-6);
        // The joint lands where the pen let go.
        const auto landed = d.tool->jointInView("leftHand");
        QVERIFY(landed && QLineF(*landed, from + QPointF(40, -100)).length() < 12);
        QTRY_VERIFY(!d.tool->isSettling());
        d.doc.undoStack()->undo();
        QVERIFY(apart(d.joint("leftHand"), hand) < 1e-6);
    }

    void draggingBesideTurnsTheViewAndShiftMovesIt()
    {
        Desk d;
        space::insertShape(d.doc, "mannequin");
        const space::Camera start = d.camera();
        const int steps = d.doc.undoStack()->count();
        d.drag({ 150, 400 }, { 250, 400 });
        QCOMPARE(d.doc.undoStack()->count(), steps + 1);
        QVERIFY(std::abs(std::remainder(d.camera().azimuth() - (start.azimuth() - 40), 360)) < 0.5);
        QVERIFY(std::abs(d.camera().distance() - start.distance()) < 1e-3);
        const space::Camera turned = d.camera();
        d.drag({ 150, 400 }, { 220, 430 }, Qt::ShiftModifier);
        QVERIFY(apart(d.camera().target, turned.target) > 0.05);
        QVERIFY(std::abs(d.camera().azimuth() - turned.azimuth()) < 0.5);
        d.tool->wheel(d.at({ 600, 400 }), 2);
        QVERIFY(d.camera().distance() < turned.distance() * 0.85);
        d.key(Qt::Key_3);
        QVERIFY(std::abs(d.camera().azimuth() - 90) < 0.5);
        QVERIFY(std::abs(d.camera().elevation()) < 0.5);
    }

    void lookingAroundFreelyLeavesThePagesPictureAlone()
    {
        Desk d;
        space::insertShape(d.doc, "mannequin");
        const int steps = d.doc.undoStack()->count();
        const auto saved = d.doc.currentLayer()->generator.space;
        d.tool->setFreeView(true);
        d.drag({ 150, 400 }, { 320, 420 });
        QCOMPARE(d.doc.undoStack()->count(), steps);
        QVERIFY(d.doc.currentLayer()->generator.space == saved);
        d.tool->setFreeView(false);
        QTRY_VERIFY(!d.tool->isSettling());
    }

    void handlesMoveTurnAndResizeAndNumbersCanBeTyped()
    {
        Desk d;
        space::insertShape(d.doc, "cube");
        d.tool->choose(d.tool->scene().items().first().id);
        d.tool->setMode(SpaceTool::Mode::Move);
        const auto handle = d.tool->handleInView(SpaceTool::Handle::X);
        const auto middle = d.tool->handleInView(SpaceTool::Handle::Free);
        QVERIFY(handle && middle);
        d.drag(*handle, *handle + (*handle - *middle));
        QVERIFY(d.tool->scene().items().first().pos[0] > 0.1);
        QVERIFY(std::abs(d.tool->scene().items().first().pos[1] - 0.5) < 1e-6);
        // Typed while dragging: exactly so far.
        const double was = d.tool->scene().items().first().pos[0];
        const auto again = *d.tool->handleInView(SpaceTool::Handle::X);
        d.tool->press(d.at(again));
        d.tool->move(d.at(again + QPointF(12, 0)));
        d.key(Qt::Key_2, "2");
        d.tool->release(d.at(again));
        QVERIFY(std::abs(d.tool->scene().items().first().pos[0] - was - 2) < 1e-6);

        d.tool->setMode(SpaceTool::Mode::Turn);
        const auto ring = *d.tool->handleInView(SpaceTool::Handle::Y);
        const auto centre = *d.tool->scene().project(d.tool->scene().items().first().pos);
        d.tool->press(d.at(ring));
        d.tool->move(d.at(centre + QTransform().rotate(40).map(ring - centre), Qt::ControlModifier));
        d.tool->release(d.at(ring));
        const double turned = std::abs(d.tool->scene().items().first().rot[1]);
        QVERIFY2(turned > 1 && std::abs(std::remainder(turned, 15)) < 1e-6, qPrintable(QString::number(turned)));

        d.tool->setMode(SpaceTool::Mode::Size);
        const auto size = *d.tool->handleInView(SpaceTool::Handle::Free);
        d.drag(size, size + QPointF(90, -90));
        QVERIFY(d.tool->scene().items().first().scl[0] > 1.5);

        QVERIFY(d.tool->handleEditAction(EditAction::Delete));
        QVERIFY(d.tool->scene().items().isEmpty());
    }

    void goingToADrawingToolDrawsOverTheScene()
    {
        Desk d;
        const Uid drawing = d.doc.currentLayerUid();
        space::insertShape(d.doc, "mannequin");
        QVERIFY(space::isSpaceLayer(d.doc.currentLayer()));
        d.tools.setCurrentTool(QStringLiteral("brush"));
        QTRY_COMPARE(d.doc.currentLayerUid(), drawing);
        d.tools.setCurrentTool(QStringLiteral("space"));
        QVERIFY(space::isSpaceLayer(d.doc.currentLayer()));
    }

    void aPoseIsKeptInTheFile()
    {
        Desk d;
        space::insertShape(d.doc, "mannequin");
        const QPointF from = *d.tool->jointInView("rightHand");
        d.drag(from, from + QPointF(-50, -90));
        const space::Vec hand = d.joint("rightHand");
        QTemporaryDir dir;
        const QString path = dir.filePath("pose.wpro");
        QString error;
        QVERIFY2(io::saveScene(d.doc.scene(), path, &error), qPrintable(error));
        auto back = io::loadScene(path, &error);
        QVERIFY2(back, qPrintable(error));
        d.doc.resetScene(std::move(back));
        QVERIFY(apart(d.joint("rightHand"), hand) < 1e-3);
    }

    void modelFilesComeInOnAThreadAndCanBeCancelled()
    {
        Desk d;
        QTemporaryDir dir;
        const QString path = dir.filePath("pyramid.obj");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        // In millimetres: it is brought to a size one can see.
        file.write("v -400 0 -400\nv 400 0 -400\nv 400 0 400\nv -400 0 400\nv 0 600 0\n"
                   "f 1 2 3 4\nf 1 5 2\nf 2 5 3\nf 3 5 4\nf 4 5 1\n");
        file.close();
        QMimeData mime;
        mime.setUrls({ QUrl::fromLocalFile(path) });
        QVERIFY(DropTarget::takes(&mime));

        const AppContext ctx { &d.doc, &d.tools, &d.canvas, nullptr, nullptr };
        int came = -1;
        space::importModels(ctx, { path }, [&](int n) { came = n; });
        QTRY_COMPARE(came, 1);
        const auto &items = d.tool->scene().items();
        QVERIFY(!items.isEmpty());
        double widest = 0;
        for (const auto &i : items)
            if (i.boxed)
                widest = std::max(widest, i.high[0] - i.low[0]);
        QVERIFY2(widest > 1 && widest < 5, qPrintable(QString::number(widest)));

        came = -1;
        const auto before = d.doc.currentLayer()->generator.space;
        space::importModels(ctx, { path }, [&](int n) { came = n; });
        space::cancelImports();
        QTRY_COMPARE(came, 0);
        QVERIFY(d.doc.currentLayer()->generator.space == before);
    }

    void lettersBecomeOneSolidObject()
    {
        Desk d;
        QVERIFY(space::insertText(d.doc, "Go"));
        QCOMPARE(d.tool->scene().items().size(), 1);
        const auto &word = d.tool->scene().items().first();
        QVERIFY(word.high[0] - word.low[0] > 0.4);
        QVERIFY(word.high[2] - word.low[2] > 0.05);
    }

    void everyKindOfProjectTakesThree_D()
    {
        for (const ProjectKind kind : { ProjectKind::Illustration, ProjectKind::Animation, ProjectKind::Webtoon, ProjectKind::Slides }) {
            Desk d;
            d.doc.setProjectKind(kind);
            QVERIFY(space::insertShape(d.doc, "sphere"));
        }
    }
};

QTEST_MAIN(TestSpaceTool)
#include "tst_space_tool.moc"
