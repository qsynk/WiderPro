#include "app/PlaybackController.h"
#include "core/Document.h"
#include "panels/PanelRegistry.h"
#include "panels/timeline/TimelinePanel.h"

#include <QTest>

using namespace wp;

class TestTimeline : public QObject {
    Q_OBJECT

private:
    struct Fixture {
        Document doc;
        PlaybackController playback { &doc };
        AppContext ctx;
        TimelinePanel *panel = nullptr;
        TimelineView *view = nullptr;
        Fixture()
        {
            ctx.doc = &doc;
            ctx.playback = &playback;
            panel = new TimelinePanel(ctx);
            panel->resize(1000, 400);
            panel->show();
            view = panel->view();
        }
        ~Fixture() { delete panel; }
    };

private slots:
    void panelIsRegistered()
    {
        bool found = false;
        for (const PanelInfo &p : PanelRegistry::panels())
            if (p.id == QLatin1String("timeline")) {
                found = true;
                QCOMPARE(p.tabGroup, QStringLiteral("bottom"));
                QCOMPARE(p.order, 10);
            }
        QVERIFY(found);
    }

    void clickSelectsCell()
    {
        Fixture fx;
        QVERIFY(fx.view->rowCount() >= 1);
        QTest::mouseClick(fx.view, Qt::LeftButton, {}, fx.view->cellCenter(0, 3));
        QCOMPARE(fx.doc.currentFrame(), 3);
        const CellSelection sel = fx.doc.cellSelection();
        QCOMPARE(sel.from, 3);
        QCOMPARE(sel.to, 3);
        QCOMPARE(sel.layers.size(), 1);
    }

    void dragSelectsRectangle()
    {
        Fixture fx;
        fx.doc.addLayer(LayerType::Drawing);
        QVERIFY(fx.view->rowCount() >= 2);
        QTest::mousePress(fx.view, Qt::LeftButton, {}, fx.view->cellCenter(0, 2));
        QTest::mouseMove(fx.view, fx.view->cellCenter(1, 5));
        QTest::mouseRelease(fx.view, Qt::LeftButton, {}, fx.view->cellCenter(1, 5));
        const CellSelection sel = fx.doc.cellSelection();
        QCOMPARE(sel.from, 2);
        QCOMPARE(sel.to, 5);
        QCOMPARE(sel.layers.size(), 2);
    }

    void doubleClickCreatesDrawing()
    {
        Fixture fx;
        const Uid uid = fx.view->layerAtRow(0)->uid;
        const QPoint p = fx.view->cellCenter(0, 6);
        QTest::mouseClick(fx.view, Qt::LeftButton, {}, p);
        QTest::mouseDClick(fx.view, Qt::LeftButton, {}, p);
        const Layer *l = fx.doc.scene().findLayer(uid);
        QVERIFY(!l->drawingNameAt(6).isEmpty());
        fx.doc.undoStack()->undo();
        QVERIFY(l->drawingNameAt(6).isEmpty());
        fx.doc.undoStack()->redo();
        QVERIFY(!l->drawingNameAt(6).isEmpty());
    }

    void moveSelectedCellsIsOneUndoStep()
    {
        Fixture fx;
        const Uid uid = fx.view->layerAtRow(0)->uid;
        fx.doc.createDrawing(uid, 0);
        fx.doc.exposeDrawing(uid, 0, 2, fx.doc.scene().findLayer(uid)->drawingNameAt(0));
        const QString name = fx.doc.scene().findLayer(uid)->drawingNameAt(0);
        CellSelection sel;
        sel.layers << uid;
        sel.from = 0;
        sel.to = 2;
        fx.doc.setCellSelection(sel);
        const int undoCount = fx.doc.undoStack()->count();
        QVERIFY(fx.view->moveSelectedCells(4));
        QCOMPARE(fx.doc.undoStack()->count(), undoCount + 1);
        const Layer *l = fx.doc.scene().findLayer(uid);
        QVERIFY(l->drawingNameAt(0).isEmpty());
        QCOMPARE(l->drawingNameAt(4), name);
        QCOMPARE(l->drawingNameAt(6), name);
        QCOMPARE(fx.doc.cellSelection().from, 4);
        fx.doc.undoStack()->undo();
        QCOMPARE(l->drawingNameAt(0), name);
        QVERIFY(l->drawingNameAt(6).isEmpty());
    }

    void deleteClearsCells()
    {
        Fixture fx;
        const Uid uid = fx.view->layerAtRow(0)->uid;
        fx.doc.createDrawing(uid, 1);
        QTest::mouseClick(fx.view, Qt::LeftButton, {}, fx.view->cellCenter(0, 1));
        QVERIFY(!fx.doc.scene().findLayer(uid)->drawingNameAt(1).isEmpty());
        QTest::keyClick(fx.view, Qt::Key_Delete);
        QVERIFY(fx.doc.scene().findLayer(uid)->drawingNameAt(1).isEmpty());
        fx.doc.undoStack()->undo();
        QVERIFY(!fx.doc.scene().findLayer(uid)->drawingNameAt(1).isEmpty());
    }

    void keyboardNavigation()
    {
        Fixture fx;
        fx.doc.setCurrentFrame(5);
        QTest::keyClick(fx.view, Qt::Key_Right);
        QCOMPARE(fx.doc.currentFrame(), 6);
        QTest::keyClick(fx.view, Qt::Key_Left);
        QTest::keyClick(fx.view, Qt::Key_Left);
        QCOMPARE(fx.doc.currentFrame(), 4);
    }

    void rulerScrubs()
    {
        Fixture fx;
        const QPoint p(fx.view->cellRect(0, 9).center().x(), 8);
        QTest::mouseClick(fx.view, Qt::LeftButton, {}, p);
        QCOMPARE(fx.doc.currentFrame(), 9);
    }

    void layerReorderAndReparent()
    {
        Fixture fx;
        Layer *a = fx.doc.addLayer(LayerType::Drawing, QStringLiteral("A"));
        Layer *b = fx.doc.addLayer(LayerType::Drawing, QStringLiteral("B"));
        Layer *peg = fx.doc.addLayer(LayerType::Peg, QStringLiteral("P"));
        const Uid ua = a->uid, ub = b->uid, up = peg->uid;
        Layer *root = fx.doc.rootLayer();

        // Reparent A into the peg
        QVERIFY(fx.view->canDrop(ua, up, TimelineView::DropPos::Into));
        QVERIFY(fx.view->moveLayerTo(ua, up, TimelineView::DropPos::Into));
        QCOMPARE(fx.doc.scene().findLayer(ua)->parent->uid, up);
        QVERIFY(fx.view->rowOfLayer(ua) >= 0);

        // A peg can't be dropped into its own child
        QVERIFY(!fx.view->canDrop(up, ua, TimelineView::DropPos::Above));
        QVERIFY(!fx.view->canDrop(up, ua, TimelineView::DropPos::Into));
        // A drawing layer is not a container
        QVERIFY(!fx.view->canDrop(ub, ua, TimelineView::DropPos::Into));

        // Move A back out, above B
        QVERIFY(fx.view->moveLayerTo(ua, ub, TimelineView::DropPos::Above));
        Layer *la = fx.doc.scene().findLayer(ua);
        QCOMPARE(la->parent, root);
        QCOMPARE(la->indexInParent() + 1, fx.doc.scene().findLayer(ub)->indexInParent());

        // Undo restores the nesting
        fx.doc.undoStack()->undo();
        QCOMPARE(fx.doc.scene().findLayer(ua)->parent->uid, up);

        // Below a sibling reorders within the parent
        QVERIFY(fx.view->moveLayerTo(ub, up, TimelineView::DropPos::Into));
        QVERIFY(fx.view->moveLayerTo(ub, ua, TimelineView::DropPos::Below));
        Layer *p2 = fx.doc.scene().findLayer(up);
        QCOMPARE(p2->children[0]->uid, ua);
        QCOMPARE(p2->children[1]->uid, ub);
        // Moving onto the same place is a no-op
        QVERIFY(!fx.view->moveLayerTo(ub, ua, TimelineView::DropPos::Below));
    }

    void visibilityAndRenameThroughTree()
    {
        Fixture fx;
        Layer *l = fx.view->layerAtRow(0);
        const Uid uid = l->uid;
        fx.view->beginRenameLayer(uid);
        QVERIFY(fx.view->isEditing());
        fx.view->commitEdit();
        QVERIFY(!fx.view->isEditing());
        const QString before = fx.doc.scene().findLayer(uid)->name;
        // Click the eye icon area
        const QPoint eye(fx.view->treeWidth() - 34, fx.view->treeRowCenter(0).y());
        QTest::mouseClick(fx.view, Qt::LeftButton, {}, eye);
        QVERIFY(!fx.doc.scene().findLayer(uid)->visible);
        fx.doc.undoStack()->undo();
        QVERIFY(fx.doc.scene().findLayer(uid)->visible);
        QCOMPARE(fx.doc.scene().findLayer(uid)->name, before);
    }

    void keyframeMove()
    {
        Fixture fx;
        const Uid uid = fx.view->layerAtRow(0)->uid;
        fx.doc.insertKeyframe(uid, 2);
        QVERIFY(fx.view->moveKeyframe(uid, 2, 7));
        const Layer *l = fx.doc.scene().findLayer(uid);
        QVERIFY(!l->transform.hasKeyAt(2));
        QVERIFY(l->transform.hasKeyAt(7));
        fx.doc.undoStack()->undo();
        QVERIFY(l->transform.hasKeyAt(2));
    }

    void zoomAndScene()
    {
        Fixture fx;
        fx.view->setFrameWidth(100);
        QCOMPARE(fx.view->frameWidth(), 40);
        fx.view->setFrameWidth(1);
        QCOMPARE(fx.view->frameWidth(), 6);
        const Scene &s = fx.doc.scene();
        fx.doc.setSceneSettings(s.width, s.height, s.fps, 100, s.backgroundColor);
        QCOMPARE(fx.doc.scene().frameCount, 100);
        QTest::mouseClick(fx.view, Qt::LeftButton, {}, fx.view->cellCenter(0, 1));
    }

    void survivesReset()
    {
        Fixture fx;
        fx.doc.resetScene(Scene::createDefault());
        QVERIFY(fx.view->rowCount() >= 1);
        fx.view->grab(); // paints
    }
};

QTEST_MAIN(TestTimeline)
#include "tst_timeline.moc"
