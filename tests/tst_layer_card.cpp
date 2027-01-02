#include "TestSupport.h"
#include "app/LayerOps.h"
#include "app/LayerSets.h"
#include "canvas/CanvasView.h"
#include "io/ProjectIO.h"
#include "panels/layers/LayerForm.h"
#include "panels/layers/LayersPanel.h"
#include "panels/layers/SwatchRow.h"
#include "render/Renderer.h"
#include "widgets/kit/Kit.h"

#include <QCheckBox>
#include <QScrollArea>
#include <QScrollBar>
#include <QStandardPaths>
#include <QtTest>

using namespace wp;

namespace {

// Red paint in the middle of the current layer's drawing at frame 0.
void paintRed(Document &doc)
{
    Layer *l = doc.currentLayer();
    const QString name = doc.createDrawing(l->uid, 0);
    auto &bitmap = l->findDrawing(name)->layer(ArtLayer::Line).bitmap;
    bitmap.origin = { -16, -16 };
    bitmap.setImage(QImage(32, 32, QImage::Format_ARGB32_Premultiplied));
    bitmap.edit().fill(Qt::red);
}

QColor middle(const Document &doc)
{
    const QImage img = Renderer::renderFrame(doc.scene(), 0);
    return img.pixelColor(img.width() / 2, img.height() / 2);
}

QCheckBox *box(LayerForm &form, const char *name)
{
    return form.findChild<QCheckBox *>(QString::fromLatin1(name));
}

} // namespace

class TestLayerCard : public QObject {
    Q_OBJECT

private slots:
    void tintColoursTheArtInTheExport()
    {
        Document doc;
        doc.setSceneSettings(64, 64, 24, 4, Qt::white);
        paintRed(doc);
        QCOMPARE(middle(doc), QColor(Qt::red));
        LayerForm form(&doc, nullptr);
        auto *tint = form.findChild<SwatchRow *>("layerTint");
        QVERIFY(tint);
        emit tint->picked(QColor(0, 0, 255));
        layerops::modify(doc, { doc.currentLayerUid() }, "full",
            [](Layer &l) { l.tintAmount = 1.0; });
        QCOMPARE(middle(doc), QColor(0, 0, 255));
        // The drawing itself is not changed.
        emit tint->picked(QColor());
        QCOMPARE(middle(doc), QColor(Qt::red));
    }

    void cardTogglesAreUndoable()
    {
        Document doc;
        LayerForm form(&doc, nullptr);
        for (const char *name : { "layerClip", "layerDraft", "layerReference", "layerMask",
                 "layerLocked" }) {
            QVERIFY2(box(form, name), name);
            const int steps = doc.undoStack()->count();
            box(form, name)->setChecked(true);
            QCOMPARE(doc.undoStack()->count(), steps + 1);
        }
        const Layer *l = doc.currentLayer();
        QVERIFY(l->locked && l->clipToBelow && l->draft && l->reference && l->hasActiveMask());
        doc.undoStack()->setIndex(0);
        l = doc.currentLayer();
        QVERIFY(!l->locked && !l->clipToBelow && !l->draft && !l->reference && !l->mask);
        QVERIFY(!box(form, "layerDraft")->isChecked());
    }

    void followingTheSceneHoldsTheLastDrawing()
    {
        Document doc;
        doc.setSceneSettings(64, 64, 24, 8, Qt::white);
        paintRed(doc);
        const Uid uid = doc.currentLayerUid();
        const QString name = doc.currentLayer()->exposure.value(0);
        LayerForm form(&doc, nullptr);
        box(form, "layerFollow")->setChecked(true);
        QCOMPARE(doc.layer(uid)->exposure.value(7), name);
        doc.setSceneSettings(64, 64, 24, 20, Qt::white);
        QCOMPARE(doc.layer(uid)->exposure.value(19), name);
        doc.undoStack()->undo();
        QCOMPARE(int(doc.layer(uid)->exposure.size()), 8);
        box(form, "layerFollow")->setChecked(false);
        doc.setSceneSettings(64, 64, 24, 20, Qt::white);
        QCOMPARE(doc.layer(uid)->exposure.value(19), QString());
    }

    void loopedDrawingsStartOver()
    {
        Document doc;
        doc.setSceneSettings(64, 64, 24, 12, Qt::white);
        const Uid uid = doc.currentLayerUid();
        const QString a = doc.createDrawing(uid, 0);
        const QString b = doc.createDrawing(uid, 1);
        QVector<QString> exposure = doc.currentLayer()->exposure;
        exposure.fill(QString());
        exposure[0] = a;
        exposure[1] = b;
        doc.setExposure(uid, exposure, "two");
        layerops::setLoop(doc, { uid }, true);
        const Layer *l = doc.layer(uid);
        QCOMPARE(l->drawingNameAt(l->sourceFrame(6)), a);
        QCOMPARE(l->drawingNameAt(l->sourceFrame(7)), b);
    }

    void newSettingsAreSaved()
    {
        Document doc;
        layerops::modify(doc, { doc.currentLayerUid() }, "set", [](Layer &l) {
            l.tint = QColor(10, 20, 30);
            l.tintAmount = 0.25;
            l.followLength = true;
        });
        const QString path = m_dir.filePath("card.wpro");
        QString error;
        QVERIFY2(io::saveScene(doc.scene(), path, &error), qPrintable(error));
        const auto scene = io::loadScene(path, &error);
        QVERIFY2(scene, qPrintable(error));
        const Layer *l = scene->root->children.front().get();
        QCOMPARE(l->tint, QColor(10, 20, 30));
        QCOMPARE(l->tintAmount, 0.25);
        QVERIFY(l->followLength);
    }

    void soloDimsOrHidesTheOthersWithoutChangingThem()
    {
        QStandardPaths::setTestModeEnabled(true);
        Document doc;
        doc.setSceneSettings(64, 64, 24, 4, Qt::white);
        paintRed(doc);
        const Uid red = doc.currentLayerUid();
        const Uid top = doc.addLayer(LayerType::Drawing, "top")->uid;
        const Uid other = doc.addLayer(LayerType::Drawing, "other")->uid;
        CanvasView canvas(&doc);
        canvas.resize(200, 200);
        auto shown = [&canvas]() {
            const QImage img = canvas.renderDirect();
            return img.pixelColor(img.width() / 2, img.height() / 2);
        };
        const int steps = doc.undoStack()->count();
        layerops::setSoloDim(doc, 0);
        layerops::setSolo(doc, { top });
        QCOMPARE(shown(), QColor(Qt::white));
        layerops::setSolo(doc, { top, red });
        QCOMPARE(shown(), QColor(Qt::red));
        layerops::setSolo(doc, { top, other });
        layerops::setSoloDim(doc, 0.5);
        QVERIFY(shown().green() > 100 && shown().green() < 160);
        layerops::setSolo(doc, {});
        QCOMPARE(shown(), QColor(Qt::red));
        QVERIFY(doc.layer(red)->visible);
        QCOMPARE(doc.layer(red)->transform.opacityAt(0), 1.0);
        QCOMPARE(doc.undoStack()->count(), steps);
        layerops::setSoloDim(doc, 0);
    }

    void layerSetsSwitchWhatIsSeenAndAreSaved()
    {
        Document doc;
        doc.setSceneSettings(64, 64, 24, 4, Qt::white);
        paintRed(doc);
        const Uid red = doc.currentLayerUid();
        const Uid top = doc.addLayer(LayerType::Drawing, "top")->uid;
        layersets::save(doc, "All");
        layerops::modify(doc, { red }, "hide", [](Layer &l) { l.visible = false; });
        layerops::setOpacity(doc, { top }, 30);
        layersets::save(doc, "Line");
        QVERIFY(layersets::isShown(doc, 1) && !layersets::isShown(doc, 0));
        int steps = doc.undoStack()->count();
        layersets::show(doc, 0);
        QCOMPARE(doc.undoStack()->count(), steps + 1);
        QVERIFY(doc.layer(red)->visible);
        QCOMPARE(doc.layer(top)->transform.opacityAt(0), 1.0);
        doc.undoStack()->undo();
        QVERIFY(!doc.layer(red)->visible);

        QString error;
        const QStringList files
            = layersets::exportPictures(doc, m_dir.filePath("sets"), &error);
        QVERIFY2(files.size() == 2, qPrintable(error));
        QCOMPARE(QImage(files[0]).pixelColor(32, 32), QColor(Qt::red));
        QCOMPARE(QImage(files[1]).pixelColor(32, 32), QColor(Qt::white));
        QVERIFY(!doc.layer(red)->visible); // Exporting changes nothing

        const QString path = m_dir.filePath("sets.wpro");
        QVERIFY2(io::saveScene(doc.scene(), path, &error), qPrintable(error));
        const auto scene = io::loadScene(path, &error);
        QVERIFY2(scene, qPrintable(error));
        QVERIFY(scene->layerSets == doc.scene().layerSets);

        layersets::rename(doc, 0, "Everything");
        layersets::update(doc, 0);
        QVERIFY(layersets::isShown(doc, 0));
        layersets::remove(doc, 0);
        QCOMPARE(doc.scene().layerSets.size(), 1);
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().layerSets[0].name, QString("Everything"));
    }

    void rightClickOpensTheCard()
    {
        Document doc;
        QWidget window;
        window.resize(900, 700);
        AppContext ctx;
        ctx.doc = &doc;
        LayersPanel panel(ctx, &window);
        panel.setGeometry(640, 0, 260, 700);
        window.show();
        const QRect row = panel.view()->visualRect(panel.view()->currentIndex());
        QContextMenuEvent event(QContextMenuEvent::Mouse, row.center(),
            panel.view()->viewport()->mapToGlobal(row.center()));
        QCoreApplication::sendEvent(panel.view()->viewport(), &event);
        auto *card = window.findChild<kit::Card *>();
        QVERIFY(card && card->isVisible());
        QVERIFY(card->findChild<LayerForm *>());
        QVERIFY(card->geometry().right() <= window.width() + 20);
    }

    void theCardGrowsWithItsSettings()
    {
        Document doc;
        QWidget window;
        window.resize(900, 900);
        AppContext ctx;
        ctx.doc = &doc;
        LayersPanel panel(ctx, &window);
        panel.setGeometry(640, 0, 260, 900);
        window.show();
        panel.showCard(doc.currentLayerUid());
        auto *form = window.findChild<LayerForm *>();
        QVERIFY(form);
        auto *scroll = qobject_cast<QScrollArea *>(form->parentWidget()->parentWidget());
        QVERIFY(scroll);
        QCoreApplication::processEvents();
        const int before = scroll->height();
        emit form->findChild<SwatchRow *>("layerTint")->picked(Qt::red); // Adds "Tint strength"
        QTRY_VERIFY(scroll->height() > before);
        QTRY_VERIFY(scroll->verticalScrollBar()->maximum() == 0);
    }

    void theCardGoesWithItsPanel()
    {
        Document doc;
        QWidget window;
        window.resize(900, 700);
        AppContext ctx;
        ctx.doc = &doc;
        auto *panel = new LayersPanel(ctx, &window);
        panel->setGeometry(640, 0, 260, 700);
        window.show();
        panel->showCard(doc.currentLayerUid());
        QPointer<kit::Card> card = window.findChild<kit::Card *>();
        QVERIFY(card && card->isVisible());
        panel->hide();
        QVERIFY(!card->isVisible());
        delete panel;
        QVERIFY(!card);
    }

private:
    QTemporaryDir m_dir;
};

QTEST_MAIN(TestLayerCard)
#include "tst_layer_card.moc"
