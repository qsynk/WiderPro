#include "app/ActionManager.h"
#include "core/Document.h"
#include "panels/PanelRegistry.h"
#include "panels/actions/AutoActions.h"
#include "panels/actions/AutoActionsPanel.h"

#include <QAction>
#include <QTemporaryDir>
#include <QUndoStack>
#include <QtTest>

using namespace wp;

class TstAutoActions : public QObject {
    Q_OBJECT

private slots:
    void excludedStepsCannotReplay()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        AutoActionStore store;
        AutoAction action;
        action.steps.append({ "edit.undo", "Undo", true });
        action.steps.append({ "timeline.manage", "Manage", true });
        QStringList errors;
        QCOMPARE(store.play(action, ctx, &errors), 0);
        QCOMPARE(errors.size(), 2);
        QCOMPARE(doc.undoStack()->count(), 0);
    }

    void recordAndReplaySingleUndoStep()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        AutoActionStore store;
        store.setStoragePath(dir.path() + QStringLiteral("/actions.json"));

        // Register a test action in ActionManager so startRecording hooks it.
        QAction *testAct = ActionManager::instance()->add(QStringLiteral("layer.newDrawing"),
            QStringLiteral("New Drawing Layer"), {}, QStringLiteral("Layer"));
        QVERIFY(testAct != nullptr);

        const int ai = store.addAction(0, QStringLiteral("Setup Ink & Paint"));
        QVERIFY(ai >= 0);
        QVERIFY(store.startRecording(0, ai));
        QVERIFY(store.isRecording());

        // Trigger the hooked action twice and also verify non-recordable commands are ignored.
        testAct->trigger();
        store.recordCommand(QStringLiteral("edit.undo"), QStringLiteral("Undo")); // Excluded
        store.recordCommand(QStringLiteral("layer.newGroup"), QStringLiteral("New Group"));
        store.stopRecording();
        QVERIFY(!store.isRecording());

        const auto &steps = store.sets()[0].actions[ai].steps;
        QCOMPARE(steps.size(), 2);
        QCOMPARE(steps[0].commandId, QStringLiteral("layer.newDrawing"));
        QCOMPARE(steps[1].commandId, QStringLiteral("layer.newGroup"));

        // Replay onto a fresh document and verify both layers appear in ONE undo step!
        Document doc;
        doc.resetScene(Scene::createDefault());
        const int initialLayers = doc.scene().layersInOrder().size();

        AppContext ctx;
        ctx.doc = &doc;
        QStringList errors;
        const int ran = store.play(0, ai, ctx, &errors);
        QCOMPARE(ran, 2);
        QVERIFY(errors.isEmpty());
        QCOMPARE(doc.scene().layersInOrder().size(), initialLayers + 2);
        QCOMPARE(doc.undoStack()->count(), 1);

        // One undo reverts the entire Auto Action cleanly.
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().layersInOrder().size(), initialLayers);

        // Redo brings both layers back.
        doc.undoStack()->redo();
        QCOMPARE(doc.scene().layersInOrder().size(), initialLayers + 2);
    }

    void disabledStepsAndMissingCommandReporting()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        AutoActionStore store;
        store.setStoragePath(dir.path() + QStringLiteral("/actions.json"));
        const int ai = store.addAction(0, QStringLiteral("Partial"));
        store.appendStep(0, ai, { QStringLiteral("layer.newDrawing"), QStringLiteral("A"), true });
        store.appendStep(0, ai, { QStringLiteral("layer.newGroup"), QStringLiteral("B"), false });
        store.appendStep(0, ai, { QStringLiteral("nonexistent.cmd"), QStringLiteral("Missing"), true });

        Document doc;
        doc.resetScene(Scene::createDefault());
        const int initialLayers = doc.scene().layersInOrder().size();
        AppContext ctx;
        ctx.doc = &doc;

        QStringList errors;
        const int ran = store.play(0, ai, ctx, &errors);
        QCOMPARE(ran, 1);
        QCOMPARE(doc.scene().layersInOrder().size(), initialLayers + 1);
        QCOMPARE(errors.size(), 1);
        QVERIFY(errors.first().contains(QStringLiteral("nonexistent.cmd")));
    }

    void persistenceAndImportExport()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString storePath = dir.path() + QStringLiteral("/auto_actions.json");
        const QString exportPath = dir.path() + QStringLiteral("/shared_set.json");

        {
            AutoActionStore store;
            store.setStoragePath(storePath);
            store.renameSet(0, QStringLiteral("Clean-up Macros"));
            const int ai = store.addAction(0, QStringLiteral("Add Ink Pair"));
            store.appendStep(0, ai, { QStringLiteral("layer.newDrawing"), {}, true });
            store.appendStep(0, ai, { QStringLiteral("layer.newGroup"), {}, true });
            QVERIFY(store.moveStep(0, ai, 1, 0));
            QString err;
            QVERIFY2(store.save(&err), qPrintable(err));
            QVERIFY2(store.exportSet(0, exportPath, &err), qPrintable(err));
        }

        // Reload from storage and verify order & names survived.
        AutoActionStore reloaded;
        reloaded.setStoragePath(storePath);
        QString err;
        QVERIFY2(reloaded.load(&err), qPrintable(err));
        QCOMPARE(reloaded.sets().size(), 1);
        QCOMPARE(reloaded.sets()[0].name, QStringLiteral("Clean-up Macros"));
        QCOMPARE(reloaded.sets()[0].actions.size(), 1);
        QCOMPARE(reloaded.sets()[0].actions[0].steps.size(), 2);
        QCOMPARE(reloaded.sets()[0].actions[0].steps[0].commandId, QStringLiteral("layer.newGroup"));

        // Import exported set as a second set.
        const int importedIdx = reloaded.importSet(exportPath, &err);
        QVERIFY2(importedIdx == 1, qPrintable(err));
        QCOMPARE(reloaded.sets().size(), 2);
        QCOMPARE(reloaded.sets()[1].actions.size(), 1);
    }

    void panelRegistered()
    {
        bool found = false;
        for (const PanelInfo &p : PanelRegistry::panels()) {
            if (p.id == QLatin1String("autoactions")) {
                found = true;
                QCOMPARE(p.area, Qt::RightDockWidgetArea);
                QCOMPARE(p.tabGroup, QStringLiteral("right-bottom"));
                QVERIFY(bool(p.create));
            }
        }
        QVERIFY(found);
    }
};

QTEST_MAIN(TstAutoActions)
#include "tst_auto_actions.moc"
