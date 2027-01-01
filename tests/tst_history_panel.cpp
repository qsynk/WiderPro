#include "core/Document.h"
#include "panels/PanelRegistry.h"
#include "panels/history/HistoryPanel.h"
#include "widgets/kit/Panel.h"

#include <QListWidget>
#include <QUndoStack>
#include <QtTest>

using namespace wp;

class TstHistoryPanel : public QObject {
    Q_OBJECT

private slots:
    void accumulatesAndJumpsAcrossSteps()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());

        AppContext ctx;
        ctx.doc = &doc;
        HistoryPanel panel(ctx);

        // Initial state only.
        QCOMPARE(panel.entryCount(), 1);
        QCOMPARE(panel.currentStepIndex(), 0);

        const int origLayers = doc.scene().layersInOrder().size();
        doc.addLayer(LayerType::Drawing, QStringLiteral("Lineart"));
        doc.addLayer(LayerType::Drawing, QStringLiteral("Colour"));
        doc.addLayer(LayerType::Group, QStringLiteral("FX"));

        QCOMPARE(doc.undoStack()->count(), 3);
        QCOMPARE(panel.entryCount(), 4);
        QCOMPARE(panel.currentStepIndex(), 3);
        QCOMPARE(doc.scene().layersInOrder().size(), origLayers + 3);

        // Jump straight back to step 1 (only "Lineart" added).
        panel.jumpToIndex(1);
        QCOMPARE(doc.undoStack()->index(), 1);
        QCOMPARE(panel.currentStepIndex(), 1);
        QCOMPARE(doc.scene().layersInOrder().size(), origLayers + 1);
        QCOMPARE(panel.entryCount(), 4); // Undone future entries stay visible for redo

        // Jump forward to step 3 (redo all).
        panel.jumpToIndex(3);
        QCOMPARE(doc.undoStack()->index(), 3);
        QCOMPARE(doc.scene().layersInOrder().size(), origLayers + 3);

        // Jump to initial state (0).
        panel.jumpToIndex(0);
        QCOMPARE(doc.undoStack()->index(), 0);
        QCOMPARE(doc.scene().layersInOrder().size(), origLayers);
    }

    void branchingTruncatesUndoneFutureAndResetClearsList()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());

        AppContext ctx;
        ctx.doc = &doc;
        HistoryPanel panel(ctx);

        doc.addLayer(LayerType::Drawing, QStringLiteral("Step A"));
        doc.addLayer(LayerType::Drawing, QStringLiteral("Step B"));
        doc.addLayer(LayerType::Drawing, QStringLiteral("Step C"));
        QCOMPARE(panel.entryCount(), 4);

        // Jump back to 1 and push a new edit -> steps 2 & 3 are replaced.
        panel.jumpToIndex(1);
        doc.addLayer(LayerType::Drawing, QStringLiteral("Branch D"));
        QCOMPARE(doc.undoStack()->count(), 2);
        QCOMPARE(panel.entryCount(), 3);
        QCOMPARE(panel.currentStepIndex(), 2);

        // Clean/saved marker updates cleanly.
        doc.markSaved();
        const auto note = panel.listWidget()->item(2)->data(wp::kit::RowDelegate::NoteRole).toString();
        QVERIFY(note.contains(QStringLiteral("Saved")));

        // Document reset clears stack back to Initial State.
        doc.resetScene(Scene::createDefault());
        QCOMPARE(panel.entryCount(), 1);
        QCOMPARE(panel.currentStepIndex(), 0);
    }

    void filterPreservesRealStackIndex()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());

        AppContext ctx;
        ctx.doc = &doc;
        HistoryPanel panel(ctx);

        doc.setSceneSettings(1280, 720, 24.0, 48, Qt::white);
        doc.addLayer(LayerType::Drawing, QStringLiteral("Ink"));
        doc.setSceneSettings(1920, 1080, 24.0, 48, Qt::white);
        QCOMPARE(panel.entryCount(), 4);

        panel.setFilterText(QStringLiteral("Layer"));
        int visibleCount = 0;
        int matchedIndex = -1;
        for (int i = 0; i < panel.listWidget()->count(); ++i) {
            QListWidgetItem *it = panel.listWidget()->item(i);
            if (!it->isHidden()) {
                ++visibleCount;
                matchedIndex = it->data(Qt::UserRole).toInt();
            }
        }
        QCOMPARE(visibleCount, 1);
        QCOMPARE(matchedIndex, 2);

        // Clicking the filtered item jumps to real index 2 (1280x720 + Ink layer).
        panel.jumpToIndex(matchedIndex);
        QCOMPARE(doc.undoStack()->index(), 2);
        QCOMPARE(doc.scene().width, 1280);
    }

    void clearingForgetsStepsButNotUnsavedWork()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        AppContext ctx;
        ctx.doc = &doc;
        HistoryPanel panel(ctx);
        doc.addLayer(LayerType::Drawing, QStringLiteral("Ink"));
        const int layers = doc.scene().layersInOrder().size();
        QVERIFY(!panel.listWidget()->item(1)->data(wp::kit::RowDelegate::NoteRole).toString().isEmpty());

        panel.clearHistory();
        QCOMPARE(panel.entryCount(), 1);
        QCOMPARE(doc.scene().layersInOrder().size(), layers);
        QVERIFY(!doc.undoStack()->isClean());
    }

    void panelRegistered()
    {
        bool found = false;
        for (const PanelInfo &p : PanelRegistry::panels()) {
            if (p.id == QLatin1String("history")) {
                found = true;
                QCOMPARE(p.area, Qt::RightDockWidgetArea);
                QCOMPARE(p.tabGroup, QStringLiteral("right-top"));
                QVERIFY(bool(p.create));
            }
        }
        QVERIFY(found);
    }
};

QTEST_MAIN(TstHistoryPanel)
#include "tst_history_panel.moc"
