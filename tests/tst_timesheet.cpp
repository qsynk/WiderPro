#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "io/xdts/Xdts.h"
#include "panels/PanelRegistry.h"
#include "panels/timesheet/TimesheetOps.h"
#include "panels/timesheet/TimesheetPanel.h"
#include "panels/timesheet/TimesheetPdf.h"

#include <QFile>
#include <QKeyEvent>
#include <QLineEdit>
#include <QTemporaryDir>
#include <QDialog>
#include <QTest>
#include <QTimer>
#include <QApplication>

using namespace wp;

class TestTimesheet : public QObject {
    Q_OBJECT

private slots:
    void geometryMaths()
    {
        SheetGeometry g;
        g.framesPerSheet = 144;
        g.fps = 24;
        g.rowHeight = 20;
        g.sheetHeaderHeight = 24;
        QCOMPARE(g.sheetOf(0), 0);
        QCOMPARE(g.sheetOf(143), 0);
        QCOMPARE(g.sheetOf(144), 1);
        QCOMPARE(g.rowInSheet(150), 6);
        QCOMPARE(g.sheetCount(144), 1);
        QCOMPARE(g.sheetCount(145), 2);
        QCOMPARE(g.rowTop(0), 24);
        QCOMPARE(g.rowTop(1), 44);
        QCOMPARE(g.rowTop(144), g.sheetHeight() + 24);
        // Hit testing is the inverse of rowTop; headers return -1; beyond the end -2.
        for (int f : { 0, 1, 23, 143, 144, 200 })
            QCOMPARE(g.frameAtY(g.rowTop(f) + 5, 300), f);
        QCOMPARE(g.frameAtY(5, 300), -1);
        QCOMPARE(g.frameAtY(g.sheetHeight() + 5, 300), -1);
        QCOMPARE(g.frameAtY(g.rowTop(299) + g.rowHeight + 30, 300), -2);
        // Rules: heavy every second, medium every 6 frames.
        QCOMPARE(g.ruleAt(0), 2);
        QCOMPARE(g.ruleAt(24), 2);
        QCOMPARE(g.ruleAt(6), 1);
        QCOMPARE(g.ruleAt(18), 1);
        QCOMPARE(g.ruleAt(7), 0);
        g.fps = 12;
        QCOMPARE(g.ruleAt(12), 2);
        QVERIFY(g.isSecondStart(24));
    }

    void typingEntryWithStep()
    {
        Document doc;
        Layer *l = doc.currentLayer();
        QVERIFY(l);
        doc.setSceneSettings(1920, 1080, 24.0, 48, Qt::white);
        const Uid uid = l->uid;
        int next = timesheet::enterDrawing(&doc, uid, 0, QStringLiteral("1"), 2);
        QCOMPARE(next, 2);
        next = timesheet::enterDrawing(&doc, uid, next, QStringLiteral("2"), 3);
        QCOMPARE(next, 5);
        QCOMPARE(l->exposure[0], QStringLiteral("1"));
        QCOMPARE(l->exposure[1], QStringLiteral("1"));
        QCOMPARE(l->exposure[2], QStringLiteral("2"));
        QCOMPARE(l->exposure[4], QStringLiteral("2"));
        QVERIFY(l->findDrawing(QStringLiteral("2")));
        // Clipped at the end, invalid names rejected.
        QCOMPARE(timesheet::enterDrawing(&doc, uid, 47, QStringLiteral("3"), 3), 47);
        QCOMPARE(timesheet::enterDrawing(&doc, uid, 5, QStringLiteral("a b"), 1), -1);
        // One undo step per entry.
        doc.undoStack()->undo();
        QVERIFY(l->exposure[47].isEmpty());
        QVERIFY(!l->findDrawing(QStringLiteral("3")));
        doc.undoStack()->redo();
        QCOMPARE(l->exposure[47], QStringLiteral("3"));
    }

    void lockedLayerRejected()
    {
        Document doc;
        Layer *l = doc.currentLayer();
        const Uid uid = l->uid;
        doc.modifyLayer(uid, QStringLiteral("lock"), [](Layer &ly) { ly.locked = true; });
        QCOMPARE(timesheet::enterDrawing(&doc, uid, 0, QStringLiteral("1"), 1), -1);
        timesheet::setCellNotes(&doc, uid, 0, 2, QStringLiteral("A"));
        QVERIFY(l->cellNotes.isEmpty());
    }

    void mouthNotes()
    {
        Document doc;
        const Uid uid = doc.currentLayer()->uid;
        timesheet::setCellNotes(&doc, uid, 2, 4, QStringLiteral("開"));
        Layer *l = doc.currentLayer();
        QCOMPARE(l->cellNotes.size(), 3);
        QCOMPARE(l->cellNotes.value(3), QStringLiteral("開"));
        timesheet::setCellNotes(&doc, uid, 3, 3, QString());
        QCOMPARE(l->cellNotes.size(), 2);
        doc.undoStack()->undo();
        QCOMPARE(l->cellNotes.size(), 3);
        QVERIFY(mouthShapes().contains(QStringLiteral("閉")));
        QVERIFY(mouthShapes().contains(QStringLiteral("X")));
    }

    void charts()
    {
        const QVector<double> even = chartTicks(3, ChartSpacing::Even);
        QCOMPARE(even.size(), 3);
        QCOMPARE(even[0], 0.25);
        QCOMPARE(even[2], 0.75);
        const QVector<double> in = chartTicks(3, ChartSpacing::EaseIn);
        const QVector<double> out = chartTicks(3, ChartSpacing::EaseOut);
        QVERIFY(in[0] < even[0]);
        QVERIFY(out[0] > even[0]);
        QCOMPARE(chartTicks(0, ChartSpacing::Even).size(), 0);
        QCOMPARE(parseTicks(QStringLiteral("0.5, 0.25 2 x 0.75")).size(), 3);
        QCOMPARE(parseTicks(QStringLiteral("0.5, 0.25")).first(), 0.25);

        Document doc;
        const Uid uid = doc.currentLayer()->uid;
        timesheet::enterDrawing(&doc, uid, 0, QStringLiteral("1"), 1);
        timesheet::enterDrawing(&doc, uid, 4, QStringLiteral("2"), 1);
        QVERIFY(timesheet::addChart(&doc, uid, 0, 3, ChartSpacing::Even));
        Layer *l = doc.currentLayer();
        QCOMPARE(l->charts.size(), 1);
        QCOMPARE(l->charts[0].fromDrawing, QStringLiteral("1"));
        QCOMPARE(l->charts[0].toDrawing, QStringLiteral("2"));
        QCOMPARE(l->charts[0].ticks.size(), 3);
        // Replaces the chart of the same key.
        QVERIFY(timesheet::addChart(&doc, uid, 0, 1, ChartSpacing::Custom, { 0.4 }));
        QCOMPARE(l->charts.size(), 1);
        QCOMPARE(l->charts[0].ticks, QVector<double>({ 0.4 }));
        // Empty cell: nothing to chart.
        QVERIFY(!timesheet::addChart(&doc, uid, 20, 3, ChartSpacing::Even));
        timesheet::removeChart(&doc, uid, QStringLiteral("1"));
        QVERIFY(l->charts.isEmpty());
        doc.undoStack()->undo();
        QCOMPARE(l->charts.size(), 1);
    }

    void dialogueEntry()
    {
        Document doc;
        timesheet::setDialogue(&doc, 4, 11, QStringLiteral("Aki"), QStringLiteral("おはよう"));
        const Timesheet &ts = doc.scene().timesheet;
        QCOMPARE(ts.dialogue.size(), 1);
        QCOMPARE(ts.dialogue[0].start, 4);
        QCOMPARE(ts.dialogue[0].end, 11);
        QVERIFY(ts.dialogueAt(8));
        // A new line in the middle splits the old one.
        timesheet::setDialogue(&doc, 6, 7, QStringLiteral("Ren"), QStringLiteral("hi"));
        QCOMPARE(ts.dialogue.size(), 3);
        QCOMPARE(ts.dialogue[0].end, 5);
        QCOMPARE(ts.dialogue[1].speaker, QStringLiteral("Ren"));
        QCOMPARE(ts.dialogue[2].start, 8);
        timesheet::clearDialogue(&doc, 0, 100);
        QVERIFY(ts.dialogue.isEmpty());
        doc.undoStack()->undo();
        QCOMPARE(ts.dialogue.size(), 3);
    }

    void cameraAndMemo()
    {
        Document doc;
        timesheet::setNote(&doc, timesheet::NoteColumn::Camera, 3, 5, QStringLiteral("PAN"));
        timesheet::setNote(&doc, timesheet::NoteColumn::Memo, 1, 1, QStringLiteral("note"));
        QCOMPARE(doc.scene().timesheet.cameraNotes.size(), 3);
        QCOMPARE(doc.scene().timesheet.memos.value(1), QStringLiteral("note"));
        timesheet::setNote(&doc, timesheet::NoteColumn::Camera, 4, 4, QString());
        QCOMPARE(doc.scene().timesheet.cameraNotes.size(), 2);
    }

    void viewTypingAndSelection()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        TimesheetPanel panel(ctx);
        panel.resize(520, 420);
        TimesheetView *v = panel.view();
        Layer *l = doc.currentLayer();
        const int cel = v->columnIndex(TimesheetView::Kind::Cel, l->uid);
        QVERIFY(cel >= 1);

        QTest::mouseClick(v->viewport(), Qt::LeftButton, {}, v->cellCenter(cel, 2));
        QCOMPARE(doc.currentFrame(), 2);
        QVERIFY(doc.cellSelection().contains(l->uid, 2));
        QCOMPARE(v->activeKind(), TimesheetView::Kind::Cel);

        v->setStep(2);
        QTest::keyClick(v, Qt::Key_A);
        QVERIFY(v->isEditing());
        QTest::keyClick(v->viewport()->findChild<QLineEdit *>(), Qt::Key_Return);
        QVERIFY(!v->isEditing());
        QCOMPARE(l->exposure[2], QStringLiteral("a"));
        QCOMPARE(l->exposure[3], QStringLiteral("a"));
        QCOMPARE(doc.currentFrame(), 4);

        // Delete clears the selected cells.
        QTest::mouseClick(v->viewport(), Qt::LeftButton, {}, v->cellCenter(cel, 2));
        QTest::keyClick(v, Qt::Key_Delete);
        QVERIFY(l->exposure[2].isEmpty());

        // Camera column text.
        const int cam = v->columnIndex(TimesheetView::Kind::Camera);
        QTest::mouseClick(v->viewport(), Qt::LeftButton, {}, v->cellCenter(cam, 1));
        QVERIFY(v->commitText(QStringLiteral("T.U.")));
        QCOMPARE(doc.scene().timesheet.cameraNotes.value(1), QStringLiteral("T.U."));

        // Dialogue column.
        const int dia = v->columnIndex(TimesheetView::Kind::Dialogue);
        QTest::mouseClick(v->viewport(), Qt::LeftButton, {}, v->cellCenter(dia, 5));
        v->select(TimesheetView::Kind::Dialogue, 0, 5, 9);
        QVERIFY(v->applyDialogue(QStringLiteral("A"), QStringLiteral("abc")));
        QCOMPARE(doc.scene().timesheet.dialogue[0].end, 9);

        // Reset keeps the panel alive.
        doc.resetScene(Scene::createDefault());
        v->viewport()->repaint();
        v->grab();
    }

    void emptyAndOddScenes()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        TimesheetPanel panel(ctx);
        panel.resize(400, 300);
        // Remove every layer: no crash on paint or key presses.
        const Uid uid = doc.currentLayer()->uid;
        doc.removeLayer(uid);
        panel.view()->grab();
        QTest::keyClick(panel.view(), Qt::Key_Delete);
        QTest::keyClick(panel.view(), Qt::Key_Down);
        QTest::keyClick(panel.view(), Qt::Key_A);
        QTest::keyClick(panel.view(), Qt::Key_Escape); // A camera/memo cell may legitimately start editing
        doc.setSceneSettings(1920, 1080, 24.0, 400, Qt::white);
        panel.view()->grab();
        QCOMPARE(TimesheetView::columnLetter(0), QStringLiteral("A"));
        QCOMPARE(TimesheetView::columnLetter(26), QStringLiteral("AA"));
    }

    void panelRegistered()
    {
        bool found = false;
        for (const PanelInfo &p : PanelRegistry::panels())
            if (p.id == QStringLiteral("timesheet")) {
                found = true;
                QCOMPARE(p.area, Qt::LeftDockWidgetArea);
                QVERIFY(!p.visibleByDefault);
                QCOMPARE(p.order, 10);
                QCOMPARE(p.tabGroup, QStringLiteral("left"));
            }
        QVERIFY(found);
        QStringList ids;
        for (const CommandInfo &c : CommandRegistry::commands())
            ids << c.id;
        QVERIFY(ids.contains(QStringLiteral("file.importXdts")));
        QVERIFY(ids.contains(QStringLiteral("file.exportXdts")));
        QVERIFY(ids.contains(QStringLiteral("timesheet.exportPdf")));
    }

    void xdtsRoundTrip()
    {
        Document a;
        a.setSceneSettings(1920, 1080, 24.0, 60, Qt::white);
        Layer *la = a.currentLayer();
        la->name = QStringLiteral("A");
        const Uid ua = la->uid;
        timesheet::enterDrawing(&a, ua, 0, QStringLiteral("1"), 3);
        timesheet::enterDrawing(&a, ua, 3, QStringLiteral("2"), 2);
        timesheet::enterDrawing(&a, ua, 8, QStringLiteral("3"), 4); // gap 5..7 is empty
        Layer *lb = a.addLayer(LayerType::Drawing, QStringLiteral("B"));
        const Uid ub = lb->uid;
        timesheet::enterDrawing(&a, ub, 2, QStringLiteral("x1"), 10);
        timesheet::setDialogue(&a, 4, 9, QStringLiteral("Aki"), QStringLiteral("こんにちは"));
        timesheet::setNote(&a, timesheet::NoteColumn::Camera, 12, 12, QStringLiteral("PAN"));
        CutInfo ci;
        ci.cut = QStringLiteral("068");
        ci.scene = QStringLiteral("12");
        a.setCutInfo(ci);

        const QByteArray data = xdts::write(a.scene());
        QVERIFY(data.startsWith("exchangeDigitalTimeSheet Save Data\n{"));

        Document b;
        const xdts::ImportResult r = xdts::read(&b, data);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.layers, 2);
        QCOMPARE(b.scene().frameCount, 60);
        const QVector<Layer *> ca = a.scene().drawingLayers();
        const QVector<Layer *> cb = b.scene().drawingLayers();
        // The default layer of b is kept (named differently or equal) plus imported layers.
        for (Layer *src : ca) {
            Layer *dst = nullptr;
            for (Layer *c : cb)
                if (c->name == src->name)
                    dst = c;
            QVERIFY2(dst, qPrintable(src->name));
            QCOMPARE(dst->exposure.mid(0, 60), src->exposure.mid(0, 60));
            for (const QString &n : src->exposure)
                if (!n.isEmpty())
                    QVERIFY(dst->findDrawing(n));
        }
        QCOMPARE(b.scene().timesheet.dialogue.size(), 1);
        QCOMPARE(b.scene().timesheet.dialogue[0].start, 4);
        QCOMPARE(b.scene().timesheet.dialogue[0].end, 9);
        QCOMPARE(b.scene().timesheet.dialogue[0].speaker, QStringLiteral("Aki"));
        QCOMPARE(b.scene().timesheet.dialogue[0].text, QStringLiteral("こんにちは"));
        QCOMPARE(b.scene().timesheet.cameraNotes.value(12), QStringLiteral("PAN"));
        QCOMPARE(b.scene().cut.cut, QStringLiteral("068"));

        // Importing again updates the same layers instead of duplicating them.
        const int layerCount = b.scene().drawingLayers().size();
        QVERIFY(xdts::read(&b, data).ok);
        QCOMPARE(b.scene().drawingLayers().size(), layerCount);

        // One undo step reverts the whole import.
        b.undoStack()->undo();
        QCOMPARE(b.scene().drawingLayers().size(), layerCount);
    }

    void xdtsForeignInput()
    {
        // A hand-written file the way CSP writes it: holds are implicit, "SYMBOL_HYPHEN" holds.
        const QByteArray src = "exchangeDigitalTimeSheet Save Data\n"
                               "{\"version\":5,\"header\":{\"cut\":\"7\",\"scene\":\"3\"},"
                               "\"timeTables\":[{\"name\":\"1\",\"duration\":12,"
                               "\"fields\":[{\"fieldId\":0,\"tracks\":[{\"trackNo\":0,\"frames\":["
                               "{\"frame\":0,\"data\":[{\"id\":0,\"values\":[\"1\"]}]},"
                               "{\"frame\":3,\"data\":[{\"id\":0,\"values\":[\"SYMBOL_HYPHEN\"]}]},"
                               "{\"frame\":4,\"data\":[{\"id\":0,\"values\":[\"2\"]}]},"
                               "{\"frame\":8,\"data\":[{\"id\":0,\"values\":[\"SYMBOL_NULL_CELL\"]}]}"
                               "]}]}],"
                               "\"timeTableHeaders\":[{\"fieldId\":0,\"names\":[\"BG\"]}]}]}";
        Document doc;
        const xdts::ImportResult r = xdts::read(&doc, src);
        QVERIFY2(r.ok, qPrintable(r.error));
        Layer *bg = nullptr;
        for (Layer *l : doc.scene().drawingLayers())
            if (l->name == QStringLiteral("BG"))
                bg = l;
        QVERIFY(bg);
        QCOMPARE(bg->exposure[3], QStringLiteral("1"));
        QCOMPARE(bg->exposure[4], QStringLiteral("2"));
        QVERIFY(bg->exposure[8].isEmpty());
        QVERIFY(!xdts::read(&doc, "garbage").ok);
        QVERIFY(!xdts::read(&doc, "x {").ok);
    }

    void xdtsKeepsNamesAndMergesNothing()
    {
        Document a;
        a.setSceneSettings(1920, 1080, 24.0, 12, Qt::white);
        Layer *l1 = a.currentLayer();
        l1->name = QStringLiteral("背景");
        Layer *l2 = a.addLayer(LayerType::Drawing, QStringLiteral("原画"));
        Layer *l3 = a.addLayer(LayerType::Drawing, QStringLiteral("Layer 1"));
        timesheet::enterDrawing(&a, l1->uid, 0, QStringLiteral("1"), 3);
        timesheet::enterDrawing(&a, l2->uid, 0, QStringLiteral("2"), 3);
        timesheet::enterDrawing(&a, l3->uid, 0, QStringLiteral("3"), 3);
        const QByteArray data = xdts::write(a.scene());
        const int count = a.scene().drawingLayers().size();
        QVERIFY(xdts::read(&a, data).ok);
        QCOMPARE(a.scene().drawingLayers().size(), count);
        QCOMPARE(a.scene().findLayer(l1->uid)->exposure[0], QStringLiteral("1"));
        QCOMPARE(a.scene().findLayer(l2->uid)->exposure[0], QStringLiteral("2"));
        QCOMPARE(a.scene().findLayer(l3->uid)->exposure[0], QStringLiteral("3"));
    }

    void xdtsLimitsAndLocks()
    {
        // Many tracks with a huge duration are refused instead of allocating gigabytes.
        QByteArray big = "exchangeDigitalTimeSheet Save Data\n{\"timeTables\":[{\"duration\":100000,"
                         "\"fields\":[{\"fieldId\":0,\"tracks\":[";
        for (int i = 0; i < 5000; ++i)
            big += (i ? ",{}" : "{}");
        big += "]}]}]}";
        Document d;
        QVERIFY(!xdts::read(&d, big).ok);

        // Out-of-range frames are dropped; locked layers are left alone.
        const QByteArray src = "exchangeDigitalTimeSheet Save Data\n"
                               "{\"timeTables\":[{\"duration\":6,\"fields\":["
                               "{\"fieldId\":0,\"tracks\":[{\"trackNo\":0,\"frames\":["
                               "{\"frame\":0,\"data\":[{\"id\":0,\"values\":[\"1\"]}]}]}]},"
                               "{\"fieldId\":5,\"tracks\":[{\"trackNo\":0,\"frames\":["
                               "{\"frame\":2147483647,\"data\":[{\"id\":0,\"values\":[\"X\"]}]},"
                               "{\"frame\":-5,\"data\":[{\"id\":0,\"values\":[\"Y\"]}]}]}]}],"
                               "\"timeTableHeaders\":[{\"fieldId\":0,\"names\":[\"A\"]}]}]}";
        Document doc;
        doc.currentLayer()->name = QStringLiteral("A");
        doc.currentLayer()->locked = true;
        const Uid uid = doc.currentLayer()->uid;
        const xdts::ImportResult r = xdts::read(&doc, src);
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(doc.scene().findLayer(uid)->exposure.value(0).isEmpty());
        QVERIFY(doc.scene().timesheet.cameraNotes.isEmpty());
        QCOMPARE(r.frames, 6);
    }

    void editDialogueFromOneFrame()
    {
        Document doc;
        doc.setSceneSettings(1920, 1080, 24.0, 60, Qt::white);
        timesheet::setDialogue(&doc, 10, 40, QStringLiteral("A"), QStringLiteral("hello"));
        AppContext ctx;
        ctx.doc = &doc;
        TimesheetPanel panel(ctx);
        panel.resize(600, 400);
        TimesheetView *v = panel.view();
        v->select(TimesheetView::Kind::Dialogue, 0, 20, 20);
        QTimer::singleShot(0, []() {
            if (auto *dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
                dlg->accept();
        });
        v->editDialogue();
        QCOMPARE(doc.scene().timesheet.dialogue.size(), 1);
        QCOMPARE(doc.scene().timesheet.dialogue[0].start, 10);
        QCOMPARE(doc.scene().timesheet.dialogue[0].end, 40);
    }

    void pdfRowsFitPage()
    {
        Document doc;
        doc.setSceneSettings(1920, 1080, 24.0, 1000, Qt::white);
        doc.modifyTimesheet(QStringLiteral("t"), [](Timesheet &ts) { ts.framesPerSheet = 1000; });
        // 1000 frames must paginate (at least 4 pages), not overflow a single page of 500 rows.
        QVERIFY(timesheetPdfPageCount(doc.scene()) >= 4);
    }

    void noteClearAndFocus()
    {
        Document doc;
        doc.setSceneSettings(1920, 1080, 24.0, 12, Qt::white);
        timesheet::setNote(&doc, timesheet::NoteColumn::Memo, 2, 2, QStringLiteral("hi"));
        AppContext ctx;
        ctx.doc = &doc;
        TimesheetPanel panel(ctx);
        panel.resize(600, 400);
        TimesheetView *v = panel.view();
        v->select(TimesheetView::Kind::Memo, 0, 2, 2);
        v->startEdit(QStringLiteral("hi"));
        QVERIFY(v->isEditing());
        auto *ed = v->viewport()->findChild<QLineEdit *>();
        QVERIFY(ed);
        ed->clear();
        QKeyEvent ret(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(ed, &ret);
        QVERIFY(!doc.scene().timesheet.memos.contains(2));
    }

    void columnsAreCachedAndInvalidated()
    {
        Document doc;
        doc.setSceneSettings(1920, 1080, 24.0, 12, Qt::white);
        AppContext ctx;
        ctx.doc = &doc;
        TimesheetPanel panel(ctx);
        TimesheetView *v = panel.view();
        const int n = v->columns().size();
        doc.addLayer(LayerType::Drawing, QStringLiteral("X"));
        QCOMPARE(v->columns().size(), n + 1);
        QCOMPARE(TimesheetView::columnLetter(26), QStringLiteral("AA"));
    }

    void pdfExport()
    {
        Document doc;
        doc.setSceneSettings(1920, 1080, 24.0, 150, Qt::white);
        const Uid uid = doc.currentLayer()->uid;
        timesheet::enterDrawing(&doc, uid, 0, QStringLiteral("1"), 4);
        timesheet::enterDrawing(&doc, uid, 4, QStringLiteral("2"), 4);
        timesheet::addChart(&doc, uid, 0, 3, ChartSpacing::Even);
        timesheet::setCellNotes(&doc, uid, 0, 3, QStringLiteral("開"));
        timesheet::setDialogue(&doc, 2, 30, QStringLiteral("Aki"), QStringLiteral("おはようございます"));
        CutInfo ci;
        ci.title = QStringLiteral("Test");
        ci.cut = QStringLiteral("001");
        doc.setCutInfo(ci);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("sheet.pdf"));
        QString err;
        QVERIFY2(exportTimesheetPdf(doc.scene(), path, &err), qPrintable(err));
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(f.readAll().startsWith("%PDF"));
        QCOMPARE(timesheetPdfPageCount(doc.scene()), 3); // 150 frames / 72
        QVERIFY(!exportTimesheetPdf(doc.scene(), dir.filePath(QStringLiteral("no/such/x.pdf"))));
    }
};

QTEST_MAIN(TestTimesheet)
#include "tst_timesheet.moc"
