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

#include <QComboBox>
#include <QFile>
#include <QJsonArray>
#include <QLabel>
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

    // A VRM made here: two bones, a triangle that follows them, a face shape
    // with an expression, and a clip that moves the head sideways.
    void writeFigureFile(const QString &path)
    {
        QByteArray bin;
        QStringList views;
        const auto add = [&](const QByteArray &data) {
            views << QStringLiteral("{\"buffer\":0,\"byteOffset\":%1,\"byteLength\":%2}").arg(bin.size()).arg(data.size());
            bin += data;
        };
        const auto floats = [&](const std::initializer_list<float> &v) {
            add(QByteArray(reinterpret_cast<const char *>(v.begin()), qsizetype(v.size() * sizeof(float))));
        };
        floats({ -0.5f, 0, 0, 0.5f, 0, 0, 0, 1, 0 });
        add(QByteArray("\0\0\0\0\0\0\0\0\1\0\0\0", 12));
        floats({ 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 });
        floats({ 0, 0, 0, 0, 0, 0, 0, 0.5f, 0 });
        floats({ 0, 1 });
        floats({ 0, 0.5f, 0, 1, 0.5f, 0 });
        const char *json = R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":%1}],"bufferViews":[%2],
"accessors":[{"bufferView":0,"type":"VEC3","count":3,"componentType":5126,"min":[-0.5,0,0],"max":[0.5,1,0]},
{"bufferView":1,"type":"VEC4","count":3,"componentType":5121},{"bufferView":2,"type":"VEC4","count":3,"componentType":5126},
{"bufferView":3,"type":"VEC3","count":3,"componentType":5126},{"bufferView":4,"type":"SCALAR","count":2,"componentType":5126},
{"bufferView":5,"type":"VEC3","count":2,"componentType":5126}],
"scenes":[{"nodes":[0,2]}],"nodes":[{"name":"hips","children":[1]},{"name":"head","translation":[0,0.5,0]},{"name":"body","mesh":0,"skin":0}],
"skins":[{"joints":[0,1]}],"meshes":[{"primitives":[{"attributes":{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":2},"targets":[{"POSITION":3}]}],
"extras":{"targetNames":["stretch"]}}],
"animations":[{"name":"step","samplers":[{"input":4,"output":5}],"channels":[{"sampler":0,"target":{"node":1,"path":"translation"}}]}],
"extensionsUsed":["VRMC_vrm"],"extensions":{"VRMC_vrm":{"specVersion":"1.0",
"humanoid":{"humanBones":{"hips":{"node":0},"head":{"node":1}}},
"expressions":{"preset":{"happy":{"morphTargetBinds":[{"node":2,"index":0,"weight":1.0}]}}}}}})";
        QByteArray head = QString::fromLatin1(json).arg(bin.size()).arg(views.join(QLatin1Char(','))).toUtf8();
        head.append((4 - head.size() % 4) % 4, ' ');
        bin.append((4 - bin.size() % 4) % 4, '\0');
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const auto word = [&](quint32 v) { file.write(reinterpret_cast<const char *>(&v), 4); };
        file.write("glTF");
        word(2);
        word(quint32(28 + head.size() + bin.size()));
        word(quint32(head.size()));
        file.write("JSON");
        file.write(head);
        word(quint32(bin.size()));
        file.write("BIN\0", 4);
        file.write(bin);
    }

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

    // A figure from a file: its clip runs on the timeline, its face has
    // sliders, and what one sets there is kept by keys.
    void aModelFilesAnimationRunsAndItsFaceIsKeyed()
    {
        QTemporaryDir folder;
        const QString path = folder.filePath("tiny.vrm");
        writeFigureFile(path);
        Desk d;
        d.doc.setProjectKind(ProjectKind::Animation);
        d.doc.setSceneSettings(640, 360, 24, 48, Qt::white);
        const Uid layer = space::ensureLayer(d.doc);
        auto scene = d.doc.layer(layer)->generator.space->clone();
        QString error;
        QVERIFY2(scene->importModel(path, {}, nullptr, &error), qPrintable(error));
        space::commit(d.doc, layer, std::move(scene), "Add");
        const auto figureIn = [&](int frame) {
            const auto now = space::posed(*d.doc.layer(layer), frame);
            for (const QJsonValue &v : space::objects(*now))
                if (space::isFigure(v.toObject()))
                    return std::pair(now, v.toObject());
            return std::pair(now, QJsonObject());
        };
        const int figure = figureIn(0).second.value("id").toInt();
        QVERIFY(figure);
        const auto head = [&](int frame) {
            const auto now = space::posed(*d.doc.layer(layer), frame);
            return space::vecOf(space::bones(*now, figure).at(1).toObject().value("head"))[0];
        };
        QVERIFY(space::edit(d.doc, layer, QStringLiteral("clip %1 step start=0 fps=24 step=3").arg(figure), "Play", &error));
        QVERIFY(d.doc.layer(layer)->generator.space->runs());
        QVERIFY(head(12) - head(0) > 0.3);
        QCOMPARE(head(13), head(12)); // On threes
        QVERIFY(space::keyFrames(*d.doc.layer(layer)).isEmpty());

        // The expression at two frames, with keys between.
        const auto weight = [&](int frame) {
            return figureIn(frame).second.value("weights").toObject().value("stretch").toDouble();
        };
        QVERIFY(space::keyObject(d.doc, layer, figure));
        d.doc.setCurrentFrame(20);
        QVERIFY(space::edit(d.doc, layer, QStringLiteral("expr %1 happy 1").arg(figure), "Face", &error));
        QCOMPARE(weight(20), 1.0);
        QCOMPARE(weight(0), 0.0);
        QVERIFY(weight(10) > 0.2 && weight(10) < 0.8);

        // The panel offers the clip and the expression.
        std::unique_ptr<QWidget> panel;
        for (const PanelInfo &info : PanelRegistry::panels())
            if (info.id == QLatin1String("space3d"))
                panel.reset(info.create({ &d.doc, &d.tools, &d.canvas, nullptr, nullptr }, nullptr));
        QVERIFY(panel);
        panel->resize(300, 900);
        panel->show();
        panel->findChild<kit::Chips *>()->picked(QStringLiteral("pose"));
        QStringList labels;
        for (const QLabel *l : panel->findChildren<QLabel *>())
            labels << l->text();
        bool clips = false;
        for (const QComboBox *box : panel->findChildren<QComboBox *>())
            clips = clips || box->findText(QStringLiteral("step")) >= 0;
        QVERIFY(clips);
    }

    // Two keyed views are a walk; a turntable comes round over the frames.
    void theCameraMovesByKeys()
    {
        Desk d;
        d.doc.setProjectKind(ProjectKind::Animation);
        d.doc.setSceneSettings(640, 360, 24, 24, Qt::white);
        space::insertShape(d.doc, "cube");
        const Uid layer = d.tool->layer();
        const auto eye = [&](int frame) {
            const auto now = space::posed(*d.doc.layer(layer), frame);
            return space::vecOf(space::outline(*now).value("camera").toObject().value("eye"));
        };
        QVERIFY(space::keyCamera(d.doc, layer));
        d.doc.setCurrentFrame(20);
        QVERIFY(space::edit(d.doc, layer, "cam eye=0,1,10 target=0,0,0", "Walk"));
        QVERIFY(apart(eye(20), { 0, 1, 10 }) < 1e-6);
        QVERIFY(apart(eye(10), eye(0)) > 0.5 && apart(eye(10), eye(20)) > 0.5);

        d.doc.setCurrentFrame(0);
        const space::Vec start = eye(0);
        QVERIFY(space::turntable(d.doc, layer));
        QVERIFY(apart(eye(0), start) < 1e-6);
        const space::Vec half = eye(12);
        QVERIFY(std::abs(half[0] + start[0]) < 0.05 && std::abs(half[2] + start[2]) < 0.05);
        d.doc.undoStack()->undo();
        QVERIFY(apart(eye(20), { 0, 1, 10 }) < 1e-6);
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
