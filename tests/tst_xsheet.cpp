#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "panels/xsheet/SubstitutionsPanel.h"
#include "panels/xsheet/XsheetPanel.h"

#include <QKeyEvent>
#include <QTest>

using namespace wp;

class TestXsheet : public QObject {
    Q_OBJECT

private:
    static const CommandInfo *findCommand(const QVector<CommandInfo> &all, const QString &id)
    {
        for (const CommandInfo &c : all)
            if (c.id == id)
                return &c;
        return nullptr;
    }

private slots:
    void typedEntryCreatesAndExposes()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        XsheetPanel panel(ctx);
        panel.resize(400, 300);
        Layer *l = doc.currentLayer();
        QVERIFY(l);
        QVERIFY(panel.columnCount() >= 1);

        QTest::mouseClick(panel.viewport(), Qt::LeftButton, {}, panel.cellCenter(0, 2));
        QCOMPARE(doc.currentFrame(), 2);
        QVERIFY(doc.cellSelection().contains(l->uid, 2));

        QTest::keyClick(&panel, Qt::Key_A);
        QVERIFY(panel.isEditing());
        QVERIFY(panel.enterDrawing(QStringLiteral("a1")));
        QVERIFY(l->findDrawing(QStringLiteral("a1")));
        QCOMPARE(l->drawingNameAt(2), QStringLiteral("a1"));
        QCOMPARE(doc.currentFrame(), 3);

        // One undo step removes both the drawing and its exposure.
        doc.undoStack()->undo();
        QVERIFY(!l->findDrawing(QStringLiteral("a1")));
        QVERIFY(l->drawingNameAt(2).isEmpty());
        doc.undoStack()->redo();
        QCOMPARE(l->drawingNameAt(2), QStringLiteral("a1"));

        // Re-using an existing drawing does not create another one.
        const size_t count = l->drawings.size();
        doc.setCurrentFrame(5);
        doc.setCellSelection({});
        QVERIFY(panel.enterDrawing(QStringLiteral("a1")));
        QCOMPARE(l->drawings.size(), count);
        QCOMPARE(l->drawingNameAt(5), QStringLiteral("a1"));

        QVERIFY(!panel.enterDrawing(QStringLiteral("bad name!")));
    }

    void deleteClearsCells()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        XsheetPanel panel(ctx);
        Layer *l = doc.currentLayer();
        doc.setCurrentFrame(0);
        const QString n = doc.createDrawing(l->uid, 0);
        doc.exposeDrawing(l->uid, 0, 3, n);
        QCOMPARE(l->drawingNameAt(2), n);

        CellSelection sel;
        sel.layers = { l->uid };
        sel.from = 1;
        sel.to = 2;
        doc.setCellSelection(sel);
        QTest::keyClick(&panel, Qt::Key_Delete);
        QCOMPARE(l->drawingNameAt(0), n);
        QVERIFY(l->drawingNameAt(1).isEmpty());
        QVERIFY(l->drawingNameAt(2).isEmpty());
        QCOMPARE(l->drawingNameAt(3), n);
        doc.undoStack()->undo();
        QCOMPARE(l->drawingNameAt(2), n);

        // Locked layers are left alone.
        doc.modifyLayer(l->uid, QStringLiteral("lock"), [](Layer &ly) { ly.locked = true; });
        panel.deleteSelection();
        QCOMPARE(l->drawingNameAt(2), n);
    }

    void substitutionReplacesHold()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        DrawingSubstitutionsPanel panel(ctx);
        Layer *l = doc.currentLayer();
        const QString a = doc.createDrawing(l->uid, 0);
        const QString b = doc.createDrawing(l->uid, 5);
        doc.exposeDrawing(l->uid, 0, 3, a);
        doc.setCurrentFrame(2);
        QCOMPARE(panel.itemCount(), 2);

        panel.substitute(b);
        for (int f = 0; f <= 3; ++f)
            QCOMPARE(l->drawingNameAt(f), b);

        // With a cell selection only those cells change.
        CellSelection sel;
        sel.layers = { l->uid };
        sel.from = 1;
        sel.to = 1;
        doc.setCellSelection(sel);
        panel.substitute(a);
        QCOMPARE(l->drawingNameAt(0), b);
        QCOMPARE(l->drawingNameAt(1), a);
        QCOMPARE(l->drawingNameAt(2), b);
        QVERIFY(!substituteDrawing(&doc, QStringLiteral("missing")));
    }

    void nextPrevCommands()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        Layer *l = doc.currentLayer();
        const QString a = doc.createDrawing(l->uid, 0);
        const QString b = doc.createDrawing(l->uid, 1);
        const QString c = doc.createDrawing(l->uid, 2);
        doc.setCurrentFrame(0);
        doc.setCellSelection({});

        const QVector<CommandInfo> all = CommandRegistry::commands();
        const CommandInfo *next = findCommand(all, QStringLiteral("drawing.nextSubstitution"));
        const CommandInfo *prev = findCommand(all, QStringLiteral("drawing.prevSubstitution"));
        QVERIFY(next && prev);
        QCOMPARE(next->shortcut.text, QStringLiteral("]"));
        QCOMPARE(prev->shortcut.text, QStringLiteral("["));

        next->run(ctx);
        QCOMPARE(l->drawingNameAt(0), b);
        next->run(ctx);
        QCOMPARE(l->drawingNameAt(0), c);
        next->run(ctx); // wraps
        QCOMPARE(l->drawingNameAt(0), a);
        prev->run(ctx); // wraps back
        QCOMPARE(l->drawingNameAt(0), c);
        prev->run(ctx);
        QCOMPARE(l->drawingNameAt(0), b);
    }

    void thumbnailCacheInvalidation()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        DrawingSubstitutionsPanel panel(ctx);
        Layer *l = doc.currentLayer();
        const QString a = doc.createDrawing(l->uid, 0);
        const QString b = doc.createDrawing(l->uid, 1);
        QCOMPARE(panel.itemCount(), 2);
        const int rendered = panel.renderCount();
        QVERIFY(rendered >= 2);

        // No changes: nothing is re-rendered.
        doc.setCurrentFrame(1);
        panel.flush();
        QCOMPARE(panel.renderCount(), rendered);

        // Changing one drawing invalidates only that thumbnail.
        doc.setDrawingMark(l->uid, a, DrawingMark::Key);
        QCOMPARE(panel.itemCount(), 2);
        QCOMPARE(panel.renderCount(), rendered + 1);

        // A palette change invalidates everything.
        doc.notifyPaletteChanged();
        QCOMPARE(panel.itemCount(), 2);
        QCOMPARE(panel.renderCount(), rendered + 3);

        // Thumbnail size change re-renders at the new size.
        panel.setThumbnailSize(100);
        QCOMPARE(panel.thumbnailSize(), 100);
        QCOMPARE(panel.renderCount(), rendered + 5);

        // Deleting a drawing drops its cache entry.
        doc.deleteDrawing(l->uid, b);
        QCOMPARE(panel.itemCount(), 1);
        QCOMPARE(panel.cachedCount(), 1);

        // Document reset with no crash.
        doc.resetScene(std::make_unique<Scene>());
        QCOMPARE(panel.itemCount(), 0);
    }
    void celsCanBeCopiedAndPastedOnTheSheet()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        XsheetPanel panel(ctx);
        panel.resize(400, 400);
        panel.show();
        const Uid uid = doc.scene().drawingLayers().first()->uid;
        doc.setCurrentLayer(uid);
        doc.createDrawing(uid, 0);
        doc.exposeDrawing(uid, 0, 2, QStringLiteral("1"));
        doc.setCellSelection({ { uid }, 0, 2 });
        QTest::keyClick(&panel, Qt::Key_C, Qt::ControlModifier);
        doc.setCellSelection({ { uid }, 6, 6 });
        QTest::keyClick(&panel, Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(doc.layer(uid)->drawingNameAt(8), QStringLiteral("1"));
        if (!qEnvironmentVariableIsEmpty("WP_SHOT"))
            panel.grab().save(qEnvironmentVariable("WP_SHOT"));
    }
};

QTEST_MAIN(TestXsheet)
#include "tst_xsheet.moc"
