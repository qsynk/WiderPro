#include "core/Document.h"
#include "panels/PanelRegistry.h"
#include "panels/layers/LayerTreeModel.h"
#include "panels/layers/LayersPanel.h"
#include "panels/layers/SubLayersWidget.h"
#include "panels/timeline/TimelinePanel.h"
#include "widgets/OptionsForm.h"

#include "PerfSupport.h"
#include <QElapsedTimer>
#include <QScrollBar>
#include <QTest>

using namespace wp;

namespace {

AppContext contextFor(Document &doc)
{
    AppContext ctx;
    ctx.doc = &doc;
    return ctx;
}

// Scene with `count` layers: a group per 10 drawing layers.
std::unique_ptr<Scene> bigScene(int count)
{
    auto scene = std::make_unique<Scene>();
    scene->palettes.palettes.push_back(Palette::createDefault());
    Layer *group = nullptr;
    for (int i = 0; i < count; ++i) {
        if (i % 10 == 0) {
            auto g = std::make_unique<Layer>(LayerType::Group, QStringLiteral("Group %1").arg(i / 10));
            group = scene->root->addChild(std::move(g));
        }
        group->addChild(
            std::make_unique<Layer>(LayerType::Drawing, QStringLiteral("Layer %1").arg(i)));
    }
    scene->setFrameCount(24);
    return scene;
}

} // namespace

class TestLayers : public QObject {
    Q_OBJECT

private slots:
    void panelRegistered()
    {
        bool found = false;
        for (const PanelInfo &p : PanelRegistry::panels()) {
            if (p.id == QLatin1String("layers")) {
                found = true;
                QCOMPARE(p.area, Qt::RightDockWidgetArea);
                QCOMPARE(p.order, 15);
                QCOMPARE(p.tabGroup, QStringLiteral("right-top"));
            }
        }
        QVERIFY(found);
    }

    void emptyDocumentDoesNotCrash()
    {
        Document doc;
        LayersPanel panel(contextFor(doc));
        panel.show();
        doc.removeLayer(doc.currentLayerUid());
        panel.setSearchText(QStringLiteral("x"));
        panel.setSearchText({});
        panel.toggleVisible(12345);
        panel.setLayerOpacity(50);
        QVERIFY(panel.grab().width() > 0);
        doc.resetScene(Scene::createDefault());
        QVERIFY(panel.model()->totalRows() >= 1);
    }

    void rowCountsAndReparenting()
    {
        Document doc;
        LayersPanel panel(contextFor(doc));
        LayerTreeModel *m = panel.model();
        QCOMPARE(m->rowCount(), 1);
        Layer *group = doc.addLayer(LayerType::Group, QStringLiteral("Hair"));
        Layer *peg = doc.addLayer(LayerType::Peg, QStringLiteral("Rig"));
        Layer *d2 = doc.addLayer(LayerType::Drawing, QStringLiteral("Bangs"));
        QVERIFY(group && peg && d2);
        QCOMPARE(m->rowCount(), 4);
        QCOMPARE(m->totalRows(), 4);
        const Uid groupUid = group->uid;
        const Uid d2Uid = d2->uid;
        // Move into the group through the model (what drag & drop does).
        QVERIFY(m->moveLayerTo(d2Uid, m->indexForUid(groupUid), 0));
        QCOMPARE(m->rowCount(), 3);
        QCOMPARE(m->rowCount(m->indexForUid(groupUid)), 1);
        QCOMPARE(doc.layer(d2Uid)->parent->uid, groupUid);
        // Cannot move a group into its own child.
        QVERIFY(!m->moveLayerTo(groupUid, m->indexForUid(d2Uid), 0));
        // Not into a drawing layer either.
        QVERIFY(!m->moveLayerTo(peg->uid, m->indexForUid(d2Uid), 0));
        doc.undoStack()->undo();
        QCOMPARE(m->rowCount(), 4);
        QCOMPARE(m->rowCount(m->indexForUid(groupUid)), 0);
        doc.undoStack()->redo();
        QCOMPARE(m->rowCount(m->indexForUid(groupUid)), 1);
    }

    void searchKeepsParents()
    {
        Document doc;
        LayersPanel panel(contextFor(doc));
        LayerTreeModel *m = panel.model();
        Layer *group = doc.addLayer(LayerType::Group, QStringLiteral("Characters"));
        const Uid gu = group->uid;
        Layer *a = doc.addLayer(LayerType::Drawing, QStringLiteral("Hero line"));
        const Uid au = a->uid;
        doc.moveLayer(au, gu, 0);
        Layer *b = doc.addLayer(LayerType::Drawing, QStringLiteral("Villain"));
        const Uid bu = b->uid;
        doc.moveLayer(bu, gu, 0);
        doc.addLayer(LayerType::Drawing, QStringLiteral("Background"));
        const int all = m->totalRows();

        panel.setSearchText(QStringLiteral("hero"));
        QVERIFY(m->indexForUid(au).isValid());
        QVERIFY(m->indexForUid(gu).isValid()); // Parent kept
        QVERIFY(!m->indexForUid(bu).isValid());
        QCOMPARE(m->totalRows(), 2);
        QCOMPARE(m->indexForUid(au).parent(), m->indexForUid(gu));

        panel.setSearchText(QStringLiteral("characters")); // Matching group shows its children
        QVERIFY(m->indexForUid(bu).isValid());

        panel.setSearchText(QStringLiteral("zzz"));
        QCOMPARE(m->totalRows(), 0);
        panel.setSearchText({});
        QCOMPARE(m->totalRows(), all);

        panel.setDrawingLayersOnly(true);
        QVERIFY(m->indexForUid(gu).isValid()); // Group with drawing children stays
        panel.setDrawingLayersOnly(false);
        QCOMPARE(m->totalRows(), all);
    }

    void togglesAndUndo()
    {
        Document doc;
        LayersPanel panel(contextFor(doc));
        const Uid uid = doc.currentLayerUid();
        const Layer *l = doc.layer(uid);
        QVERIFY(l->visible && !l->locked && !l->shy);

        panel.toggleVisible(uid);
        QVERIFY(!l->visible);
        doc.undoStack()->undo();
        QVERIFY(l->visible);

        panel.toggleLocked(uid);
        QVERIFY(l->locked);
        doc.undoStack()->undo();
        QVERIFY(!l->locked);
        doc.undoStack()->redo();
        QVERIFY(l->locked);
        doc.undoStack()->undo();

        panel.toggleShy(uid);
        QVERIFY(l->shy);
        doc.undoStack()->undo();
        QVERIFY(!l->shy);

        panel.toggleSolo(uid);
        QCOMPARE(doc.viewOptions().soloLayer, uid);
        panel.toggleSolo(uid);
        QCOMPARE(doc.viewOptions().soloLayer, Uid(0));

        panel.setTagColor(uid, QColor(224, 93, 93));
        QCOMPARE(l->tagColor, QColor(224, 93, 93));
        doc.undoStack()->undo();
        QVERIFY(!l->tagColor.isValid());
    }

    void opacityAndBlend()
    {
        Document doc;
        LayersPanel panel(contextFor(doc));
        Layer *l = doc.currentLayer();
        const int before = doc.undoStack()->count();
        panel.setLayerOpacity(40);
        panel.setLayerOpacity(30);
        panel.setLayerOpacity(20);
        QCOMPARE(doc.undoStack()->count(), before + 1); // Merged
        QVERIFY(qAbs(l->transform.opacityAt(doc.currentFrame()) - 0.2) < 1e-6);
        panel.setLayerBlend(int(BlendMode::Multiply));
        QCOMPARE(l->blend, BlendMode::Multiply);
        doc.undoStack()->undo();
        QCOMPARE(l->blend, BlendMode::Normal);
    }

    void hideShyFiltersModelAndTimeline()
    {
        Document doc;
        LayersPanel panel(contextFor(doc));
        TimelineView timeline(&doc, nullptr);
        Layer *shy = doc.addLayer(LayerType::Drawing, QStringLiteral("Shy one"));
        panel.toggleShy(shy->uid);
        QCOMPARE(panel.model()->totalRows(), 2);
        QCOMPARE(timeline.rowCount(), 2);
        panel.setHideShyLayers(true);
        QVERIFY(doc.viewOptions().hideShyLayers);
        QCOMPARE(panel.model()->totalRows(), 1);
        QCOMPARE(timeline.rowCount(), 1);
        panel.setHideShyLayers(false);
        QCOMPARE(panel.model()->totalRows(), 2);
        QCOMPARE(timeline.rowCount(), 2);
    }

    void shyToggleRefreshesFilters()
    {
        Document doc;
        LayersPanel panel(contextFor(doc));
        TimelineView timeline(&doc, nullptr);
        Layer *a = doc.addLayer(LayerType::Drawing, QStringLiteral("Alpha"));
        const Uid uid = a->uid;
        panel.setHideShyLayers(true);
        QCOMPARE(panel.model()->totalRows(), 2);
        QCOMPARE(timeline.rowCount(), 2);
        panel.toggleShy(uid);
        QCOMPARE(panel.model()->totalRows(), 1);
        QCOMPARE(timeline.rowCount(), 1);
        doc.undoStack()->undo();
        QCOMPARE(panel.model()->totalRows(), 2);
        QCOMPARE(timeline.rowCount(), 2);
        doc.undoStack()->redo();
        QCOMPARE(panel.model()->totalRows(), 1);
        QCOMPARE(timeline.rowCount(), 1);
        doc.undoStack()->undo();

        // Rename under a search.
        panel.setHideShyLayers(false);
        panel.setSearchText(QStringLiteral("Alpha"));
        QCOMPARE(panel.model()->totalRows(), 1);
        doc.modifyLayer(uid, QStringLiteral("Rename"), [](Layer &x) { x.name = QStringLiteral("Zed"); });
        QCOMPARE(panel.model()->totalRows(), 0);
        doc.undoStack()->undo();
        QCOMPARE(panel.model()->totalRows(), 1);
    }

    void opacityMergeKeysAreScoped()
    {
        Document doc;
        LayersPanel panel(contextFor(doc));
        const int before = doc.undoStack()->count();
        doc.setCurrentFrame(1);
        panel.setLayerOpacity(50);
        doc.setCurrentFrame(5);
        panel.setLayerOpacity(30);
        QCOMPARE(doc.undoStack()->count(), before + 2);

        Layer *l = doc.currentLayer();
        const Uid s1 = doc.addSubLayer(
            l->uid, QStringLiteral("A"), SubLayerDef::Role::Normal, ArtLayer::Line, ArtMode::Vector);
        const Uid s2 = doc.addSubLayer(
            l->uid, QStringLiteral("B"), SubLayerDef::Role::Normal, ArtLayer::Line, ArtMode::Vector);
        SubLayersSection section(&doc);
        auto *slider = section.findChild<SliderSpin *>();
        QVERIFY(slider);
        const int n = doc.undoStack()->count();
        doc.setCurrentSubLayer(s1);
        emit slider->valueChanged(50);
        doc.setCurrentSubLayer(s2);
        emit slider->valueChanged(30);
        QCOMPARE(doc.undoStack()->count(), n + 2);
    }

    void expandAllEmitsOnce()
    {
        Document doc;
        LayersPanel panel(contextFor(doc));
        TimelineView timeline(&doc, nullptr);
        for (int i = 0; i < 5; ++i)
            doc.addLayer(LayerType::Group, QStringLiteral("G%1").arg(i));
        timeline.expandAll(false);
        int emitted = 0;
        connect(&doc, &Document::layersChanged, this, [&]() { ++emitted; });
        timeline.expandAll(true);
        QCOMPARE(emitted, 1);
    }

    void subLayerPresets_data()
    {
        QTest::addColumn<int>("index");
        QTest::addColumn<QString>("name");
        QTest::addColumn<int>("role");
        QTest::addColumn<int>("anchor");
        QTest::addColumn<int>("mode");
        QTest::addColumn<double>("opacity");
        QTest::newRow("rough") << 0 << "Rough" << int(SubLayerDef::Role::Rough) << int(ArtLayer::Line)
                               << int(ArtMode::Bitmap) << 0.5;
        QTest::newRow("clean") << 1 << "Clean" << int(SubLayerDef::Role::Normal)
                               << int(ArtLayer::Line) << int(ArtMode::Bitmap) << 1.0;
        QTest::newRow("trace") << 2 << "Colour Trace" << int(SubLayerDef::Role::ColourTrace)
                               << int(ArtLayer::Colour) << int(ArtMode::Bitmap) << 1.0;
        QTest::newRow("shadow") << 3 << "Shadow" << int(SubLayerDef::Role::Normal)
                                << int(ArtLayer::Colour) << int(ArtMode::Bitmap) << 1.0;
        QTest::newRow("notes") << 4 << "Notes" << int(SubLayerDef::Role::Notes)
                               << int(ArtLayer::Overlay) << int(ArtMode::Vector) << 1.0;
    }

    void subLayerPresets()
    {
        QFETCH(int, index);
        QFETCH(QString, name);
        QFETCH(int, role);
        QFETCH(int, anchor);
        QFETCH(int, mode);
        QFETCH(double, opacity);
        Document doc;
        const Uid layer = doc.currentLayerUid();
        const Uid sub = addSubLayerPreset(&doc, layer, index);
        QVERIFY(sub != 0);
        const SubLayerDef *d = doc.currentLayer()->subLayer(sub);
        QVERIFY(d);
        QCOMPARE(d->name, name);
        QCOMPARE(int(d->role), role);
        QCOMPARE(int(d->anchor), anchor);
        QCOMPARE(int(d->mode), mode);
        QCOMPARE(d->opacity, opacity);
        QCOMPARE(doc.currentSubLayer(), sub); // Becomes the edit target
        // One undo step removes it again.
        doc.undoStack()->undo();
        QVERIFY(!doc.currentLayer()->subLayer(sub));
    }

    void selectingSubLayerSetsTarget()
    {
        Document doc;
        LayersPanel panel(contextFor(doc));
        SubLayersList *list = panel.subLayers()->list();
        QCOMPARE(list->rowCount(), 4); // The four art layers
        const Uid rough = addSubLayerPreset(&doc, doc.currentLayerUid(), 0);
        const Uid notes = addSubLayerPreset(&doc, doc.currentLayerUid(), 4);
        QCOMPARE(list->rowCount(), 6);
        // Front to back: Overlay: Notes, Overlay; Line: Rough, Line; Colour; Underlay.
        QCOMPARE(list->rowAt(0).uid, notes);
        QVERIFY(list->rowAt(1).isArt && list->rowAt(1).art == ArtLayer::Overlay);
        QCOMPARE(list->rowAt(2).uid, rough);
        QVERIFY(list->rowAt(3).isArt && list->rowAt(3).art == ArtLayer::Line);

        list->activateRow(2);
        QCOMPARE(doc.currentSubLayer(), rough);
        QCOMPARE(list->currentRow(), 2);
        list->activateRow(3); // Back to the Line art layer itself
        QCOMPARE(doc.currentSubLayer(), Uid(0));
        QCOMPARE(doc.currentArtLayer(), ArtLayer::Line);
        list->activateRow(list->rowCount() - 1);
        QCOMPARE(doc.currentArtLayer(), ArtLayer::Underlay);

        // Edits are undoable.
        list->setSubLayerAnchor(rough, ArtLayer::Colour);
        QCOMPARE(doc.currentLayer()->subLayer(rough)->anchor, ArtLayer::Colour);
        doc.undoStack()->undo();
        QCOMPARE(doc.currentLayer()->subLayer(rough)->anchor, ArtLayer::Line);
        list->setArtMode(ArtLayer::Line, ArtMode::Bitmap);
        QCOMPARE(doc.currentLayer()->artMode[size_t(ArtLayer::Line)], ArtMode::Bitmap);
        list->removeSubLayer(rough);
        QCOMPARE(list->rowCount(), 5);
        // Non-drawing layer: no rows.
        doc.addLayer(LayerType::Group);
        QCOMPARE(list->rowCount(), 0);
    }

    void thousandLayersScale()
    {
        Document doc;
        doc.resetScene(bigScene(1200));
        LayersPanel panel(contextFor(doc));
        panel.resize(300, 700);
        panel.show();
        LayerTreeModel *m = panel.model();
        QCOMPARE(m->totalRows(), 1200 + 120);

        // Full structural rebuild.
        QElapsedTimer t;
        t.start();
        m->rebuild(true);
        qint64 rebuildMs = t.elapsed();
        for (int i = 0; i < 2 && rebuildMs >= wptest::perfLimitMs(100); ++i) { // Best of three
            t.start();
            m->rebuild(true);
            rebuildMs = std::min<qint64>(rebuildMs, t.elapsed());
        }
        qInfo() << "1200-layer model rebuild:" << rebuildMs << "ms";
        QVERIFY2(rebuildMs < wptest::perfLimitMs(100), qPrintable(QString::number(rebuildMs)));

        // Property refresh (no structure change) must be cheap too.
        t.start();
        doc.notifyLayersChanged();
        qint64 refreshMs = t.elapsed();
        for (int i = 0; i < 2 && refreshMs >= wptest::perfLimitMs(100); ++i) {
            t.start();
            doc.notifyLayersChanged();
            refreshMs = std::min<qint64>(refreshMs, t.elapsed());
        }
        qInfo() << "1200-layer refresh:" << refreshMs << "ms";
        QVERIFY2(refreshMs < wptest::perfLimitMs(100), qPrintable(QString::number(refreshMs)));

        // Scrolling: only visible rows are painted, so only they get thumbnails.
        panel.grab();
        QScrollBar *sb = panel.view()->verticalScrollBar();
        t.start();
        for (int i = 0; i < 10; ++i) {
            sb->setValue(sb->maximum() * i / 10);
            panel.view()->viewport()->grab();
        }
        const qint64 scrollMs = t.elapsed();
        qInfo() << "10 scroll steps:" << scrollMs << "ms";
        QVERIFY2(scrollMs < wptest::perfLimitMs(2000), qPrintable(QString::number(scrollMs)));
        m->renderPendingThumbnails();
        QVERIFY2(m->renderedThumbnails() < 400, qPrintable(QString::number(m->renderedThumbnails())));
        QVERIFY(m->renderedThumbnails() > 0);

        // Search on the big scene is quick as well.
        t.start();
        panel.setSearchText(QStringLiteral("Layer 77"));
        QVERIFY2(t.elapsed() < wptest::perfLimitMs(200), qPrintable(QString::number(t.elapsed())));
        QVERIFY(m->totalRows() < 20);
    }
};

QTEST_MAIN(TestLayers)
#include "tst_layers.moc"
