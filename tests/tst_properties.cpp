#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "guides/GuideMath.h"
#include "panels/PanelRegistry.h"
#include "panels/guides/GuidesPanel.h"
#include "panels/onion/OnionSkinPanel.h"
#include "panels/properties/CameraPanel.h"
#include "panels/properties/LayerPropertiesPanel.h"
#include "tools/guide/GuideTool.h"
#include "widgets/OptionsForm.h"

#include <QCheckBox>
#include <QComboBox>
#include <QTemporaryDir>
#include <QTest>

using namespace wp;

class TestProperties : public QObject {
    Q_OBJECT

private slots:
    void panelsRegistered()
    {
        QStringList ids;
        for (const PanelInfo &p : PanelRegistry::panels())
            ids << p.id;
        for (const char *id : { "layerproperties", "camera", "onionskin", "guides" })
            QVERIFY2(ids.contains(QLatin1String(id)), id);
    }

    void transformKeysAndUndo()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        LayerPropertiesPanel panel(ctx);
        Layer *l = doc.currentLayer();
        QVERIFY(l);
        doc.setCurrentFrame(5);
        panel.setTransformValue(Channel::PosX, 40); // Animate mode: creates a key
        QVERIFY(l->transform.channel(Channel::PosX).hasKey(5));
        QCOMPARE(l->transform.channel(Channel::PosX).valueAt(5), 40.0);
        panel.toggleKey(Channel::PosX); // Remove
        QVERIFY(!l->transform.channel(Channel::PosX).hasKey(5));
        panel.toggleKey(Channel::PosX); // Add back
        QVERIFY(l->transform.channel(Channel::PosX).hasKey(5));
        panel.setTransformValue(Channel::PosX, 90);
        QCOMPARE(l->transform.channel(Channel::PosX).valueAt(5), 90.0);
        doc.undoStack()->undo();
        QCOMPARE(l->transform.channel(Channel::PosX).valueAt(5), 40.0);
        doc.undoStack()->redo();
        QCOMPARE(l->transform.channel(Channel::PosX).valueAt(5), 90.0);
        // Animate mode off: a static channel changes its base value without a key
        ViewOptions v = doc.viewOptions();
        v.animateMode = false;
        doc.setViewOptions(v);
        panel.setTransformValue(Channel::PosY, 12);
        QVERIFY(!l->transform.channel(Channel::PosY).hasKey(5));
        QCOMPARE(l->transform.channel(Channel::PosY).valueAt(5), 12.0);
    }

    void scaleAspectLock()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        LayerPropertiesPanel panel(ctx);
        Layer *l = doc.currentLayer();
        panel.setAspectLocked(true);
        panel.setTransformValue(Channel::ScaleX, 2.0);
        QCOMPARE(l->transform.channel(Channel::ScaleY).valueAt(0), 2.0);
        panel.setAspectLocked(false);
        panel.setTransformValue(Channel::ScaleX, 3.0);
        QCOMPARE(l->transform.channel(Channel::ScaleY).valueAt(0), 2.0);
    }

    void blendOpacityArtMode()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        LayerPropertiesPanel panel(ctx);
        Layer *l = doc.currentLayer();
        panel.setBlendMode(int(BlendMode::Multiply));
        QCOMPARE(l->blend, BlendMode::Multiply);
        panel.setOpacity(40);
        QCOMPARE(l->transform.channel(Channel::Opacity).valueAt(0), 40.0);
        QCOMPARE(l->artMode[size_t(ArtLayer::Colour)], ArtMode::Bitmap); // New layers are raster
        panel.setArtMode(ArtLayer::Colour, ArtMode::Vector);
        QCOMPARE(l->artMode[size_t(ArtLayer::Colour)], ArtMode::Vector);
        panel.setLayerName(QStringLiteral("Hero"));
        QCOMPARE(l->name, QStringLiteral("Hero"));
        panel.setLayerLocked(true);
        QVERIFY(l->locked);
        doc.undoStack()->undo();
        QVERIFY(!l->locked);
        doc.undoStack()->undo();
        QCOMPARE(l->name == QStringLiteral("Hero"), false);
        doc.undoStack()->undo();
        QCOMPARE(l->artMode[size_t(ArtLayer::Colour)], ArtMode::Bitmap);
        panel.makeCurrentArtLayer(ArtLayer::Overlay);
        QCOMPARE(doc.currentArtLayer(), ArtLayer::Overlay);
    }

    void blendHoverIsTransient()
    {
        Document doc;
        doc.setSceneSettings(128, 128, 24, 2, Qt::white);
        auto paint = [&](const QColor &colour) {
            auto *l = doc.currentLayer();
            const auto name = doc.createDrawing(l->uid, 0);
            auto &bitmap = l->findDrawing(name)->layer(ArtLayer::Line).bitmap;
            bitmap.origin = { -32, -32 };
            bitmap.setImage(QImage(64, 64, QImage::Format_ARGB32_Premultiplied));
            bitmap.edit().fill(colour);
        };
        paint(Qt::red);
        doc.addLayer(LayerType::Drawing, "top");
        paint(Qt::blue);
        CanvasView canvas(&doc);
        canvas.resize(256, 256);
        AppContext ctx;
        ctx.doc = &doc;
        ctx.canvas = &canvas;
        LayerPropertiesPanel panel(ctx);
        panel.show();
        auto *combo = panel.findChild<QComboBox *>("layerBlendMode");
        QVERIFY(combo);
        const auto original = canvas.renderDirect();
        const auto count = doc.undoStack()->index();
        combo->showPopup();
        combo->highlighted(int(BlendMode::Multiply));
        QVERIFY(canvas.renderDirect() != original);
        QCOMPARE(doc.currentLayer()->blend, BlendMode::Normal);
        QCOMPARE(doc.undoStack()->index(), count);
        combo->hidePopup();
        QCOMPARE(canvas.renderDirect(), original);
        QCOMPARE(doc.undoStack()->index(), count);
        combo->showPopup();
        combo->highlighted(int(BlendMode::Multiply));
        combo->activated(int(BlendMode::Multiply));
        combo->hidePopup();
        QCOMPARE(doc.currentLayer()->blend, BlendMode::Multiply);
        QCOMPARE(doc.undoStack()->index(), count + 1);
        doc.undoStack()->undo();
        QCOMPARE(canvas.renderDirect(), original);
    }

    void effects()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        LayerPropertiesPanel panel(ctx);
        Layer *l = doc.currentLayer();
        panel.addEffect(LayerEffect::Type::Blur);
        panel.addEffect(LayerEffect::Type::Tint);
        QCOMPARE(l->effects.size(), 2);
        panel.setEffectParam(0, QStringLiteral("radius"), 20.0);
        QCOMPARE(l->effects[0].params.value(QStringLiteral("radius")).toDouble(), 20.0);
        panel.moveEffect(0, 1);
        QCOMPARE(l->effects[1].type, LayerEffect::Type::Blur);
        panel.setEffectEnabled(1, false);
        QVERIFY(!l->effects[1].enabled);
        panel.removeEffect(0);
        QCOMPARE(l->effects.size(), 1);
        doc.undoStack()->undo();
        QCOMPARE(l->effects.size(), 2);
    }

    void noLayerRobust()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        LayerPropertiesPanel panel(ctx);
        doc.setCurrentLayer(0);
        doc.removeLayer(doc.scene().root->children.front()->uid);
        panel.setOpacity(10); // Must not crash
        panel.addEffect(LayerEffect::Type::Glow);
        doc.undoStack()->undo();
    }

    void cameraKeys()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        CameraPanel panel(ctx);
        doc.setCurrentFrame(3);
        panel.setField(CameraPanel::PanX, 25);
        panel.toggleKey(CameraPanel::Zoom);
        QVERIFY(doc.scene().camera.channel(Channel::ScaleX).hasKey(3));
        QVERIFY(doc.scene().camera.channel(Channel::ScaleY).hasKey(3));
        panel.setField(CameraPanel::Zoom, 2.0);
        QCOMPARE(doc.scene().camera.channel(Channel::ScaleY).valueAt(3), 2.0);
        QCOMPARE(panel.fieldValue(CameraPanel::PanX), 25.0);
        panel.resetCamera();
        QVERIFY(!doc.scene().camera.isAnimated());
        QCOMPARE(doc.scene().camera.channel(Channel::PosX).valueAt(3), 0.0);
        doc.undoStack()->undo();
        QVERIFY(doc.scene().camera.isAnimated());
    }

    void onionSettings()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        OnionSkinPanel panel(ctx);
        panel.applyOnion([](OnionSkinSettings &s) {
            s.enabled = true;
            s.previous = 4;
            s.mode = OnionSkinSettings::Mode::Outline;
        });
        QVERIFY(doc.onionSkin().enabled);
        QCOMPARE(doc.onionSkin().previous, 4);
        panel.applyView([](ViewOptions &v) { v.lightTable = true; });
        QVERIFY(doc.viewOptions().lightTable);
        // Widgets follow the document
        QCOMPARE(panel.findChild<QComboBox *>(QStringLiteral("onionMode"))->currentIndex(), 1);
        auto *cb = panel.findChild<QCheckBox *>(QStringLiteral("onionAllLayers"));
        QVERIFY(cb && !cb->isChecked());
        cb->setChecked(true); // Widget drives the document
        QVERIFY(doc.onionSkin().allLayers);
        auto *cycle = panel.findChild<QCheckBox *>(QStringLiteral("onionCycle"));
        QVERIFY(cycle && !cycle->isChecked());
        cycle->click();
        QVERIFY(doc.onionSkin().cycle);
        OnionSkinSettings s = doc.onionSkin();
        s.byDrawings = false;
        s.cycle = false;
        doc.setOnionSkin(s);
        QVERIFY(!cycle->isChecked());
        QCOMPARE(panel.findChild<QComboBox *>(QStringLiteral("onionCount"))->currentIndex(), 1);
    }

    void guideAreaFromSelection()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        GuidesPanel panel(ctx);
        panel.addGuide(Guide::Type::Ruler);
        QPainterPath path;
        path.addRect(QRectF(5, 10, 64, 72));
        doc.setSelection(SelectionMask::fromPath(path), QStringLiteral("Test"));
        auto *check = panel.findChild<QCheckBox *>(QStringLiteral("limitGuideArea"));
        QVERIFY(check && !check->isChecked());
        check->click();
        QCOMPARE(doc.scene().guides.last().area, doc.selection().outline().boundingRect());
        doc.undoStack()->undo();
        QVERIFY(doc.scene().guides.last().area.isEmpty());
    }

    void guidesPanel()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        GuidesPanel panel(ctx);
        const Uid a = panel.addGuide(Guide::Type::Perspective2);
        const Uid b = panel.addGuide(Guide::Type::Ruler);
        QCOMPARE(doc.scene().guides.size(), 2);
        QCOMPARE(panel.selectedUid(), b);
        panel.modifySelected(
            QStringLiteral("t"), [](Guide &g) { g.angle = 33; }, QStringLiteral("k"));
        QCOMPARE(doc.scene().guides[1].angle, 33.0);
        panel.moveSelected(-1);
        QCOMPARE(doc.scene().guides[0].uid, b);
        panel.duplicateSelected();
        QCOMPARE(doc.scene().guides.size(), 3);
        panel.removeSelected();
        QCOMPARE(doc.scene().guides.size(), 2);
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().guides.size(), 3);
        panel.selectGuide(a);

        // Import/export round trip
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("g.wpguides"));
        QVERIFY(panel.exportGuides(path));
        QCOMPARE(panel.importGuides(path), 3);
        QCOMPARE(doc.scene().guides.size(), 6);
        QCOMPARE(panel.importGuides(dir.filePath(QStringLiteral("missing.wpguides"))), -1);
        for (Guide::Type t : { Guide::Type::SquareGrid, Guide::Type::Isometric,
                 Guide::Type::Perspective1, Guide::Type::Perspective3Bird,
                 Guide::Type::Perspective3Worm, Guide::Type::SymmetryVertical,
                 Guide::Type::SymmetryHorizontal, Guide::Type::SymmetryQuad })
            QVERIFY(panel.addGuide(t) != 0);
        doc.resetScene(Scene::createDefault()); // Panel must survive a reset
        QCOMPARE(panel.selectedUid(), Uid(0));
    }

    void guideToolMovesVanishingPoint()
    {
        Document doc;
        Guide g = Guide::create(Guide::Type::Perspective2);
        doc.modifyGuides(QStringLiteral("add"), [&](QVector<Guide> &gs) { gs.push_back(g); });
        GuideTool tool;
        tool.setContext(&doc, nullptr, nullptr);
        ToolEvent e;
        e.stagePos = QPointF(-796, 3); // Within 8 px of vp1 (-800, 0)
        tool.press(e);
        QVERIFY(tool.isDragging());
        e.stagePos = QPointF(-500, 120);
        tool.move(e);
        tool.release(e);
        const Guide &moved = doc.scene().guides[0];
        QVERIFY(qAbs(moved.vp1.x() - (-500 - 4)) < 1e-6 || qAbs(moved.vp1.x() + 500) < 5);
        QCOMPARE(moved.horizonY, moved.vp1.y());
        QCOMPARE(moved.vp2.y(), moved.vp1.y());
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().guides[0].vp1, QPointF(-800, 0));

        // Too far: nothing grabbed
        ToolEvent miss;
        miss.stagePos = QPointF(0, 400);
        tool.press(miss);
        QVERIFY(!tool.isDragging());

        // Locked guides are not grabbed
        doc.modifyGuides(QStringLiteral("lock"), [](QVector<Guide> &gs) { gs[0].locked = true; });
        e.stagePos = QPointF(-800, 0);
        tool.press(e);
        QVERIFY(!tool.isDragging());
    }

    void guideToolRotatesRuler()
    {
        Document doc;
        Guide r = Guide::create(Guide::Type::Ruler);
        doc.modifyGuides(QStringLiteral("add"), [&](QVector<Guide> &gs) { gs.push_back(r); });
        GuideTool tool;
        tool.setContext(&doc, nullptr, nullptr);
        ToolEvent e;
        e.modifiers = Qt::ShiftModifier;
        e.stagePos = QPointF(100, 0); // On the ruler line
        tool.press(e);
        QVERIFY(tool.isDragging());
        e.stagePos = QPointF(0, 100);
        tool.move(e);
        tool.release(e);
        QVERIFY(qAbs(doc.scene().guides[0].angle - 90.0) < 1e-6);
        QCOMPARE(doc.scene().guides[0].origin, QPointF(0, 0));
    }

    void constrainPicksClosestDirection()
    {
        Guide g = Guide::create(Guide::Type::Perspective1);
        g.vp1 = QPointF(0, -1000);
        const QPointF out = guides::constrain({ g }, QPointF(0, 0), QPointF(5, -100));
        QVERIFY(qAbs(out.x()) < 1e-6); // Snapped to the vertical vanishing line
    }
};

QTEST_MAIN(TestProperties)
#include "tst_properties.moc"
