#include "TestSupport.h"
#include "app/CommandRegistry.h"
#include "app/LayerOps.h"
#include "panels/layers/LayerTreeModel.h"
#include "panels/layers/LayersPanel.h"
#include "widgets/kit/Kit.h"

#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QSignalSpy>
#include <QtTest>

using namespace wp;

namespace {

AppContext contextFor(Document &doc)
{
    AppContext ctx;
    ctx.doc = &doc;
    return ctx;
}

// Three drawing layers, front to back C, B, A.
struct Three {
    Document doc;
    Uid a, b, c;
    Three()
    {
        a = doc.currentLayerUid();
        doc.modifyLayer(a, "name", [](Layer &l) { l.name = "A"; });
        b = doc.addLayer(LayerType::Drawing, "B")->uid;
        c = doc.addLayer(LayerType::Drawing, "C")->uid;
        doc.undoStack()->clear();
    }
};

void choose(LayersPanel &panel, const QVector<Uid> &uids)
{
    auto *sm = panel.view()->selectionModel();
    sm->clearSelection();
    for (Uid uid : uids)
        sm->select(panel.model()->indexForUid(uid), QItemSelectionModel::Select);
}

void press(LayersPanel &panel, Uid uid, QRect LayerRow::*part, Qt::KeyboardModifiers mods = {})
{
    const LayerRow row = panel.view()->parts(panel.model()->indexForUid(uid));
    QTest::mouseClick(panel.view()->viewport(), Qt::LeftButton, mods, (row.*part).center());
}

bool run(Document &doc, const char *id)
{
    const AppContext ctx = contextFor(doc);
    for (const CommandInfo &c : CommandRegistry::commands()) {
        if (c.id == QLatin1String(id) && (!c.enabled || c.enabled(ctx))) {
            c.run(ctx);
            return true;
        }
    }
    return false;
}

} // namespace

class TestLayerPanel : public QObject {
    Q_OBJECT

private slots:
    void chosenLayersChangeTogether()
    {
        Three t;
        LayersPanel panel(contextFor(t.doc));
        panel.resize(240, 700);
        panel.show();
        t.doc.setCurrentLayer(t.c);
        choose(panel, { t.c, t.a });
        press(panel, t.c, &LayerRow::eye);
        QVERIFY(!t.doc.layer(t.c)->visible);
        QVERIFY(!t.doc.layer(t.a)->visible);
        QVERIFY(t.doc.layer(t.b)->visible);
        QCOMPARE(t.doc.undoStack()->count(), 1);
        t.doc.undoStack()->undo();
        QVERIFY(t.doc.layer(t.c)->visible && t.doc.layer(t.a)->visible);
        // A row outside the chosen ones changes alone.
        press(panel, t.b, &LayerRow::lock);
        QVERIFY(t.doc.layer(t.b)->locked);
        QVERIFY(!t.doc.layer(t.c)->locked);

        panel.setLayerOpacity(40);
        QCOMPARE(t.doc.layer(t.a)->transform.opacityAt(0), 0.4);
        QCOMPARE(t.doc.layer(t.c)->transform.opacityAt(0), 0.4);
    }

    void menuCommandsTakeTheChosenLayers()
    {
        Three t;
        LayersPanel panel(contextFor(t.doc));
        t.doc.setCurrentLayer(t.c);
        choose(panel, { t.c, t.a });
        QVERIFY(run(t.doc, "layer.duplicate"));
        QCOMPARE(t.doc.scene().drawingLayers().size(), 5);
        t.doc.undoStack()->undo();
        QCOMPARE(t.doc.scene().drawingLayers().size(), 3);
        t.doc.setCurrentLayer(t.c);
        choose(panel, { t.c, t.a });
        QVERIFY(run(t.doc, "layer.delete"));
        QCOMPARE(t.doc.scene().drawingLayers().size(), 1);
        QVERIFY(t.doc.layer(t.b));
        t.doc.undoStack()->undo();
        QCOMPARE(t.doc.scene().drawingLayers().size(), 3);
    }

    void altClickShowsOnlyThatLayer()
    {
        Three t;
        LayersPanel panel(contextFor(t.doc));
        panel.resize(240, 700);
        panel.show();
        press(panel, t.b, &LayerRow::eye, Qt::AltModifier);
        QVERIFY(t.doc.layer(t.b)->visible);
        QVERIFY(!t.doc.layer(t.a)->visible && !t.doc.layer(t.c)->visible);
        press(panel, t.b, &LayerRow::eye, Qt::AltModifier);
        QVERIFY(t.doc.layer(t.a)->visible && t.doc.layer(t.c)->visible);
    }

    void draggingTheBarChangesOpacityInOneStep()
    {
        Three t;
        LayersPanel panel(contextFor(t.doc));
        panel.resize(240, 700);
        panel.show();
        const LayerRow row = panel.view()->parts(panel.model()->indexForUid(t.b));
        QWidget *vp = panel.view()->viewport();
        const int y = row.opacityHit.center().y();
        const QPoint from(row.opacityBar.right(), y);
        auto at = [&](double f) {
            return QPoint(row.opacityBar.left() + qRound(row.opacityBar.width() * f), y);
        };
        QTest::mousePress(vp, Qt::LeftButton, {}, from);
        for (double f : { 0.8, 0.5, 0.25 }) {
            const QPoint pos = at(f);
            QMouseEvent move(QEvent::MouseMove, pos, vp->mapToGlobal(pos), Qt::NoButton,
                Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(vp, &move);
        }
        QTest::mouseRelease(vp, Qt::LeftButton, {}, at(0.25));
        QVERIFY(qAbs(t.doc.layer(t.b)->transform.opacityAt(0) - 0.25) < 0.02);
        QCOMPARE(t.doc.undoStack()->count(), 1);
        t.doc.undoStack()->undo();
        QCOMPARE(t.doc.layer(t.b)->transform.opacityAt(0), 1.0);
    }

    void draggedRowsGoWhereTheMarkShows()
    {
        Three t;
        const Uid folder = t.doc.addLayer(LayerType::Group, "F", t.doc.rootLayer()->uid, 0)->uid;
        t.doc.undoStack()->clear();
        LayersPanel panel(contextFor(t.doc));
        panel.resize(240, 700);
        panel.show();
        LayerTreeView *v = panel.view();
        // Onto the middle of the folder: into it.
        const QRect f = v->visualRect(panel.model()->indexForUid(folder));
        LayerTreeView::Drop drop = v->dropAt(f.center());
        QVERIFY(drop.into);
        QCOMPARE(drop.parent, folder);
        QVERIFY(layerops::move(t.doc, { t.a, t.c }, drop.parent, drop.before));
        const Layer *group = t.doc.layer(folder);
        QCOMPARE(int(group->children.size()), 2);
        QCOMPARE(group->children[0]->name, QString("C")); // Order is kept
        QCOMPARE(group->children[1]->name, QString("A"));
        QCOMPARE(t.doc.undoStack()->count(), 1);
        t.doc.undoStack()->undo();
        QCOMPARE(int(t.doc.layer(folder)->children.size()), 0);
        QCOMPARE(int(t.doc.rootLayer()->children.size()), 4);
        // The upper half of a layer's row: in front of it.
        const QRect b = v->visualRect(panel.model()->indexForUid(t.b));
        drop = v->dropAt(QPoint(b.center().x(), b.top() + 3));
        QCOMPARE(drop.before, t.b);
        QVERIFY(layerops::move(t.doc, { t.a }, drop.parent, drop.before));
        QCOMPARE(t.doc.layer(t.a)->indexInParent() + 1, t.doc.layer(t.b)->indexInParent());
    }

    void whatHangsAtThePointerDoesNotCoverTheInsertMark()
    {
        Three t;
        LayersPanel panel(contextFor(t.doc));
        panel.resize(240, 700);
        panel.show();
        t.doc.setCurrentLayer(t.c);
        choose(panel, { t.c, t.b, t.a });
        const QPixmap chip = panel.view()->dragChip();
        QVERIFY(!chip.isNull());
        const QRect row = panel.view()->visualRect(panel.model()->indexForUid(t.c));
        const QSizeF size = chip.deviceIndependentSize();
        QVERIFY(size.height() < row.height());
        QVERIFY(size.width() < row.width() * 0.75);
    }

    void foldingAwayTheCurrentLayerTakesOneClick()
    {
        Three t;
        const Uid folder = layerops::group(t.doc, { t.b });
        t.doc.setCurrentLayer(t.b);
        LayersPanel panel(contextFor(t.doc));
        panel.resize(240, 700);
        panel.show();
        const QModelIndex i = panel.model()->indexForUid(folder);
        QVERIFY(panel.view()->isExpanded(i));
        panel.view()->collapse(i);
        QVERIFY(!panel.view()->isExpanded(panel.model()->indexForUid(folder)));
        // Choosing a layer in it opens it again.
        t.doc.setCurrentLayer(t.a);
        t.doc.setCurrentLayer(t.b);
        QVERIFY(panel.view()->isExpanded(panel.model()->indexForUid(folder)));
    }

    void holdingSoloAndMaskOffersMore()
    {
        Three t;
        LayersPanel panel(contextFor(t.doc));
        panel.resize(240, 700);
        panel.show();
        int found = 0;
        for (auto *button : panel.findChildren<kit::IconButton *>()) {
            const bool solo = button->toolTip().startsWith("Solo");
            if (!solo && !button->toolTip().startsWith("Mask"))
                continue;
            ++found;
            QSignalSpy held(button, &kit::IconButton::held);
            QTest::mousePress(button, Qt::LeftButton);
            QTRY_COMPARE(held.count(), 1);
            QTest::mouseRelease(button, Qt::LeftButton);
            QVERIFY(panel.findChild<QMenu *>());
            for (QMenu *menu : panel.findChildren<QMenu *>())
                delete menu;
        }
        QCOMPARE(found, 2);
    }

    void toolsSeeEverySoloedLayer()
    {
        Three t;
        QVERIFY(t.doc.soloShows(t.doc.layer(t.a)));
        layerops::setSolo(t.doc, { t.c, t.a });
        QVERIFY(t.doc.soloShows(t.doc.layer(t.a)));
        QVERIFY(t.doc.soloShows(t.doc.layer(t.c)));
        QVERIFY(!t.doc.soloShows(t.doc.layer(t.b)));
    }

    void groupingAndDeletingSeveral()
    {
        Three t;
        LayersPanel panel(contextFor(t.doc));
        t.doc.setCurrentLayer(t.c);
        choose(panel, { t.c, t.b });
        const Uid folder = layerops::group(t.doc, layerops::selected(t.doc));
        QVERIFY(folder);
        QCOMPARE(int(t.doc.layer(folder)->children.size()), 2);
        QCOMPARE(t.doc.undoStack()->count(), 1);
        t.doc.setCurrentLayer(folder);
        panel.deleteCurrent();
        QCOMPARE(int(t.doc.rootLayer()->children.size()), 1);
        t.doc.undoStack()->undo();
        t.doc.undoStack()->undo();
        QCOMPARE(int(t.doc.rootLayer()->children.size()), 3);
    }

    void selectionSurvivesAChangeOfTheTree()
    {
        Three t;
        LayersPanel panel(contextFor(t.doc));
        t.doc.setCurrentLayer(t.c);
        choose(panel, { t.c, t.a });
        t.doc.moveLayer(t.b, t.doc.rootLayer()->uid, 0);
        QCOMPARE(panel.view()->selectedUids().size(), 2);
    }

    void duplicatingWithoutDrawingsKeepsTheTiming()
    {
        Document doc;
        const Uid a = doc.currentLayerUid();
        const QString name = doc.createDrawing(a, 2);
        auto &bitmap = doc.currentLayer()->findDrawing(name)->layer(ArtLayer::Line).bitmap;
        bitmap.setImage(QImage(8, 8, QImage::Format_ARGB32_Premultiplied));
        bitmap.edit().fill(Qt::red);
        QVERIFY(run(doc, "layer.duplicateEmpty"));
        const Layer *copy = doc.currentLayer();
        QVERIFY(copy->uid != a);
        QCOMPARE(copy->exposure, doc.layer(a)->exposure);
        QVERIFY(copy->findDrawing(name) && copy->findDrawing(name)->isEmpty());
        QVERIFY(!doc.layer(a)->findDrawing(name)->isEmpty());
    }

    void tidyingDeletesWhatIsEmptyOrHidden()
    {
        Three t;
        const QString name = t.doc.createDrawing(t.b, 0);
        auto &bitmap = t.doc.layer(t.b)->findDrawing(name)->layer(ArtLayer::Line).bitmap;
        bitmap.setImage(QImage(8, 8, QImage::Format_ARGB32_Premultiplied));
        bitmap.edit().fill(Qt::red);
        QVERIFY(run(t.doc, "layer.deleteEmpty"));
        QCOMPARE(int(t.doc.rootLayer()->children.size()), 1);
        QVERIFY(t.doc.layer(t.b));
        t.doc.undoStack()->undo();
        QCOMPARE(int(t.doc.rootLayer()->children.size()), 3);
        for (Uid uid : { t.a, t.b, t.c })
            t.doc.modifyLayer(uid, "hide", [](Layer &l) { l.visible = false; });
        QVERIFY(run(t.doc, "layer.deleteHidden"));
        // Never the last drawing layer.
        QCOMPARE(int(t.doc.scene().drawingLayers().size()), 1);
    }

    void mergingAFolderLeavesOneLayer()
    {
        Three t;
        for (Uid uid : { t.a, t.b }) {
            const QString name = t.doc.createDrawing(uid, 0);
            auto &bitmap = t.doc.layer(uid)->findDrawing(name)->layer(ArtLayer::Line).bitmap;
            bitmap.setImage(QImage(8, 8, QImage::Format_ARGB32_Premultiplied));
            bitmap.edit().fill(Qt::red);
        }
        const Uid folder = layerops::group(t.doc, { t.b, t.a });
        const int steps = t.doc.undoStack()->count();
        QVERIFY(run(t.doc, "layer.mergeFolder"));
        QVERIFY(!t.doc.layer(folder));
        QCOMPARE(int(t.doc.rootLayer()->children.size()), 2);
        QCOMPARE(t.doc.undoStack()->count(), steps + 1);
        t.doc.undoStack()->undo();
        QCOMPARE(int(t.doc.layer(folder)->children.size()), 2);
    }

    void renamingFromTheCommandEditsInPlace()
    {
        Three t;
        QMainWindow window;
        AppContext ctx = contextFor(t.doc);
        auto *panel = new LayersPanel(ctx, &window);
        window.setCentralWidget(panel);
        window.resize(300, 700);
        window.show();
        ctx.window = &window;
        for (const CommandInfo &c : CommandRegistry::commands())
            if (c.id == QLatin1String("layer.rename"))
                c.run(ctx);
        auto *edit = panel->view()->findChild<QLineEdit *>();
        QVERIFY(edit);
        edit->setText("Hero");
        QTest::keyClick(edit, Qt::Key_Return);
        QCoreApplication::processEvents();
        QCOMPARE(t.doc.currentLayer()->name, QString("Hero"));
    }

    void thumbnailsFollowTheDrawingAndOnlyForRowsOnScreen()
    {
        Document doc;
        const Uid first = doc.currentLayerUid();
        const QString name = doc.createDrawing(first, 0);
        for (int i = 0; i < 300; ++i)
            doc.addLayer(LayerType::Drawing, QString::number(i), doc.rootLayer()->uid, 0);
        LayersPanel panel(contextFor(doc));
        panel.resize(260, 600);
        panel.show();
        LayerTreeModel *m = panel.model();
        panel.view()->viewport()->grab();
        m->renderPendingThumbnails();
        QVERIFY(m->renderedThumbnails() > 0);
        QVERIFY2(m->renderedThumbnails() < 40, "Only the rows on screen");

        doc.setCurrentLayer(first);
        panel.view()->viewport()->grab();
        m->renderPendingThumbnails();
        const QImage before = m->thumbnail(doc.layer(first)).toImage();
        const Drawing old = *doc.layer(first)->findDrawing(name);
        auto &art = doc.layer(first)->findDrawing(name)->layer(ArtLayer::Line).bitmap;
        art.origin = { -900, -500 };
        art.setImage(QImage(1800, 1000, QImage::Format_ARGB32_Premultiplied));
        art.edit().fill(Qt::red);
        doc.commitDrawing(first, name, old, "paint");
        m->thumbnail(doc.layer(first));
        m->renderPendingThumbnails();
        QVERIFY(m->thumbnail(doc.layer(first)).toImage() != before);
    }

    void rowsFitANarrowPanelInEverySize()
    {
        Three t;
        LayersPanel panel(contextFor(t.doc));
        panel.resize(240, 700);
        panel.show();
        int last = 0;
        for (LayerRowSize size : { LayerRowSize::Small, LayerRowSize::Medium, LayerRowSize::Large }) {
            panel.setRowSize(size);
            QCoreApplication::processEvents();
            const QModelIndex i = panel.model()->indexForUid(t.b);
            const LayerRow row = panel.view()->parts(i);
            QVERIFY(panel.view()->visualRect(i).height() > last);
            last = panel.view()->visualRect(i).height();
            QVERIFY(row.eye.right() < panel.view()->viewport()->width());
            QVERIFY(row.thumb.right() < row.lock.left());
        }
    }
};

QTEST_MAIN(TestLayerPanel)
#include "tst_layer_panel.moc"
