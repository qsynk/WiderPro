// Posing: ready poses, one's own, keys in an animation and the 3D panel.

#include "app/space/SpaceDoc.h"
#include "app/space/SpaceInsert.h"
#include "app/space/SpacePoses.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "panels/PanelRegistry.h"
#include "widgets/OptionsForm.h"
#include "tools/ToolManager.h"
#include "tools/space/SpaceTool.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QUndoStack>
#include <QtTest>

#include <memory>

using namespace wp;
using wp::space::operator-;

namespace {

    struct Desk {
        Document doc;
        CanvasView canvas { &doc };
        ToolManager tools { &doc, &canvas };
        space::SpaceTool *tool = nullptr;

        Desk()
        {
            canvas.setToolManager(&tools);
            canvas.resize(1200, 800);
            canvas.show();
            canvas.setZoom(0.5);
            tools.setCurrentTool(QStringLiteral("space"));
            tool = space::SpaceTool::of(&tools);
        }
        std::shared_ptr<const Scene3D> now() const
        {
            return space::posed(*doc.scene().findLayer(tool->layer()), doc.currentFrame());
        }
        int figure() const { return space::objects(*now()).first().toObject().value("id").toInt(); }
        space::Vec joint(const char *human) const
        {
            const auto s = now();
            for (const QJsonValue &b : space::bones(*s, figure()))
                if (b.toObject().value("human").toString() == QLatin1String(human))
                    return space::vecOf(b.toObject().value("head"));
            return {};
        }
        bool pose(const char *id)
        {
            return space::edit(doc, tool->layer(), space::poseScript(*now(), figure(), id), "pose");
        }
        void drag(const QPointF &from, const QPointF &to)
        {
            ToolEvent e;
            e.viewPos = from;
            e.button = Qt::LeftButton;
            e.buttons = Qt::LeftButton;
            tool->press(e);
            e.viewPos = to;
            tool->move(e);
            tool->release(e);
        }
    };

    double apart(const space::Vec &a, const space::Vec &b) { return space::length(a - b); }

} // namespace

class TestSpacePose : public QObject {
    Q_OBJECT

private slots:
    void everyReadyPoseStandsOnTheFloor()
    {
        Desk d;
        space::insertShape(d.doc, "mannequin");
        for (const space::Pose &p : space::poses()) {
            if (p.own)
                continue;
            QVERIFY2(d.pose(qPrintable(p.id)), qPrintable(p.id));
            double low = 1e9;
            for (const QJsonValue &b : space::bones(*d.now(), d.figure()))
                low = std::min({ low, space::vecOf(b.toObject().value("head"))[1],
                    space::vecOf(b.toObject().value("tail"))[1] });
            if (p.id != "jump")
                QVERIFY2(low > -0.06 && low < 0.14, qPrintable(p.id + QString::number(low)));
        }
        d.pose("sit");
        // Thighs level, shins down.
        QVERIFY(std::abs(d.joint("leftUpperLeg")[1] - d.joint("leftLowerLeg")[1]) < 0.02);
        d.pose("reach");
        QVERIFY(d.joint("rightHand")[1] > d.joint("head")[1] + 0.2);
        d.pose("lie");
        QVERIFY(d.joint("head")[1] < 0.4);
    }

    void onesOwnPoseIsKeptForEveryProject()
    {
        QTemporaryDir folder;
        space::setPoseFolder(folder.path());
        space::Vec hand;
        {
            Desk d;
            space::insertShape(d.doc, "mannequin");
            d.pose("wave");
            hand = d.joint("rightHand") - d.joint("hips");
            QVERIFY(space::savePose(*d.now(), d.figure(), "Hello / there"));
        }
        Desk d;
        space::insertShape(d.doc, "mannequin");
        const auto all = space::poses();
        QVERIFY(all.last().own);
        QCOMPARE(all.last().name, QStringLiteral("Hello  there"));
        QVERIFY(d.pose(qPrintable(all.last().id)));
        QVERIFY(apart(d.joint("rightHand") - d.joint("hips"), hand) < 0.01);
        QVERIFY(space::removePose(all.last().id));
        QVERIFY(!space::poses().last().own);
        space::setPoseFolder({});
    }

    void aKeyedFigureTakesKeysWhereverItIsPosed()
    {
        Desk d;
        d.doc.setProjectKind(ProjectKind::Animation);
        d.doc.setSceneSettings(1920, 1080, 24, 48, Qt::white);
        space::insertShape(d.doc, "mannequin");
        const Uid layer = d.tool->layer();
        const space::Vec low = d.joint("leftHand");
        QVERIFY(space::keyObject(d.doc, layer, d.figure()));
        QCOMPARE(space::keyFrames(*d.doc.layer(layer)), QList<int> { 0 });

        d.doc.setCurrentFrame(12);
        const auto hand = d.tool->jointInView("leftHand");
        QVERIFY(hand);
        d.drag(*hand, *hand + QPointF(60, -140));
        QCOMPARE(space::keyFrames(*d.doc.layer(layer)), (QList<int> { 0, 12 }));
        const space::Vec high = d.joint("leftHand");
        QVERIFY(high[1] > low[1] + 0.2);
        d.doc.setCurrentFrame(0);
        QVERIFY(apart(d.joint("leftHand"), low) < 0.01);
        d.doc.setCurrentFrame(6);
        QVERIFY(d.joint("leftHand")[1] > low[1] + 0.05 && d.joint("leftHand")[1] < high[1]);

        space::moveKeys(d.doc, layer, 12, 24);
        d.doc.setCurrentFrame(24);
        QVERIFY(apart(d.joint("leftHand"), high) < 0.01);
        QVERIFY(space::removeKeys(d.doc, layer, d.figure()));
        QCOMPARE(space::keyFrames(*d.doc.layer(layer)), QList<int> { 0 });
        d.doc.undoStack()->undo();
        QCOMPARE(space::keyFrames(*d.doc.layer(layer)), (QList<int> { 0, 24 }));
    }

    void anIllustrationKeepsNoKeys()
    {
        Desk d;
        d.doc.setProjectKind(ProjectKind::Illustration);
        space::insertShape(d.doc, "mannequin");
        const auto hand = d.tool->jointInView("leftHand");
        d.drag(*hand, *hand + QPointF(20, -80));
        QVERIFY(d.doc.currentLayer()->generator.tracks.isEmpty());
    }

    void thePanelBuildsEveryPageAndFollowsTheScene()
    {
        Desk d;
        QWidget window;
        std::unique_ptr<QWidget> panel;
        const AppContext ctx { &d.doc, &d.tools, &d.canvas, nullptr, nullptr };
        for (const PanelInfo &info : PanelRegistry::panels())
            if (info.id == "space3d")
                panel.reset(info.create(ctx, &window));
        QVERIFY(panel);
        window.resize(280, 900);
        panel->resize(260, 880);
        window.show();
        panel.release();
        QWidget *p = window.findChild<QWidget *>();
        auto *tabs = window.findChild<kit::Chips *>();
        QVERIFY(p && tabs);
        const auto page = [&](const char *id) {
            emit tabs->picked(id);
            QCoreApplication::processEvents();
            return window.findChildren<OptionsForm *>().size();
        };
        for (const char *tab : { "objects", "pose", "look" })
            QVERIFY(page(tab) >= 1);
        space::insertShape(d.doc, "mannequin");
        space::insertShape(d.doc, "cube");
        for (const char *tab : { "objects", "pose", "look" }) {
            QVERIFY(page(tab) >= 1);
            QTest::qWait(30);
        }
        d.tool->choose(d.figure(), "leftHand");
        page("pose");
        QTest::qWait(50);
    }
};

QTEST_MAIN(TestSpacePose)
#include "tst_space_pose.moc"
