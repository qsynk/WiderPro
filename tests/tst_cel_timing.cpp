#include "app/CommandRegistry.h"
#include "canvas/CameraPath.h"
#include "canvas/CanvasView.h"
#include "core/CelTiming.h"
#include "panels/CelPreview.h"
#include "tools/CelNavigation.h"
#include "tools/ToolManager.h"
#include "tools/ToolSupport.h"

#include <QCheckBox>
#include <QPainter>
#include <QSettings>
#include <QMouseEvent>
#include <QStandardPaths>
#include <QTest>
#include <QUndoStack>

using namespace wp;

class TestCelTiming : public QObject {
    Q_OBJECT
    static Layer *setup(Document &doc)
    {
        doc.setSceneSettings(100, 80, 24, 8, Qt::white);
        auto *l = doc.currentLayer();
        l->drawings.clear();
        for (QString name : QStringList { "A", "B" }) {
            Drawing d;
            d.name = name;
            d.mark = DrawingMark::Key;
            d.pivot = { 10, 20 };
            l->drawings[name] = d;
        }
        l->exposure = { "A", "A", "A", "", "B", "B", "B", "B" };
        doc.undoStack()->clear();
        return l;
    }
private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName("WiderProTests");
        QCoreApplication::setApplicationName("CelTiming");
    }
    void cleanup() { QSettings().remove("timeline/extendOnDraw"); }
    void split()
    {
        Document doc;
        auto *l = setup(doc);
        auto before = l->exposure;
        doc.setCurrentFrame(5);
        QCOMPARE(timing::splitHolds(doc, false), 1);
        QCOMPARE(l->exposure, QVector<QString>({ "A", "A", "A", "", "B", "1", "1", "1" }));
        QCOMPARE(l->drawingAt(6)->pivot, QPointF(10, 20));
        QCOMPARE(doc.undoStack()->count(), 1);
        doc.undoStack()->undo();
        QCOMPARE(l->exposure, before);
        QVERIFY(!l->findDrawing("1"));
        QCOMPARE(timing::splitHolds(doc, true), 2);
        QCOMPARE(l->exposure, QVector<QString>({ "A", "A", "1", "", "B", "B", "2", "2" }));
        QCOMPARE(l->drawingAt(2)->mark, DrawingMark::InBetween);
        QCOMPARE(l->drawingAt(1)->mark, DrawingMark::Key);
        doc.undoStack()->undo();
        doc.setCellSelection({ { l->uid }, 1, 7 });
        QCOMPARE(timing::splitHolds(doc, true), 1);
        QCOMPARE(l->exposure[2], QString("A"));
        l->locked = true;
        QCOMPARE(timing::splitHolds(doc, true), 0);
    }
    void stretch()
    {
        Document doc;
        auto *l = setup(doc);
        const auto before = l->exposure;
        l->cellNotes[6] = "tail";
        QVERIFY(timing::stretch(doc, { { l->uid }, 2, 3 }, 4).isEmpty());
        QCOMPARE(doc.scene().frameCount, 10);
        QCOMPARE(l->exposure, QVector<QString>({ "A", "A", "A", "A", "", "", "B", "B", "B", "B" }));
        QCOMPARE(l->cellNotes.value(8), QString("tail"));
        doc.undoStack()->undo();
        QCOMPARE(l->exposure, before);
        QCOMPARE(doc.scene().frameCount, 8);
        QCOMPARE(l->cellNotes.value(6), QString("tail"));
        QVERIFY(!timing::stretch(doc, { { l->uid }, 0, 2 }, 100000).isEmpty());
        QCOMPARE(l->exposure, before);
        QVERIFY(timing::stretch(doc, { { l->uid }, 0, 2 }, 1).isEmpty());
        QCOMPARE(l->exposure, QVector<QString>({ "A", "", "B", "B", "B", "B", "", "" }));
        QCOMPARE(l->cellNotes.value(4), QString("tail"));
    }
    void retime()
    {
        Document doc;
        auto *l = setup(doc);
        const auto before = l->exposure;
        auto &s = doc.scene();
        s.camera.channel(Channel::PosY).setKey(6, 123);
        s.cameraShake.endFrame = 7;
        l->transform.channel(Channel::PosX).setKey(5, 30);
        l->cellNotes[5] = "note";
        s.timesheet.dialogue.append(DialogueEntry { newUid(), 2, 7, "A", "line" });
        s.timesheet.memos[6] = "memo";
        doc.setCurrentFrame(5);
        QVERIFY(timing::retime(doc, 16, 48).isEmpty());
        QCOMPARE(s.fps, 48.);
        QCOMPARE(doc.currentFrame(), 10);
        QCOMPARE(s.timesheet.dialogue.first().end, 15);
        QCOMPARE(s.timesheet.dialogue.first().start, 4);
        QCOMPARE(s.timesheet.memos.value(12), QString("memo"));
        QCOMPARE(s.cameraShake.endFrame, 15);
        QVERIFY(s.camera.hasKeyAt(12));
        QVERIFY(l->transform.hasKeyAt(10));
        QCOMPARE(l->cellNotes.value(10), QString("note"));
        for (int i = 0; i < 16; ++i)
            QCOMPARE(l->exposure[i], before[i / 2]);
        QCOMPARE(doc.undoStack()->count(), 1);
        doc.undoStack()->undo();
        QCOMPARE(l->exposure, before);
        QCOMPARE(s.cameraShake.endFrame, 7);
        QVERIFY(s.camera.hasKeyAt(6));
        QVERIFY(l->transform.hasKeyAt(5));
        QCOMPARE(s.fps, 24.);
        QCOMPARE(s.timesheet.dialogue.first().end, 7);
        doc.undoStack()->redo();
        QVERIFY(timing::retime(doc, 8, 24).isEmpty());
        QCOMPARE(l->exposure, before);
        QCOMPARE(s.timesheet.dialogue.first().end, 7);
    }
    void navigate()
    {
        Document doc;
        auto *bottom = setup(doc);
        auto *top = doc.addLayer(LayerType::Drawing, "<ink>", 0, 0);
        doc.createDrawing(top->uid, 0);
        doc.setCurrentFrame(0);
        for (auto *l : { top, bottom }) {
            auto &b = l->drawingAt(0)->layer(ArtLayer::Colour).bitmap;
            b.setImage(QImage(10, 10, QImage::Format_ARGB32_Premultiplied));
            b.edit().fill(Qt::red);
            b.origin = { -5, -5 };
        }
        top->transform.channel(Channel::PosX).setBaseValue(3);
        const auto tip = celPreview(doc.scene(), top, 0);
        QVERIFY(tip.contains("data:image/png;base64,"));
        QVERIFY(tip.contains("&lt;ink&gt;"));
        QVERIFY(celPreview(doc.scene(), bottom, 3).isEmpty());
        CanvasView view(&doc);
        view.resize(320, 240);
        ToolManager tools(&doc, &view);
        view.setToolManager(&tools);
        tools.setCurrentTool("layer-picker");
        ToolEvent e;
        e.stagePos = { -4, 0 };
        tools.currentTool()->press(e);
        QCOMPARE(doc.currentLayerUid(), bottom->uid);
        e.stagePos = { 0, 0 };
        tools.currentTool()->press(e);
        QCOMPARE(doc.currentLayerUid(), top->uid);
        e.modifiers = Qt::AltModifier;
        tools.currentTool()->press(e);
        QCOMPARE(doc.currentLayerUid(), bottom->uid);
        top->visible = false;
        e.modifiers = Qt::NoModifier;
        tools.currentTool()->press(e);
        QCOMPARE(doc.currentLayerUid(), bottom->uid);
        tools.setCurrentTool("scrub");
        auto *box = qobject_cast<QCheckBox *>(tools.currentTool()->createOptionsBar(&view));
        QVERIFY(box);
        box->click();
        QCOMPARE(pinnedCel(tools.currentTool()).layer, bottom->uid);
        doc.setCurrentFrame(3);
        const auto fixed = view.renderDirect();
        box->click();
        QVERIFY(fixed != view.renderDirect());
        QCOMPARE(doc.currentFrame(), 3);
        doc.setCurrentFrame(0);
        QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, { 60, 60 });
        auto dragTo = [&](QPointF pos) {
            QMouseEvent move(QEvent::MouseMove, pos, view.mapToGlobal(pos), Qt::NoButton,
                Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(&view, &move);
        };
        dragTo({ 84, 60 });
        QCOMPARE(doc.currentFrame(), 3);
        dragTo({ 100, 60 });
        QCOMPARE(doc.currentFrame(), 5);
        QTest::keyClick(&view, Qt::Key_Escape);
        QCOMPARE(doc.currentFrame(), 0);
        QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, { 100, 60 });
        QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, { 60, 60 });
        QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, { 160, 60 });
        QCOMPARE(doc.currentFrame(), 7);
    }

    void camera()
    {
        Document doc;
        setup(doc);
        CanvasView view(&doc);
        view.resize(320, 240);
        AppContext c;
        c.doc = &doc;
        c.canvas = &view;
        CommandInfo toggle;
        for (const auto &cmd : CommandRegistry::commands())
            if (cmd.id == "view.cameraPath")
                toggle = cmd;
        QVERIFY(toggle.run);
        auto render = [&] {
            QImage image(view.size(), QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter p(&image);
            paintCameraPath(view, p);
            p.end();
            return image;
        };
        const auto empty = render();
        toggle.run(c);
        QVERIFY(toggle.checked(c));
        const auto still = render();
        QVERIFY(still != empty);
        doc.modifyCamera("Pan", [](LayerTransform &t) {
            t.channel(Channel::PosX).setKey(0, 0);
            t.channel(Channel::PosX).setKey(7, 60);
        });
        QVERIFY(render() != still);
        doc.undoStack()->undo();
        QCOMPARE(render(), still);
        toggle.run(c);
        QCOMPARE(render(), empty);
    }

    void gap()
    {
        Document doc;
        auto *l = setup(doc);
        l->exposure[2].clear();
        doc.setCurrentFrame(3);
        const auto before = l->exposure;
        timing::setExtendOnDraw(true);
        DrawingEdit edit(&doc);
        edit.setExtendOnDraw(true);
        QVERIFY(edit.begin());
        QCOMPARE(l->exposure[2], QString("A"));
        QCOMPARE(edit.drawing()->name, QString("A"));
        edit.drawing()->pivot = { 7, 8 };
        edit.cancel();
        QCOMPARE(l->exposure, before);
        QCOMPARE(l->drawingAt(1)->pivot, QPointF(10, 20));
        QCOMPARE(doc.undoStack()->count(), 0);
        QVERIFY(edit.begin());
        edit.drawing()->pivot = { 7, 8 };
        edit.commit("stroke");
        QCOMPARE(l->exposure[3], QString("A"));
        QCOMPARE(l->drawingAt(0)->pivot, QPointF(7, 8));
        QCOMPARE(doc.undoStack()->count(), 1);
        doc.undoStack()->undo();
        QCOMPARE(l->exposure, before);
        QCOMPARE(l->drawingAt(0)->pivot, QPointF(10, 20));
        QVERIFY(edit.begin());
        edit.cancel();
        QVERIFY(doc.undoStack()->canRedo());
        timing::setExtendOnDraw(false);
        QVERIFY(edit.begin());
        QVERIFY(edit.drawing()->name != "A");
        edit.cancel();
        QCOMPARE(l->exposure, before);
    }
};
QTEST_MAIN(TestCelTiming)
#include "tst_cel_timing.moc"
