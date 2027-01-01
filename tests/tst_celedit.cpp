#include "PerfSupport.h"

#include "app/CommandRegistry.h"
#include "app/PlaybackController.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "panels/PanelRegistry.h"
#include "panels/timeline/CelClipboard.h"
#include "panels/timeline/MultiFrame.h"
#include "panels/timeline/TimelinePanel.h"
#include "tools/ToolSupport.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/Kit.h"

#include <QElapsedTimer>
#include <QLineEdit>
#include <QPushButton>
#include <QSplitter>
#include <QStackedWidget>

#include <QMouseEvent>
#include <QTest>

using namespace wp;

class TestCelEdit : public QObject {
    Q_OBJECT

private:
    struct Fixture {
        Document doc;
        PlaybackController playback { &doc };
        AppContext ctx;
        TimelinePanel *panel = nullptr;
        TimelineView *view = nullptr;
        Uid layer = 0;
        Fixture()
        {
            ctx.doc = &doc;
            ctx.playback = &playback;
            panel = new TimelinePanel(ctx);
            panel->resize(1200, 400);
            panel->show();
            view = panel->view();
            view->setFrameWidth(24);
            layer = view->layerAtRow(0)->uid;
            doc.setCurrentLayer(layer);
            // "1" on frames 0-3, "2" on 4-7.
            doc.createDrawing(layer, 0);
            doc.createDrawing(layer, 4);
            doc.exposeDrawing(layer, 0, 3, "1");
            doc.exposeDrawing(layer, 4, 7, "2");
        }
        ~Fixture() { delete panel; }
        QString cels(Uid uid = 0, int count = 12) const
        {
            QString s;
            const Layer *l = doc.layer(uid ? uid : layer);
            for (int f = 0; f < count; ++f)
                s += l->drawingNameAt(f).isEmpty() ? QStringLiteral("-") : l->drawingNameAt(f);
            return s;
        }
        void drag(QPoint from, QPoint to, Qt::KeyboardModifiers mods = {})
        {
            QTest::mousePress(view, Qt::LeftButton, mods, from);
            QMouseEvent move(QEvent::MouseMove, to, view->mapToGlobal(to), Qt::NoButton,
                Qt::LeftButton, mods);
            QCoreApplication::sendEvent(view, &move);
            QTest::mouseRelease(view, Qt::LeftButton, mods, to);
        }
        void select(int from, int to) { doc.setCellSelection({ { layer }, from, to }); }
    };

private slots:
    void draggingTheNumberMovesTheStart()
    {
        Fixture fx;
        const QPoint handle = fx.view->cellRect(0, 4).center() - QPoint(10, 0);
        fx.drag(handle, handle + QPoint(2 * 24, 0));
        QCOMPARE(fx.cels(), QStringLiteral("11111122----"));
        fx.doc.undoStack()->undo();
        QCOMPARE(fx.cels(), QStringLiteral("11112222----"));
        // The cel before keeps one frame.
        fx.drag(handle, handle - QPoint(9 * 24, 0));
        QCOMPARE(fx.cels(), QStringLiteral("12222222----"));
    }

    void draggingTheEndChangesTheExposure()
    {
        Fixture fx;
        const QPoint end(fx.view->cellRect(0, 3).right() - 2, fx.view->cellCenter(0, 3).y());
        fx.drag(end, end + QPoint(2 * 24, 0));
        QCOMPARE(fx.cels(), QStringLiteral("1111112222--"));
    }

    void clickOnAHandleSelectsTheCel()
    {
        Fixture fx;
        const QPoint end(fx.view->cellRect(0, 3).right() - 2, fx.view->cellCenter(0, 3).y());
        QTest::mouseClick(fx.view, Qt::LeftButton, {}, end);
        QCOMPARE(fx.doc.currentFrame(), 3);
        QCOMPARE(fx.cels(), QStringLiteral("11112222----"));
    }

    void draggingARangeMovesOrCopiesIt()
    {
        Fixture fx;
        fx.select(4, 7);
        const QPoint from = fx.view->cellCenter(0, 5);
        fx.drag(from, from + QPoint(4 * 24, 0));
        QCOMPARE(fx.cels(), QStringLiteral("1111----2222"));
        fx.doc.undoStack()->undo();
        fx.select(4, 7);
        fx.drag(from, from + QPoint(4 * 24, 0), Qt::AltModifier);
        QCOMPARE(fx.cels(), QStringLiteral("111122222222"));
    }

    void aRangeMovesToAnotherLayerWithItsDrawings()
    {
        Fixture fx;
        const Uid other = fx.doc.addLayer(LayerType::Drawing)->uid;
        const int from = fx.view->rowOfLayer(fx.layer), to = fx.view->rowOfLayer(other);
        fx.select(4, 7);
        QVERIFY(fx.view->moveSelection(0, to - from, false));
        QCOMPARE(fx.cels(), QStringLiteral("1111--------"));
        QCOMPARE(fx.cels(other), QStringLiteral("----2222----"));
        QVERIFY(fx.doc.layer(other)->findDrawing("2"));
        fx.doc.undoStack()->undo();
        QCOMPARE(fx.cels(), QStringLiteral("11112222----"));
    }

    void copyPasteDuplicateReverseAndDelete()
    {
        Fixture fx;
        fx.select(0, 7);
        QTest::keyClick(fx.view, Qt::Key_C, Qt::ControlModifier);
        fx.select(8, 8);
        QTest::keyClick(fx.view, Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(fx.cels(0, 16), QStringLiteral("1111222211112222"));
        fx.doc.undoStack()->undo();

        fx.select(0, 3);
        fx.view->duplicateCels();
        QCOMPARE(fx.cels(), QStringLiteral("111111112222"));
        fx.doc.undoStack()->undo();

        fx.select(2, 5);
        QVERIFY(cels::reverse(fx.doc, fx.doc.cellSelection()));
        QCOMPARE(fx.cels(), QStringLiteral("11221122----"));
        fx.doc.undoStack()->undo();

        fx.select(0, 3);
        QTest::keyClick(fx.view, Qt::Key_Delete, Qt::ShiftModifier);
        QCOMPARE(fx.cels(), QStringLiteral("2222--------"));
        fx.doc.undoStack()->undo();

        fx.select(0, 3);
        QTest::keyClick(fx.view, Qt::Key_X, Qt::ControlModifier);
        QCOMPARE(fx.cels(), QStringLiteral("----2222----"));
        fx.select(8, 11);
        QVERIFY(cels::extend(fx.doc, fx.doc.cellSelection()));
        QCOMPARE(fx.cels(), QStringLiteral("----22222222"));
    }

    void timingChangesEveryCelInTheSelection()
    {
        Fixture fx;
        fx.select(1, 5); // Touches both cels: both count as a whole.
        const CellSelection done = cels::retime(fx.doc, fx.doc.cellSelection(), cels::Timing::Divide, 2);
        QCOMPARE(fx.cels(), QStringLiteral("1122--------"));
        QCOMPARE(done.from, 0);
        QCOMPARE(done.to, 3);
        cels::retime(fx.doc, done, cels::Timing::Add, 1);
        QCOMPARE(fx.cels(), QStringLiteral("111222------"));
    }

    void timingCardPreviewsAndCanPutBack()
    {
        Fixture fx;
        fx.select(0, 3);
        fx.view->openTiming();
        QVERIFY(fx.view->card() && fx.view->card()->isVisible());
        auto *value = fx.view->card()->findChild<SliderSpin *>();
        emit value->valueChanged(2);
        QCOMPARE(fx.cels(), QStringLiteral("112222------"));
        emit value->valueChanged(6);
        QCOMPARE(fx.cels(), QStringLiteral("1111112222--"));
        fx.view->card()->findChild<QPushButton *>(QStringLiteral("timingPutBack"))->click();
        QCOMPARE(fx.cels(), QStringLiteral("11112222----"));
    }

    void repeatFillsAfterTheSelectionAndCanBeChanged()
    {
        Fixture fx;
        fx.doc.clearCells(fx.layer, 4, 7);
        fx.doc.exposeDrawing(fx.layer, 2, 3, "2"); // 1 1 2 2
        fx.select(0, 3);
        QVERIFY(cels::repeat(fx.doc, fx.doc.cellSelection(), cels::Repeat::Loop));
        QCOMPARE(fx.cels(), QStringLiteral("112211221122"));
        cels::repeat(fx.doc, fx.doc.cellSelection(), cels::Repeat::Hold);
        QCOMPARE(fx.cels(), QStringLiteral("112222222222"));
        cels::repeat(fx.doc, fx.doc.cellSelection(), cels::Repeat::None);
        QCOMPARE(fx.cels(), QStringLiteral("1122--------"));
    }

    void blankAfterACel()
    {
        Fixture fx;
        fx.select(1, 1);
        QVERIFY(cels::blankAfter(fx.doc, fx.doc.cellSelection()));
        QCOMPARE(fx.cels(), QStringLiteral("1111-2222---"));
    }

    void aNoteStaysWithTheCel()
    {
        Fixture fx;
        fx.select(5, 5);
        fx.view->openNote();
        auto *edit = fx.view->card()->findChild<QLineEdit *>();
        QTest::keyClicks(edit, QStringLiteral("mouth open"));
        QTest::keyClick(edit, Qt::Key_Return);
        QCOMPARE(fx.doc.layer(fx.layer)->cellNotes.value(4), QStringLiteral("mouth open"));
    }

    void flagsAreAddedDraggedNamedAndUndone()
    {
        Fixture fx;
        QVERIFY(flags::add(fx.doc, 2));
        QVERIFY(!flags::add(fx.doc, 2)); // One per frame
        flags::add(fx.doc, 9);
        QCOMPARE(flags::next(fx.doc.scene(), 2, 1), 9);
        QCOMPARE(flags::next(fx.doc.scene(), 9, -1), 2);
        // Taken at its right end, which may lie over the next frame.
        const QPoint flag(fx.view->flagRect(0).right() - 1, fx.view->flagRect(0).center().y());
        fx.drag(flag, flag + QPoint(3 * 24, 0));
        QCOMPARE(fx.doc.scene().marks.flags.first().frame, 5);
        QCOMPARE(fx.doc.currentFrame(), 5);
        fx.doc.undoStack()->undo(); // The whole drag
        QCOMPARE(fx.doc.scene().marks.flags.first().frame, 2);
        fx.view->beginRenameFlag(2);
        auto *edit = fx.view->findChild<QLineEdit *>();
        edit->setText(QStringLiteral("hit"));
        QTest::keyClick(edit, Qt::Key_Return);
        QCOMPARE(fx.doc.scene().marks.flags.first().name, QStringLiteral("hit"));
    }

    void theRangeHandlesSetWhatPlays()
    {
        Fixture fx;
        const int y = fx.view->rulerHeight() - 3;
        const QPoint start(fx.view->rangeHandleX(true) + 1, y);
        fx.drag(start, start + QPoint(2 * 24, 0));
        QCOMPARE(fx.playback.rangeStart(), 2);
        fx.playback.setRangeFollowsContent(true);
        QCOMPARE(fx.playback.rangeEnd(), 7); // The last drawing
        fx.doc.exposeDrawing(fx.layer, 8, 10, "2");
        QCOMPARE(fx.playback.rangeEnd(), 10);
        const QPoint end(fx.view->rangeHandleX(false) - 1, y);
        fx.drag(end, end - QPoint(4 * 24, 0));
        QCOMPARE(fx.playback.rangeEnd(), 6);
        QVERIFY(!fx.playback.rangeFollowsContent());
    }

    void flagsAndRangeAreSavedWithTheScene()
    {
        Fixture fx;
        flags::add(fx.doc, 3);
        fx.playback.setRange(2, 9);
        const auto loaded = io::sceneFromJson(io::sceneToJson(fx.doc.scene()), nullptr);
        QVERIFY(loaded);
        QCOMPARE(loaded->marks.flags, fx.doc.scene().marks.flags);
        QCOMPARE(loaded->marks.playStart, 2);
        QCOMPARE(loaded->marks.playEnd, 9);
        QCOMPARE(fx.doc.scene().snapshot()->marks.flags.size(), 1);
    }

    void newDrawingsTakeTheChosenLength()
    {
        Fixture fx;
        ViewOptions v = fx.doc.viewOptions();
        v.newDrawingLength = 3;
        fx.doc.setViewOptions(v);
        fx.doc.createDrawing(fx.layer, 9);
        QCOMPARE(fx.cels(), QStringLiteral("11112222-333"));
    }

    void drawingOnAHeldFrameCanStartANewDrawing()
    {
        Fixture fx;
        fx.doc.setCurrentFrame(2);
        QCOMPARE(fx.doc.editableDrawing()->name, QStringLiteral("1"));
        ViewOptions v = fx.doc.viewOptions();
        v.newDrawingOnHold = true;
        fx.doc.setViewOptions(v);
        QCOMPARE(fx.doc.editableDrawing()->name, QStringLiteral("3"));
        QCOMPARE(fx.cels(), QStringLiteral("11332222----"));
        fx.doc.undoStack()->undo();
        QCOMPARE(fx.cels(), QStringLiteral("11112222----"));
    }

    void aStrokeOnAHeldFrameIsOneUndoStep()
    {
        Fixture fx;
        ViewOptions v = fx.doc.viewOptions();
        v.newDrawingOnHold = true;
        fx.doc.setViewOptions(v);
        fx.doc.setCurrentFrame(2);
        const int steps = fx.doc.undoStack()->index();
        DrawingEdit cancelled(&fx.doc);
        QVERIFY(cancelled.begin());
        QCOMPARE(fx.cels(), QStringLiteral("11332222----"));
        cancelled.cancel();
        QCOMPARE(fx.cels(), QStringLiteral("11112222----"));
        QCOMPARE(fx.doc.undoStack()->index(), steps);

        DrawingEdit edit(&fx.doc);
        QVERIFY(edit.begin());
        edit.art().strokes.push_back({});
        edit.commit(QStringLiteral("Stroke"));
        QCOMPARE(fx.cels(), QStringLiteral("11332222----"));
        QCOMPARE(fx.doc.undoStack()->index(), steps + 1);
        fx.doc.undoStack()->undo();
        QCOMPARE(fx.cels(), QStringLiteral("11112222----"));
    }

    void playingCanReturnToTheStart()
    {
        Fixture fx;
        fx.playback.setReturnToStart(true);
        fx.doc.setCurrentFrame(5);
        fx.playback.play();
        fx.doc.setCurrentFrame(20);
        fx.playback.stop();
        QCOMPARE(fx.doc.currentFrame(), 5);
        fx.playback.setReturnToStart(false);
    }

    void theRulerCanStepByDrawings()
    {
        Fixture fx;
        fx.view->setScrubByDrawing(true);
        QTest::mouseClick(fx.view, Qt::LeftButton, {},
            QPoint(fx.view->cellCenter(0, 6).x(), fx.view->rulerHeight() / 2 + 2));
        QCOMPARE(fx.doc.currentFrame(), 4);
        fx.view->setScrubByDrawing(false);
    }

    void thePanelFoldsDownToItsButtons()
    {
        Fixture fx;
        const int open = fx.panel->height();
        const int fitting = fx.panel->fittingHeight();
        fx.doc.addLayer(LayerType::Drawing);
        QCOMPARE(fx.panel->fittingHeight(), fitting + fx.view->rowHeight());
        fx.panel->setCollapsed(true);
        QVERIFY(!fx.view->isVisible());
        QVERIFY(fx.panel->height() < 60);
        fx.panel->setCollapsed(false);
        QVERIFY(fx.view->isVisible());
        QVERIFY(open > 60);
    }

    void theOptionsCardOpens()
    {
        Fixture fx;
        fx.panel->openOptions();
        QVERIFY(fx.panel->card() && fx.panel->card()->isVisible());
        QVERIFY(fx.panel->card()->findChildren<SliderSpin *>().size() >= 3);
    }

    void plannedInbetweensShowOnTheHeldFrames()
    {
        Fixture fx;
        fx.select(0, 0);
        fx.view->openPlan();
        auto *number = fx.view->card()->findChild<SliderSpin *>();
        emit number->valueChanged(1);
        const Layer *l = fx.doc.layer(fx.layer);
        QCOMPARE(TimelineView::plannedFrames(l, 0, 3), QVector<int> { 2 });
        emit number->valueChanged(3);
        QCOMPARE(TimelineView::plannedFrames(l, 0, 3), (QVector<int> { 1, 2, 3 }));
        QCOMPARE(l->charts.first().toDrawing, QStringLiteral("2"));
        fx.doc.undoStack()->undo(); // One step for the whole card
        QVERIFY(fx.doc.layer(fx.layer)->charts.isEmpty());
    }

    void steppingGoesThroughMarkedAndKeyDrawings()
    {
        Fixture fx;
        fx.doc.createDrawing(fx.layer, 8);
        fx.doc.setDrawingMark(fx.layer, "2", DrawingMark::InBetween);
        fx.doc.setDrawingMark(fx.layer, "3", DrawingMark::Key);
        auto run = [&](const char *id) {
            for (const CommandInfo &c : CommandRegistry::commands())
                if (c.id == QLatin1String(id))
                    c.run(fx.ctx);
        };
        fx.doc.setCurrentFrame(0);
        run("anim.nextMarked");
        QCOMPARE(fx.doc.currentFrame(), 4);
        fx.doc.setCurrentFrame(0);
        run("anim.nextKeyDrawing");
        QCOMPARE(fx.doc.currentFrame(), 8);
        run("anim.prevMarked");
        QCOMPARE(fx.doc.currentFrame(), 4);
    }

    void draggingThePlayheadStaysQuickOnALargeScene()
    {
        Fixture fx;
        const Scene &s = fx.doc.scene();
        fx.doc.setSceneSettings(s.width, s.height, s.fps, 1000, s.backgroundColor);
        for (int i = 0; i < 199; ++i) {
            Layer *l = fx.doc.addLayer(LayerType::Drawing);
            fx.doc.createDrawing(l->uid, 0);
            fx.doc.exposeDrawing(l->uid, 0, 999, "1");
        }
        fx.panel->resize(1900, 600);
        flags::add(fx.doc, 30);
        fx.playback.setRangeFollowsContent(true);
        QImage image(fx.view->size(), QImage::Format_ARGB32_Premultiplied);
        fx.view->render(&image);
        QElapsedTimer clock;
        clock.start();
        for (int f = 0; f < 60; ++f) {
            fx.doc.setCurrentFrame(f * 16);
            fx.view->render(&image);
        }
        const double each = clock.elapsed() / 60.0;
        qInfo("timeline frame: %.1f ms", each);
        QVERIFY2(each < wptest::perfLimitMs(16), qPrintable(QString::number(each)));
    }

    void multiFrameEditsEveryDrawingOfTheRangeInOneStep()
    {
        Fixture fx;
        // A line on each of the two drawings.
        for (const char *name : { "1", "2" }) {
            Drawing d = *fx.doc.layer(fx.layer)->findDrawing(QLatin1String(name));
            VectorStroke s;
            s.uid = 1;
            s.points = { StrokePoint {}, StrokePoint {} };
            s.points[1].pos = QPointF(10, 0);
            d.layer(ArtLayer::Line).strokes = { s };
            fx.doc.setDrawing(fx.layer, d, QStringLiteral("line"));
        }
        auto first = [&](const char *name) {
            const Drawing *d = fx.doc.layer(fx.layer)->findDrawing(QLatin1String(name));
            const auto &strokes = d->layer(ArtLayer::Line).strokes;
            return strokes.isEmpty() ? -1000.0 : strokes[0].points[0].pos.x();
        };
        fx.doc.setCurrentFrame(3);
        QVERIFY(multiframe::cells(fx.doc).isEmpty()); // Off
        multiframe::setOn(fx.doc, true);
        fx.view->openMultiTransform();
        auto *across = fx.view->card()->findChild<SliderSpin *>();
        emit across->valueChanged(25);
        emit across->valueChanged(30);
        QCOMPARE(first("1"), 30.0);
        QCOMPARE(first("2"), 30.0);
        fx.doc.undoStack()->undo(); // One step
        QCOMPARE(first("1"), 0.0);
        QCOMPARE(first("2"), 0.0);
        QCOMPARE(multiframe::clear(fx.doc), 2);
        QCOMPARE(first("2"), -1000.0);
        fx.doc.undoStack()->undo();
        // Only what the range reaches.
        multiframe::setReach(fx.doc, 0, 0);
        QCOMPARE(multiframe::clear(fx.doc), 1);
        QCOMPARE(first("2"), 0.0);
    }

    void theHandlesAroundThePlayheadChooseTheRange()
    {
        Fixture fx;
        fx.doc.setCurrentFrame(10);
        multiframe::setOn(fx.doc, true);
        const QPoint left(fx.view->multiHandleX(true), fx.view->rulerHeight() - 8);
        fx.drag(left, left + QPoint(2 * 24, 0));
        QCOMPARE(fx.doc.viewOptions().multiBefore, 2);
        const QPoint right(fx.view->multiHandleX(false), fx.view->rulerHeight() - 8);
        fx.drag(right, right - QPoint(3 * 24, 0));
        QCOMPARE(fx.doc.viewOptions().multiAfter, 1);
    }

    void severalLayersKeepTheirColumns()
    {
        Fixture fx;
        const Uid other = fx.doc.addLayer(LayerType::Drawing)->uid;
        fx.doc.createDrawing(other, 0);
        fx.doc.exposeDrawing(other, 0, 1, "1");
        const Uid top = fx.view->layerAtRow(0)->uid, below = fx.view->layerAtRow(1)->uid;
        fx.doc.setCellSelection({ { top, below }, 0, 1 });
        fx.view->copyCels();
        fx.doc.setCellSelection({ { top }, 10, 10 });
        fx.view->pasteCels();
        QVERIFY(!fx.doc.layer(top)->drawingNameAt(11).isEmpty());
        QVERIFY(!fx.doc.layer(below)->drawingNameAt(11).isEmpty());
        QCOMPARE(fx.doc.cellSelection().layers.size(), 2);
    }

    void aPreviewNeverTakesBackSomethingElse()
    {
        Fixture fx;
        fx.select(0, 0);
        fx.view->openTiming();
        auto *value = fx.view->card()->findChild<SliderSpin *>();
        emit value->valueChanged(6);
        QCOMPARE(fx.cels(0, 12), QStringLiteral("1111112222--"));
        fx.doc.undoStack()->undo();
        cels::clear(fx.doc, { { fx.layer }, 6, 7 });
        emit value->valueChanged(5);
        // The cleared frames stay cleared: the preview was not there to take back.
        QVERIFY2(!fx.cels(0, 16).contains(QStringLiteral("2222")), "the clearing was undone");
    }

    void aNoteIsKeptAsItIsTyped()
    {
        Fixture fx;
        fx.select(0, 0);
        fx.view->openNote();
        QTest::keyClicks(fx.view->card()->findChild<QLineEdit *>(), QStringLiteral("arm up"));
        // Saving or closing the window now keeps it.
        QCOMPARE(fx.doc.layer(fx.layer)->cellNotes.value(0), QStringLiteral("arm up"));
        fx.doc.undoStack()->undo();
        QVERIFY(fx.doc.layer(fx.layer)->cellNotes.isEmpty());
    }

    void cardsDoNotChangeALockedLayer()
    {
        Fixture fx;
        fx.doc.modifyLayer(fx.layer, "Lock", [](Layer &l) { l.locked = true; });
        fx.select(0, 0);
        fx.view->openNote();
        fx.view->openPlan();
        fx.view->openTiming();
        QVERIFY(!fx.view->card() || !fx.view->card()->isVisible());
    }

    void choosingWhatPlaysLeavesTheSceneUnsaved()
    {
        Fixture fx;
        fx.doc.markSaved();
        fx.playback.setRange(2, 5);
        QVERIFY(fx.doc.isModified());
    }

    void aDuplicatedTimelineKeepsItsFlags()
    {
        Fixture fx;
        flags::add(fx.doc, 3);
        fx.playback.setRange(2, 5);
        QVERIFY(fx.doc.addTimeline(QStringLiteral("B"), true));
        QCOMPARE(fx.doc.scene().marks.flags.size(), 1);
        QCOMPARE(fx.playback.rangeStart(), 2);
    }

    void thePasteButtonWakesAfterCopying()
    {
        cels::setClipboard({});
        Fixture fx;
        fx.select(0, 3);
        kit::IconButton *paste = nullptr;
        for (auto *b : fx.panel->findChildren<kit::IconButton *>())
            if (b->toolTip().startsWith(QStringLiteral("Paste Cels")))
                paste = b;
        QVERIFY(paste && !paste->isEnabled());
        QTest::keyClick(fx.view, Qt::Key_C, Qt::ControlModifier);
        QVERIFY(paste->isEnabled());
    }

    void aRangeWithALockedLayerStillMovesTheOthers()
    {
        Fixture fx;
        const Uid top = fx.doc.addLayer(LayerType::Drawing)->uid;
        const Uid first = fx.view->layerAtRow(0)->uid, second = fx.view->layerAtRow(1)->uid;
        QCOMPARE(first, top);
        fx.doc.modifyLayer(top, "Lock", [](Layer &l) { l.locked = true; });
        fx.doc.setCellSelection({ { first, second }, 0, 3 });
        QVERIFY(fx.view->moveSelectedCells(8));
        QCOMPARE(fx.doc.layer(second)->drawingNameAt(8), QStringLiteral("1"));
    }

    void anotherTabGetsItsRoomWhileTheTimelineIsFolded()
    {
        Fixture fx;
        QSplitter split(Qt::Vertical);
        auto *tabs = new QStackedWidget;
        auto *other = new QWidget;
        split.addWidget(new QWidget);
        split.addWidget(tabs);
        auto *panel = new TimelinePanel(fx.ctx);
        tabs->addWidget(panel);
        tabs->addWidget(other);
        split.resize(900, 800);
        split.show();
        split.setSizes({ 500, 300 });
        QCoreApplication::processEvents();
        const int open = panel->height();
        panel->setCollapsed(true);
        QTRY_VERIFY(tabs->height() < 80);
        tabs->setCurrentWidget(other);
        QTRY_COMPARE(tabs->height(), open);
        tabs->setCurrentWidget(panel);
        QTRY_VERIFY(tabs->height() < 80);
        panel->setCollapsed(false);
    }

    void theFoldedPanelRemembersItsHeight()
    {
        Fixture fx;
        fx.panel->resize(1200, 420);
        fx.panel->setCollapsed(true);
        delete fx.panel;
        fx.panel = new TimelinePanel(fx.ctx);
        fx.panel->show();
        QVERIFY(fx.panel->isCollapsed());
        fx.panel->setCollapsed(false);
        QCOMPARE(fx.panel->height(), 420);
    }
};

QTEST_MAIN(TestCelEdit)
#include "tst_celedit.moc"
