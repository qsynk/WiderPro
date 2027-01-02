#include "PerfSupport.h"
#include "core/Document.h"
#include "tools/shapes/EffectLinesTool.h"

#include <QElapsedTimer>
#include <QKeyEvent>
#include <QLineF>
#include <QTest>
#include <QUndoStack>

#include <cmath>

using namespace wp;

namespace {

void setup(Document &doc, ArtMode mode)
{
    doc.setSceneSettings(640, 480, 24, 20, Qt::white);
    Layer *layer = doc.currentLayer();
    doc.setCurrentArtLayer(ArtLayer::Line);
    layer->artMode[int(ArtLayer::Line)] = mode;
    doc.exposeDrawing(layer->uid, 0, 20, doc.createDrawing(layer->uid, 0));
    doc.undoStack()->clear();
}

ToolEvent at(double x, double y)
{
    ToolEvent e;
    e.stagePos = QPointF(x, y);
    return e;
}

void drag(Tool &tool, QPointF from, QPointF to)
{
    tool.press(at(from.x(), from.y()));
    tool.move(at(to.x(), to.y()));
    tool.release(at(to.x(), to.y()));
}

void key(Tool &tool, int k)
{
    QKeyEvent e(QEvent::KeyPress, k, Qt::NoModifier);
    tool.keyPress(&e);
}

ArtContent &art(Document &d) { return d.currentDrawing()->layer(ArtLayer::Line); }

} // namespace

class TestEffectLines : public QObject {
    Q_OBJECT

private slots:
    void focusLinesStayClearOfTheCentreAndCommitOnce()
    {
        Document d;
        setup(d, ArtMode::Vector);
        FocusLinesTool tool;
        tool.setContext(&d, nullptr, nullptr);
        drag(tool, { 0, 0 }, { 120, 80 });
        QVERIFY(tool.isPending());
        QVERIFY(art(d).strokes.isEmpty()); // Still adjustable
        for (const auto &l : tool.lines())
            QVERIFY(std::hypot(l.to.x() / 120, l.to.y() / 80) >= 0.999);

        // The handle on the right widens the clear area, the slider the number.
        drag(tool, { 120, 0 }, { 200, 0 });
        QCOMPARE(tool.placement().b, QPointF(200, 80));
        tool.settings().count = 60;
        key(tool, Qt::Key_Return);
        QVERIFY(!tool.isPending());
        QCOMPARE(art(d).strokes.size(), 60);
        QCOMPARE(d.undoStack()->count(), 1);
        d.undoStack()->undo();
        QVERIFY(art(d).strokes.isEmpty());
    }

    void speedLinesFollowTheDragAndAClickElsewhereFinishes()
    {
        Document d;
        setup(d, ArtMode::Vector);
        SpeedLinesTool tool;
        tool.setContext(&d, nullptr, nullptr);
        drag(tool, { -200, 0 }, { 200, 0 });
        tool.settings().gap = 0.5;
        const auto lines = tool.lines();
        QCOMPARE(lines.size(), tool.settings().count);
        for (const auto &l : lines) {
            QCOMPARE(l.from.y(), l.to.y()); // Along the drag
            QVERIFY(l.to.x() > l.from.x());
            QVERIFY(std::abs(l.from.y()) >= 0.49 * tool.placement().halfWidth);
        }
        tool.press(at(0, 230));
        tool.release(at(0, 230));
        QVERIFY(!tool.isPending());
        QCOMPARE(art(d).strokes.size(), lines.size());
    }

    void escapeDropsThemAndSwitchingToolKeepsThem()
    {
        Document d;
        setup(d, ArtMode::Bitmap);
        FocusLinesTool tool;
        tool.setContext(&d, nullptr, nullptr);
        drag(tool, { 0, 0 }, { 60, 60 });
        key(tool, Qt::Key_Escape);
        QVERIFY(!tool.isPending());
        QCOMPARE(d.undoStack()->count(), 0);
        drag(tool, { 0, 0 }, { 60, 60 });
        tool.deactivate();
        QCOMPARE(d.undoStack()->count(), 1);
        QVERIFY(!art(d).bitmap.bounds().isEmpty());
    }

    void onALockedLayerTheLinesWaitAndUndoDropsOnlyThem()
    {
        Document d;
        setup(d, ArtMode::Vector);
        FocusLinesTool tool;
        tool.setContext(&d, nullptr, nullptr);
        drag(tool, { 0, 0 }, { 60, 60 });
        const auto placed = tool.placement().b;
        d.currentLayer()->locked = true;
        key(tool, Qt::Key_Return);
        QVERIFY(tool.isPending());
        drag(tool, { -300, -200 }, { -250, -150 }); // A click elsewhere keeps them too
        QVERIFY(tool.isPending());
        QCOMPARE(tool.placement().b, placed);
        d.currentLayer()->locked = false;
        key(tool, Qt::Key_Return);
        QVERIFY(!tool.isPending());
        QCOMPARE(d.undoStack()->count(), 1);

        drag(tool, { 0, 0 }, { 60, 60 });
        QKeyEvent undo(QEvent::KeyPress, Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(tool.wantsKey(&undo));
        tool.keyPress(&undo);
        QVERIFY(!tool.isPending());
        QCOMPARE(d.undoStack()->index(), 1);
    }

    void drawingThemOnAFullFrameDoesNotStall()
    {
        Document d;
        setup(d, ArtMode::Bitmap);
        d.setSceneSettings(1920, 1080, 24, 20, Qt::white);
        FocusLinesTool tool;
        tool.setContext(&d, nullptr, nullptr);
        drag(tool, { 960, 540 }, { 1100, 640 });
        QElapsedTimer t;
        t.start();
        QVERIFY(tool.apply());
        qDebug() << "apply ms" << t.elapsed();
        QVERIFY(t.elapsed() < wptest::perfLimitMs(1200)); // Far more than it needs; all at once took seconds
    }

    void sameSeedSameLines()
    {
        Document d;
        setup(d, ArtMode::Vector);
        FocusLinesTool tool;
        tool.setContext(&d, nullptr, nullptr);
        drag(tool, { 0, 0 }, { 60, 60 });
        const auto first = tool.lines();
        QCOMPARE(tool.lines().first().to, first.first().to);
        tool.shuffle();
        QVERIFY(tool.lines().first().to != first.first().to);
        tool.discard();
    }
};

QTEST_MAIN(TestEffectLines)
#include "tst_effect_lines.moc"
