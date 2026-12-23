#include "TestSupport.h"
#include "app/ActionManager.h"
#include "app/PlaybackController.h"
#include "canvas/CanvasBar.h"
#include "canvas/CanvasView.h"
#include "panels/actions/AutoActions.h"
#include "panels/effects/EffectsPanel.h"
#include "panels/profiler/RenderProfilerPanel.h"
#include "tools/inkpaint/ColorizeMaskTool.h"
#include "tools/inkpaint/TextTool.h"
#include "widgets/ClipBox.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QLabel>
#include <QPlainTextEdit>
#include <QSignalSpy>
#include <QTest>
#include <QUndoStack>

using namespace wp;

class TstUiFixes : public QObject {
    Q_OBJECT

    static qsizetype fillCount(Document &doc, Uid layer, int frame)
    {
        const Layer *l = doc.scene().findLayer(layer);
        const Drawing *d = l ? l->findDrawing(l->drawingNameAt(frame)) : nullptr;
        return d ? d->art[size_t(int(doc.currentArtLayer()))].fills.size() : 0;
    }

private slots:
    void colorizeSizeIsDebounced()
    {
        ColorizeMaskTool tool;
        QSignalSpy spy(&tool, &Tool::optionsChanged);
        tool.setBrushSize(31);
        tool.setBrushSize(32);
        QCOMPARE(spy.count(), 0);
        QTRY_COMPARE(spy.count(), 1);
        ColorizeMaskTool::settings() = {};
    }

    void textGoesWhereItWasTyped()
    {
        Document doc;
        wptest::useVectorArt(doc);
        CanvasView view(&doc);
        view.resize(600, 400);
        TextTool tool;
        tool.setContext(&doc, &view, nullptr);
        tool.activate();
        const Uid first = doc.currentLayerUid();
        Layer *added = doc.addLayer(LayerType::Drawing);
        QVERIFY(added);
        const Uid second = added->uid;
        wptest::useVectorArt(doc);
        doc.setCurrentLayer(first);
        doc.createDrawing(first, 0);
        doc.createDrawing(first, 5);

        auto type = [&](const QString &text) {
            ToolEvent event;
            event.button = Qt::LeftButton;
            event.modifiers = Qt::AltModifier; // Always a new text
            event.viewPos = view.mapToView(event.stagePos);
            tool.press(event);
            auto editors = view.findChildren<QPlainTextEdit *>();
            QVERIFY(!editors.isEmpty());
            editors.last()->setPlainText(text);
        };

        type(QStringLiteral("Moon"));
        doc.setCurrentLayer(second);
        doc.setCurrentFrame(5);
        tool.deactivate();
        QCOMPARE(fillCount(doc, first, 0), 1);
        QCOMPARE(fillCount(doc, first, 5), 0);
        QCOMPARE(fillCount(doc, second, 5), 0);
        QCOMPARE(doc.currentLayerUid(), second);
        QCOMPARE(doc.currentFrame(), 5);

        // Revising existing text survives the same move.
        tool.activate();
        doc.setCurrentLayer(first);
        doc.setCurrentFrame(0);
        const Layer *l = doc.scene().findLayer(first);
        const auto fill = l->findDrawing(l->drawingNameAt(0))
                              ->art[size_t(int(doc.currentArtLayer()))]
                              .fills.first();
        ToolEvent event;
        event.button = Qt::LeftButton;
        event.stagePos = fill.path.boundingRect().center();
        event.viewPos = view.mapToView(event.stagePos);
        tool.press(event);
        auto editors = view.findChildren<QPlainTextEdit *>();
        QVERIFY(!editors.isEmpty());
        editors.last()->setPlainText(QStringLiteral("Sun"));
        doc.setCurrentFrame(5);
        tool.deactivate();
        l = doc.scene().findLayer(first);
        const auto &fills
            = l->findDrawing(l->drawingNameAt(0))->art[size_t(int(doc.currentArtLayer()))].fills;
        QCOMPARE(fills.size(), 1);
        QCOMPARE(fills.first().textSource.value("text").toString(), QStringLiteral("Sun"));
        QCOMPARE(doc.currentFrame(), 5);
    }

    void canvasBarFitsWithLongLayerName()
    {
        Document doc;
        CanvasView view(&doc);
        auto *bar = new CanvasBar(&doc, &view);
        ClipBox box(bar);
        box.resize(560, 34);
        box.show();
        const QString name = QString(200, QLatin1Char('W'));
        doc.modifyLayer(
            doc.currentLayerUid(), QStringLiteral("Rename"), [&](Layer &l) { l.name = name; });
        QTRY_COMPARE(bar->width(), 560);
        auto *zoom = bar->findChild<QComboBox *>();
        QVERIFY(zoom);
        QTRY_VERIFY(zoom->geometry().right() < 560);
        bool elided = false;
        for (const QLabel *label : bar->findChildren<QLabel *>())
            elided |= label->toolTip().contains(name) && !label->text().contains(name);
        QVERIFY(elided);
    }

    void panelIconsExist()
    {
        for (const char *id : { "history", "autoactions", "colourwheel", "colourhistory",
                 "colourmodel", "brushes", "renderprofiler" }) {
            for (const char *state : { "", "-active" }) {
                const QString path = QStringLiteral(":/icons/cspui/panel-%1%2.svg")
                                         .arg(QLatin1String(id), QLatin1String(state));
                QVERIFY2(QFile::exists(path), qPrintable(path));
            }
        }
    }

    void paintedEffectMaskFollowsUndo()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        EffectsPanel panel(ctx);
        panel.addEffect(LayerEffect::Type::Blur);
        panel.addEffect(LayerEffect::Type::Glow);
        panel.addFilterMask(0);
        panel.addFilterMask(1);
        doc.setEditingEffectMask(1);
        const int steps = doc.undoStack()->index();

        panel.moveEffect(1, 0);
        QCOMPARE(doc.editingEffectMask(), 0);
        QCOMPARE(doc.undoStack()->index(), steps + 1);
        doc.undoStack()->undo();
        QCOMPARE(doc.editingEffectMask(), 1);
        doc.undoStack()->redo();
        QCOMPARE(doc.editingEffectMask(), 0);

        panel.removeEffect(0);
        QCOMPARE(doc.editingEffectMask(), -1);
        doc.undoStack()->undo();
        QCOMPARE(doc.editingEffectMask(), 0);

        // Undo does not switch mask painting back on once the user left it.
        doc.setEditingEffectMask(-1);
        doc.undoStack()->undo();
        QCOMPARE(doc.editingEffectMask(), -1);
    }

    void autoProfileWaitsForTheFrameToSettle()
    {
        Document doc;
        PlaybackController playback(&doc);
        AppContext ctx;
        ctx.doc = &doc;
        ctx.playback = &playback;
        RenderProfilerPanel panel(ctx);
        panel.show();
        auto *autoCheck = panel.findChild<QCheckBox *>();
        QVERIFY(autoCheck);
        autoCheck->setChecked(true);

        playback.play();
        QTest::qWait(400);
        QCOMPARE(panel.lastProfile().width, 0);
        playback.stop();
        doc.setCurrentFrame(3);
        QCOMPARE(panel.lastProfile().width, 0);
        QTRY_VERIFY(panel.lastProfile().width > 0);
        QCOMPARE(panel.lastProfile().frame, 3);
    }

    void autoActionStopsWhenDocumentIsReplaced()
    {
        QVERIFY(!AutoActionStore::isRecordableCommand(QStringLiteral("file.openPackage")));

        Document doc;
        doc.resetScene(Scene::createDefault());
        const auto layers = doc.scene().layersInOrder().size();
        QAction *replace = ActionManager::instance()->add(QStringLiteral("test.replaceDocument"),
            QStringLiteral("Replace"), {}, QStringLiteral("Test"));
        connect(replace, &QAction::triggered, &doc,
            [&doc]() { doc.resetScene(Scene::createDefault()); });
        AppContext ctx;
        ctx.doc = &doc;
        AutoActionStore store;
        AutoAction action;
        action.steps.append({ "layer.newGroup", "Group", true });
        action.steps.append({ "test.replaceDocument", "Replace", true });
        action.steps.append({ "layer.newGroup", "Group", true });
        QStringList errors;
        QCOMPARE(store.play(action, ctx, &errors), 2);
        QCOMPARE(errors.size(), 1);
        QCOMPARE(doc.scene().layersInOrder().size(), layers);
        QCOMPARE(doc.undoStack()->count(), 0);

        // The next run is still one undo step.
        action.steps.remove(1);
        QCOMPARE(store.play(action, ctx), 2);
        QCOMPARE(doc.undoStack()->count(), 1);
    }
};

QTEST_MAIN(TstUiFixes)
#include "tst_ui_fixes.moc"
