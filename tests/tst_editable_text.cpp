#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/TextSource.h"
#include "io/ProjectIO.h"
#include "tools/inkpaint/TextTool.h"
#include "tools/select/SelectionSupport.h"

#include <QPlainTextEdit>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

using namespace wp;

class TestEditableText : public QObject {
    Q_OBJECT
    static const FillRegion &first(Document &doc)
    {
        return sel::currentArt(&doc, *doc.currentDrawing()).fills.first();
    }
private slots:
    void reopenAndRevise()
    {
        Document doc;
        CanvasView view(&doc);
        view.resize(600, 400);
        TextTool tool;
        tool.setContext(&doc, &view, nullptr);
        tool.activate();
        const auto original = doc.currentLayerUid();
        const auto art = doc.currentArtLayer();
        doc.currentLayer()->artMode[int(art)] = ArtMode::Bitmap;
        tool.settings().size = 36;
        tool.settings().bold = true;
        tool.settings().vertical = true;
        tool.settings().ruby = true;
        const QString label = QStringLiteral("｜東京《とうきょう》12");
        QVERIFY(tool.commitText(label, { -80, -60 }));
        QVERIFY(doc.currentLayerUid() != original);
        QCOMPARE(doc.undoStack()->count(), 1);
        const auto uid = doc.currentLayerUid();
        QCOMPARE(first(doc).textSource.value("text").toString(), label);
        doc.undoStack()->undo();
        QVERIFY(!doc.scene().findLayer(uid));
        doc.undoStack()->redo();
        QTemporaryDir tmp;
        auto path = tmp.filePath("text.wpro");
        QVERIFY(io::saveScene(doc.scene(), path));
        auto scene = io::loadScene(path);
        QVERIFY(scene);
        doc.resetScene(std::move(scene));
        doc.setCurrentLayer(uid);
        doc.setCurrentArtLayer(art);
        QVERIFY(doc.currentDrawing());
        const auto old = first(doc);
        QCOMPARE(old.textSource.value("text").toString(), label);
        ToolEvent event;
        event.stagePos = old.path.boundingRect().center();
        event.viewPos = view.mapToView(event.stagePos);
        tool.settings().vertical = false;
        tool.press(event);
        auto *editor = view.findChild<QPlainTextEdit *>();
        QVERIFY(editor);
        QCOMPARE(editor->toPlainText(), label);
        QVERIFY(tool.settings().vertical && tool.settings().bold && tool.settings().ruby);
        QCOMPARE(tool.settings().size, 36.);
        editor->setPlainText("98");
        QTest::keyClick(editor, Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(first(doc).uid, old.uid);
        QCOMPARE(first(doc).color, old.color);
        QCOMPARE(first(doc).textSource.value("text").toString(), QString("98"));
        QCOMPARE(sel::currentArt(&doc, *doc.currentDrawing()).fills.size(), 1);
        QVERIFY(first(doc).path != old.path);
        doc.undoStack()->undo();
        QCOMPARE(first(doc).path, old.path);
        doc.undoStack()->redo();
        QCOMPARE(first(doc).textSource.value("text").toString(), QString("98"));
        tool.deactivate();
    }
    void transformAndCancel()
    {
        Document doc;
        CanvasView view(&doc);
        TextTool tool;
        tool.setContext(&doc, &view, nullptr);
        doc.currentLayer()->artMode[int(doc.currentArtLayer())] = ArtMode::Vector;
        QVERIFY(tool.commitText("Moon", { 10, 20 }));
        const auto before = first(doc);
        QTransform t;
        t.translate(40, 30);
        t.rotate(20);
        auto art = sel::currentArt(&doc, *doc.currentDrawing());
        sel::transformItems(art, { before.uid }, t);
        const auto after = art.fills.first();
        QCOMPARE(typeset::placement(after.textSource), typeset::placement(before.textSource) * t);
        ToolEvent e;
        e.stagePos = before.path.boundingRect().center();
        tool.press(e);
        auto *box = view.findChild<QPlainTextEdit *>();
        QVERIFY(box);
        box->setPlainText("cancel me");
        const auto count = doc.undoStack()->count();
        QTest::keyClick(box, Qt::Key_Escape);
        QCOMPARE(doc.undoStack()->count(), count);
        QCOMPARE(first(doc).textSource, before.textSource);
        doc.currentLayer()->locked = true;
        QVERIFY(!tool.commitText("locked", { 0, 0 }));
    }
    void JapaneseLayout()
    {
        TextTool tool;
        tool.settings().vertical = true;
        auto single = tool.layoutText("12").boundingRect();
        tool.settings().combineDigits = false;
        auto two = tool.layoutText("12").boundingRect();
        QVERIFY(two.height() > single.height() + 20);
        tool.settings().ruby = true;
        QVERIFY(tool.layoutText("|A《a》").boundingRect().width()
            > tool.layoutText("A").boundingRect().width());
        const auto cols = tool.layoutText("A\nBB");
        QVERIFY(cols.boundingRect().width() > 48);
        // Second column extends farther down on the left.
        const auto bounds = cols.boundingRect();
        QVERIFY(cols.intersects(QRectF(bounds.left(), bounds.center().y() + 10, 40, 40)));
        tool.settings().vertical = false;
        QVERIFY(tool.layoutText("|A《a》").boundingRect().height()
            > tool.layoutText("A").boundingRect().height());
        QVERIFY(tool.layoutText("A").boundingRect().width() > 0);
    }
    void multilineEditorFitsCanvas()
    {
        Document doc;
        CanvasView view(&doc);
        view.resize(600, 400);
        TextTool tool;
        tool.setContext(&doc, &view, nullptr);
        tool.settings().vertical = true;
        tool.press(ToolEvent { });
        auto *box = view.findChild<QPlainTextEdit *>();
        QVERIFY(box);
        box->setPlainText("first\nsecond\nthird");
        QVERIFY(box->height() >= 3 * box->fontMetrics().height());
        QVERIFY(view.rect().contains(box->geometry()));
        box->setPlainText(QString("long line\n").repeated(100));
        QVERIFY(view.rect().contains(box->geometry()));
        tool.cancel();
        QCOMPARE(doc.undoStack()->count(), 0);
    }
    void bakedBitmap()
    {
        Document doc;
        TextTool tool;
        tool.setContext(&doc, nullptr, nullptr);
        const auto layer = doc.currentLayerUid();
        doc.currentLayer()->artMode[int(doc.currentArtLayer())] = ArtMode::Bitmap;
        tool.settings().editable = false;
        QVERIFY(tool.commitText("paint", { 0, 0 }));
        QCOMPARE(doc.currentLayerUid(), layer);
        QVERIFY(!sel::currentArt(&doc, *doc.currentDrawing()).bitmap.isNull());
    }
};
QTEST_MAIN(TestEditableText)
#include "tst_editable_text.moc"
