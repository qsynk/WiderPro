#include "TestSupport.h"
#include "core/Document.h"
#include "geom/FillAlgorithm.h"
#include "geom/StrokeGeometry.h"
#include "panels/PanelRegistry.h"
#include "tools/ToolManager.h"
#include "tools/ToolSupport.h"
#include "tools/annotate/NoteArt.h"
#include "tools/shapes/ShapeTool.h"

#include <QElapsedTimer>
#include <QApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

using namespace wp;

namespace {

VectorStroke mkStroke(const QVector<QPointF> &pts, bool closed, float width = 2.0f)
{
    VectorStroke s;
    s.uid = newUid();
    s.width = width;
    s.closed = closed;
    for (const QPointF &p : pts) {
        StrokePoint sp;
        sp.pos = p;
        s.points.push_back(sp);
    }
    return s;
}

ToolEvent ev(double x, double y)
{
    ToolEvent e;
    e.stagePos = QPointF(x, y);
    e.viewPos = e.stagePos;
    return e;
}

} // namespace

class TestToolsFixes : public QObject {
    Q_OBJECT
private:
    QTemporaryDir *m_dir = nullptr;

private slots:
    void initTestCase()
    {
        m_dir = new QTemporaryDir;
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_dir->path());
    }
    void cleanupTestCase() { delete m_dir; }

    void clipStrokeKeepsUntouchedClosedStroke()
    {
        // Closed square far from the (overlapping-bounds) area: untouched.
        const VectorStroke sq
            = mkStroke({ { 0, 0 }, { 100, 0 }, { 100, 100 }, { 0, 100 } }, true);
        QPainterPath area;
        area.addRect(40, 40, 20, 20); // Inside the square, never touches the outline
        const QVector<VectorStroke> out = geom::clipStroke(sq, area, false);
        QCOMPARE(out.size(), 1);
        QVERIFY(out[0].closed);
        QCOMPARE(out[0].points.size(), 4);
    }

    void clipStrokeKeepsSinglePointStroke()
    {
        const VectorStroke dot = mkStroke({ { 5, 5 } }, false, 10.0f);
        QPainterPath area;
        area.addRect(0, 0, 8, 8);
        area.addRect(20, 20, 8, 8);
        // Dot is inside the first rect: erasing (keepInside=false) removes it.
        QCOMPARE(geom::clipStroke(dot, area, false).size(), 0);
        QCOMPARE(geom::clipStroke(dot, area, true).size(), 1);
        QPainterPath away;
        away.addRect(6, 6, 20, 20); // Bounds overlap the stroke bounds, dot at (5,5) outside
        QCOMPARE(geom::clipStroke(dot, away, false).size(), 1);
    }

    void ensureCoversRefusesHugeGrowth()
    {
        BitmapCanvas bc;
        QVERIFY(bc.ensureCovers(QRectF(0, 0, 10, 10)));
        const QSize before = bc.image.size();
        QVERIFY(!bc.isNull());
        bc.ensureCovers(QRectF(0, 0, 1e6, 1e6)); // would be a terabyte
        QCOMPARE(bc.image.size(), before);
        QVERIFY(!bc.isNull());
        BitmapCanvas empty;
        QVERIFY(!empty.ensureCovers(QRectF(0, 0, 1e6, 1e6)));
        QVERIFY(empty.isNull());
    }

    void fillRegionFarApartIsBounded()
    {
        QPainterPath a, b;
        a.addRect(0, 0, 10, 10);
        b.addRect(2e6, 2e6, 10, 10);
        const geom::FillResult r
            = geom::computeFillRegion({ a, b }, {}, QPointF(1e6, 1e6), 0, 2048);
        QVERIFY(!r.ok || !r.path.isEmpty()); // returns, no multi-GB allocation
    }

    void cancelOnEmptyCellLeavesNoRedo()
    {
        Document doc;
        wptest::useVectorArt(doc);
        QVERIFY(!doc.currentLayer()->drawingAt(doc.currentFrame()));
        const int count = doc.undoStack()->count();
        DrawingEdit edit(&doc);
        QVERIFY(edit.begin());
        edit.cancel();
        QVERIFY(!doc.undoStack()->canRedo());
        QCOMPARE(doc.undoStack()->count(), count);
    }

    void stageScaleNeverZero()
    {
        Document doc;
        wptest::useVectorArt(doc);
        const QString name = doc.createDrawing(doc.currentLayer()->uid, 0);
        doc.exposeDrawing(doc.currentLayer()->uid, 0, 5, name);
        doc.setCurrentFrame(0);
        doc.modifyTransform(doc.currentLayer()->uid, QStringLiteral("t"),
            [](LayerTransform &t) {
                t.channel(Channel::ScaleX).setValue(0, 0.0, false);
                t.channel(Channel::ScaleY).setValue(0, 0.0, false);
            });
        // A zero-scale layer cannot map the pointer to drawing space: the edit is
        // refused (audit v2 P1.25) and stageScale() stays positive.
        {
            DrawingEdit edit(&doc);
            QVERIFY(!edit.begin());
            QVERIFY(edit.stageScale() > 0);
        }
        // A tiny but invertible scale is accepted and reports that scale, finite and positive.
        doc.modifyTransform(doc.currentLayer()->uid, QStringLiteral("t"),
            [](LayerTransform &t) {
                t.channel(Channel::ScaleX).setValue(0, 0.001, false);
                t.channel(Channel::ScaleY).setValue(0, 0.001, false);
            });
        DrawingEdit edit(&doc);
        QVERIFY(edit.begin());
        const double s = edit.stageScale();
        QVERIFY(s > 0);
        QVERIFY(std::isfinite(30.0 / s));
        QVERIFY(std::abs(s - 0.001) < 1e-4);
        edit.cancel();
    }

    void noteTextSplitsLines()
    {
        const FillRegion one = noteart::textFill({ 0, 50 }, QStringLiteral("ab"), 20, 1);
        const FillRegion two = noteart::textFill({ 0, 50 }, QStringLiteral("ab\ncd"), 20, 1);
        QVERIFY(two.path.boundingRect().height() > one.path.boundingRect().height() * 1.5);
    }

    void toolSwitchCommitsPolyline()
    {
        Document doc;
        wptest::useVectorArt(doc);
        ToolManager tm(&doc, nullptr);
        tm.setCurrentTool(QStringLiteral("polyline"));
        auto *poly = tm.currentTool();
        QCOMPARE(poly->id(), QStringLiteral("polyline"));
        poly->press(ev(0, 0));
        poly->release(ev(0, 0));
        poly->press(ev(50, 0));
        poly->release(ev(50, 0));
        poly->press(ev(50, 50));
        poly->release(ev(50, 50));
        tm.setCurrentTool(QStringLiteral("brush"));
        Drawing *d = doc.currentLayer()->drawingAt(doc.currentFrame());
        QVERIFY(d);
        QVERIFY(!d->layer(doc.currentArtLayer()).strokes.isEmpty());
    }

    // Holding an Alt+<key> tool shortcut and releasing the key while Alt is
    // still down returns to the previous tool (the shortcut's own modifiers
    // are not an extra chord); a release with an extra modifier does not.
    void springLoadWorksForAltShortcuts()
    {
        Document doc;
        ToolManager tm(&doc, nullptr);
        QWidget parent;
        tm.createActions(&parent);
        Tool *target = nullptr;
        for (Tool *t : tm.tools()) {
            QAction *a = tm.actionFor(t->id());
            if (t->id() != QLatin1String("brush") && a && a->shortcut().count() == 1
                && a->shortcut()[0].keyboardModifiers() == Qt::AltModifier) {
                target = t;
                break;
            }
        }
        QVERIFY(target);
        const QKeyCombination combo = tm.actionFor(target->id())->shortcut()[0];
        auto holdAndRelease = [&](Qt::KeyboardModifiers releaseMods) {
            // Only what follows a key at once counts as its doing (250 ms). A
            // busy machine can stall for longer: then the key is pressed again.
            QElapsedTimer since;
            do {
                tm.setCurrentTool(QStringLiteral("brush"));
                QTest::qWait(300); // Not a second press of the same key
                since.start();
                QKeyEvent press(QEvent::KeyPress, combo.key(), combo.keyboardModifiers());
                QApplication::sendEvent(&parent, &press);
                tm.actionFor(target->id())->trigger(); // What the shortcut does
            } while (since.elapsed() > 200);
            QCOMPARE(tm.currentTool(), target);
            QTest::qWait(400); // Held past the spring-load threshold
            QKeyEvent rel(QEvent::KeyRelease, combo.key(), releaseMods);
            QApplication::sendEvent(&parent, &rel);
        };
        holdAndRelease(Qt::AltModifier);
        QCOMPARE(tm.currentTool()->id(), QStringLiteral("brush"));
        holdAndRelease(Qt::AltModifier | Qt::ControlModifier);
        QCOMPARE(tm.currentTool(), target);
    }

    // A rebuild queued by one tool's optionsChanged must not show that tool's
    // options after the user switched to another tool.
    void toolPropertiesFollowsToolSwitchDuringQueuedRebuild()
    {
        Document doc;
        ToolManager tm(&doc, nullptr);
        AppContext ctx;
        ctx.doc = &doc;
        ctx.tools = &tm;
        QWidget *panel = nullptr;
        for (const PanelInfo &p : PanelRegistry::panels())
            if (p.id == QLatin1String("toolproperties"))
                panel = p.create(ctx, nullptr);
        QVERIFY(panel);
        std::unique_ptr<QWidget> owner(panel);
        tm.setCurrentTool(QStringLiteral("brush"));
        Tool *brush = tm.currentTool();
        Tool *other = tm.tool(QStringLiteral("eraser"));
        QVERIFY(brush && other);
        emit brush->optionsChanged(); // Queues a rebuild for the brush
        tm.setCurrentTool(QStringLiteral("eraser"));
        QCoreApplication::processEvents();
        QCoreApplication::processEvents();
        bool showsEraser = false;
        bool showsBrush = false;
        for (QLabel *label : panel->findChildren<QLabel *>()) {
            showsEraser = showsEraser || label->text() == other->name();
            showsBrush = showsBrush || label->text() == brush->name();
        }
        QVERIFY(showsEraser);
        QVERIFY(!showsBrush);
    }

    void springLoadNotArmedByToolbarClick()
    {
        Document doc;
        wptest::useVectorArt(doc);
        ToolManager tm(&doc, nullptr);
        QWidget parent;
        tm.createActions(&parent);
        tm.setCurrentTool(QStringLiteral("brush"));
        Tool *target = nullptr;
        for (Tool *t : tm.tools())
            if (t->id() != QLatin1String("brush") && tm.actionFor(t->id())
                && !tm.actionFor(t->id())->shortcut().isEmpty()
                && tm.actionFor(t->id())->shortcut().count() == 1) {
                target = t;
                break;
            }
        QVERIFY(target);
        tm.actionFor(target->id())->trigger(); // mouse-style activation, no key press
        QCOMPARE(tm.currentTool(), target);
        QTest::qWait(400);
        const int key = tm.actionFor(target->id())->shortcut()[0].key();
        QKeyEvent rel(QEvent::KeyRelease, key, Qt::NoModifier);
        QApplication::sendEvent(&parent, &rel);
        QCOMPARE(tm.currentTool(), target);
    }
};

QTEST_MAIN(TestToolsFixes)
#include "tst_tools_fixes.moc"
