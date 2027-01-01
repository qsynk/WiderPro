#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "lettering/Lettering.h"
#include "tools/inkpaint/TextTool.h"
#include "tools/lettering/BalloonTool.h"
#include "tools/lettering/TextBox.h"
#include "tools/select/SelectionSupport.h"

#include <QPlainTextEdit>
#include <QTest>
#include <QUndoStack>

using namespace wp;
using namespace wp::lettering;

namespace {

struct Bench {
    Document doc;
    CanvasView view { &doc };
    BalloonTool tool;

    Bench()
    {
        view.resize(900, 700);
        tool.setContext(&doc, &view, nullptr);
        tool.activate();
    }
    ~Bench() { tool.deactivate(); }

    ToolEvent at(const QPointF &stage, Qt::KeyboardModifiers keys = {})
    {
        ToolEvent e;
        e.stagePos = stage;
        e.viewPos = view.mapToView(stage);
        e.modifiers = keys;
        return e;
    }
    void drag(Tool &t, const QPointF &from, const QPointF &to, Qt::KeyboardModifiers keys = {})
    {
        t.press(at(from, keys));
        t.move(at((from + to) / 2, keys));
        t.move(at(to, keys));
        t.release(at(to, keys));
    }
    TextBox *box() { return view.findChild<TextBox *>(); }
    // Boxes are deleted later; the next look must not find the old one.
    void type(const QString &words)
    {
        TextBox *b = box();
        QVERIFY(b);
        b->setPlainText(words);
        QTest::keyClick(b, Qt::Key_Return, Qt::ControlModifier);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    const ArtContent &art() { return sel::currentArt(&doc, *doc.currentDrawing()); }
};

} // namespace

class TestBalloonTool : public QObject {
    Q_OBJECT
private slots:
    void dragTypeAndUndo()
    {
        Bench b;
        const Uid drawingLayer = b.doc.currentLayerUid(); // A bitmap layer
        b.drag(b.tool, { -200, -150 }, { 100, 50 });
        QVERIFY(b.doc.currentLayerUid() != drawingLayer);
        QCOMPARE(b.doc.currentLayer()->name, QString("Lettering"));
        QCOMPARE(b.doc.undoStack()->count(), 1);
        QCOMPARE(balloons(b.art()).size(), 1);
        QVERIFY(b.box()); // The cursor is in the text at once
        const QString id = b.tool.selected();
        b.box()->setPlainText("Hel");
        QCOMPARE(balloonOf(b.art(), id)->text, QString("Hel")); // Shows while typing
        b.type("Hello there");
        QCOMPARE(b.doc.undoStack()->count(), 2);
        QCOMPARE(balloonOf(b.art(), id)->text, QString("Hello there"));
        b.doc.undoStack()->undo();
        QCOMPARE(balloonOf(b.art(), id)->text, QString());
        b.doc.undoStack()->undo();
        QCOMPARE(b.doc.scene().layersInOrder().size(), 1); // Balloon and layer were one step
        b.doc.undoStack()->redo();
        b.doc.undoStack()->redo();
        QCOMPARE(balloonOf(b.art(), id)->text, QString("Hello there"));
        // The next one goes to the same layer.
        const Uid lettering = b.doc.currentLayerUid();
        b.doc.setCurrentLayer(drawingLayer);
        b.drag(b.tool, { 150, 100 }, { 380, 260 });
        b.type("Again");
        QCOMPARE(b.doc.currentLayerUid(), lettering);
        QCOMPARE(balloons(b.art()).size(), 2);
    }

    void handlesMoveCopyAndDelete()
    {
        Bench b;
        b.drag(b.tool, { -200, -150 }, { 100, 50 });
        b.type("One");
        const QString id = b.tool.selected();
        QVERIFY(!id.isEmpty());
        int steps = b.doc.undoStack()->count();

        const QRectF before = bounds(b.art(), id);
        b.drag(b.tool, { -50, -50 }, { -20, -30 });
        QCOMPARE(b.doc.undoStack()->count(), ++steps);
        QCOMPARE(bounds(b.art(), id).topLeft(), before.topLeft() + QPointF(30, 20));

        // The right edge: the left one stays.
        QTransform at;
        Balloon now = *balloonOf(b.art(), id, &at);
        const QPointF right = at.map(QPointF(now.size.width() / 2, 0));
        b.drag(b.tool, right, right + QPointF(80, 0));
        Balloon wider = *b.tool.selectedBalloon(&at);
        QVERIFY(std::abs(wider.size.width() - now.size.width() - 80) < 1.5);
        QCOMPARE(b.doc.undoStack()->count(), ++steps);

        const QPointF tip = at.map(wider.tails.first().tip);
        b.drag(b.tool, tip, tip + QPointF(60, 20));
        Balloon pointed = *b.tool.selectedBalloon(&at);
        QVERIFY(QLineF(at.map(pointed.tails.first().tip), tip + QPointF(60, 20)).length() < 1.5);
        QCOMPARE(b.doc.undoStack()->count(), ++steps);

        b.drag(b.tool, at.map(QPointF()), at.map(QPointF(0, 220)), Qt::AltModifier);
        QCOMPARE(balloons(b.art()).size(), 2);
        QCOMPARE(b.doc.undoStack()->count(), ++steps);
        QVERIFY(b.tool.selected() != id);

        QVERIFY(b.tool.handleEditAction(EditAction::Delete));
        QCOMPARE(balloons(b.art()), QStringList { id });
        QCOMPARE(b.art().fills.size(), 3);
        QCOMPARE(b.doc.undoStack()->count(), ++steps);
    }

    void doubleClickChangesTheWords()
    {
        Bench b;
        b.drag(b.tool, { -200, -150 }, { 100, 50 });
        b.type("Frist");
        const QString id = b.tool.selected();
        // As Qt sends it: press, release, double click, release.
        b.tool.press(b.at({ -50, -50 }));
        b.tool.release(b.at({ -50, -50 }));
        b.tool.doubleClick(b.at({ -50, -50 }));
        b.tool.release(b.at({ -50, -50 }));
        QVERIFY(b.box());
        QCOMPARE(b.box()->toPlainText(), QString("Frist"));
        b.box()->setPlainText("Fir");
        QCOMPARE(balloonOf(b.art(), id)->text, QString("Fir"));
        b.type("First");
        QCOMPARE(balloonOf(b.art(), id)->text, QString("First"));
        // Esc drops what was typed.
        const int steps = b.doc.undoStack()->count();
        b.tool.doubleClick(b.at({ -50, -50 }));
        b.box()->setPlainText("no");
        QTest::keyClick(b.box(), Qt::Key_Escape);
        QCOMPARE(balloonOf(b.art(), id)->text, QString("First"));
        QCOMPARE(b.doc.undoStack()->count(), steps);
    }

    void aPenTapsTwice()
    {
        Bench b;
        b.drag(b.tool, { -200, -150 }, { 100, 50 });
        b.type("Tap");
        for (const qint64 at : { 10000, 10120 }) {
            ToolEvent e = b.at({ -50, -50 });
            e.timestampMs = at;
            b.tool.press(e);
            b.tool.release(e);
        }
        QVERIFY(b.box());
        b.type("Tapped");
        QCOMPARE(balloonOf(b.art(), b.tool.selected())->text, QString("Tapped"));
    }

    void optionsChangeTheChosenOne()
    {
        Bench b;
        b.drag(b.tool, { -200, -150 }, { 100, 50 });
        b.type("Boo");
        const QString id = b.tool.selected();
        const int steps = b.doc.undoStack()->count();
        const auto all = styles();
        b.tool.useStyle(all[1]); // Thought
        QCOMPARE(balloonOf(b.art(), id)->shape, Shape::Cloud);
        QCOMPARE(balloonOf(b.art(), id)->text, QString("Boo"));
        QCOMPARE(b.doc.undoStack()->count(), steps + 1);
        std::unique_ptr<QWidget> options(b.tool.createOptionsWidget(nullptr));
        QVERIFY(options);
        // The next balloon looks like the last one.
        QCOMPARE(b.tool.look().shape, Shape::Cloud);
    }

    void textToolMovesAndWraps()
    {
        Document doc;
        CanvasView view(&doc);
        view.resize(900, 700);
        TextTool tool;
        tool.setContext(&doc, &view, nullptr);
        tool.activate();
        doc.currentLayer()->artMode.fill(ArtMode::Vector);
        tool.settings().size = 30;
        QVERIFY(tool.commitText("several words in one long line", { -200, 0 }));
        const auto fill = [&]() { return sel::currentArt(&doc, *doc.currentDrawing()).fills.first(); };
        const QRectF before = fill().path.boundingRect();
        const auto at = [&](const QPointF &stage) {
            ToolEvent e;
            e.stagePos = stage;
            e.viewPos = view.mapToView(stage);
            return e;
        };
        const QPointF grip = before.center();
        tool.press(at(grip));
        tool.move(at(grip + QPointF(40, 60)));
        tool.release(at(grip + QPointF(40, 60)));
        QCOMPARE(fill().path.boundingRect().topLeft(), before.topLeft() + QPointF(40, 60));
        QCOMPARE(doc.undoStack()->count(), 2);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

        // The handle at the right sets where lines wrap.
        const QRectF moved = fill().path.boundingRect();
        tool.press(at(moved.center()));
        tool.release(at(moved.center()));
        const QPointF handle(moved.right(), moved.center().y());
        tool.press(at(handle));
        tool.move(at({ moved.left() + moved.width() / 3, handle.y() }));
        tool.release(at({ moved.left() + moved.width() / 3, handle.y() }));
        QVERIFY(fill().path.boundingRect().height() > moved.height() * 1.8);
        QVERIFY(fill().textSource.value("width").toDouble() > 0);
        tool.deactivate();
        QCOMPARE(doc.undoStack()->count(), 3);
    }

    void outlinedLettersStayOneText()
    {
        Document doc;
        CanvasView view(&doc);
        TextTool tool;
        tool.setContext(&doc, &view, nullptr);
        doc.currentLayer()->artMode.fill(ArtMode::Vector);
        tool.settings().edge = 4;
        QVERIFY(tool.commitText("BAM", { 0, 0 }));
        const ArtContent &art = sel::currentArt(&doc, *doc.currentDrawing());
        QCOMPARE(art.fills.size(), 2);
        QCOMPARE(words(art).size(), 1);
        QCOMPARE(words(art).first().text, QString("BAM"));
        QVERIFY(art.fills.first().path.boundingRect().contains(art.fills.last().path.boundingRect()));
    }
};
QTEST_MAIN(TestBalloonTool)
#include "tst_balloon_tool.moc"
