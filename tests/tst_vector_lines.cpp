#include "app/CommandRegistry.h"
#include "canvas/LayerRunCache.h"
#include "core/Document.h"
#include "geom/StrokeGeometry.h"
#include "geom/VectorLines.h"
#include "io/ProjectIO.h"
#include "render/Renderer.h"
#include "tools/ToolManager.h"
#include "tools/drawing/PencilTool.h"
#include "tools/select/SelectTool.h"

#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QInputDialog>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUndoStack>

#include <algorithm>

using namespace wp;

class TestVectorLines : public QObject {
    Q_OBJECT
    static VectorStroke line(double from, double to)
    {
        VectorStroke s;
        s.uid = newUid();
        s.type = StrokeType::Pencil;
        s.width = s.minWidth = 4;
        s.cap = Qt::FlatCap;
        s.points = { { { from, 0 } }, { { (from + to) * .5, 0 } }, { { to, 0 } } };
        return s;
    }
    static void setup(Document &doc)
    {
        doc.setSceneSettings(160, 120, 24, 20, Qt::white);
        auto *layer = doc.currentLayer();
        doc.setCurrentArtLayer(ArtLayer::Line);
        layer->artMode[int(ArtLayer::Line)] = ArtMode::Vector;
        const auto name = doc.createDrawing(layer->uid, 0);
        doc.exposeDrawing(layer->uid, 0, 20, name);
    }
    static QVector<VectorStroke> &strokes(Document &d)
    {
        return d.currentDrawing()->layer(ArtLayer::Line).strokes;
    }
    static CommandInfo command(const QString &id)
    {
        for (const auto &cmd : CommandRegistry::commands())
            if (cmd.id == id)
                return cmd;
        return { };
    }
    static ToolEvent eventAt(double x, double y)
    {
        ToolEvent e;
        e.stagePos = e.viewPos = QPointF(x, y);
        return e;
    }
private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void connectNearestEnds()
    {
        auto a = line(20, 0), b = line(40, 20);
        const auto id = a.uid;
        QVERIFY(geom::connectLines(a, b));
        QCOMPARE(a.points.size(), 5);
        QCOMPARE(a.points.first().pos, QPointF(0, 0));
        QCOMPARE(a.points.last().pos, QPointF(40, 0));
        QCOMPARE(a.uid, id);
        b.closed = true;
        QVERIFY(!geom::connectLines(a, b));
    }
    void partialRedraw()
    {
        auto s = line(0, 100);
        const QVector<StrokePoint> trace { { { 80, 0 }, 1 }, { { 50, 15 }, .3f },
            { { 20, 0 }, 1 } };
        QVERIFY(geom::redrawLine(s, trace, false));
        QCOMPARE(s.points.size(), 5);
        QCOMPARE(s.points[0].pos, QPointF(0, 0));
        QCOMPARE(s.points[2].pos, QPointF(50, 15));
        QCOMPARE(s.points.last().pos, QPointF(100, 0));
        s = line(0, 100);
        s.points.first().pressure = .1f; // Ignored by a constant-width source pen
        QVERIFY(geom::redrawLine(s, trace, true));
        QCOMPARE(s.points[2].pos, QPointF(50, 0));
        QCOMPARE(s.points[2].pressure, .3f);
        QCOMPARE(s.minWidth, 0.f);
        QCOMPARE(s.points.first().pressure, 1.f);
        QVERIFY(!geom::redrawLine(s, { { { 20, 0 } }, { { 20, 5 } } }, false));
    }
    void redrawTool()
    {
        Document d;
        setup(d);
        strokes(d).append(line(0, 100));
        ToolManager tools(&d, nullptr);
        tools.setCurrentTool("redraw");
        auto *t = tools.currentTool();
        QVERIFY(t && t->id() == "redraw");
        const auto index = d.undoStack()->index();
        auto paint = [&] {
            t->press(eventAt(10, 0));
            t->move(eventAt(50, 12));
            t->release(eventAt(90, 0));
        };
        paint();
        QCOMPARE(strokes(d).first().points[2].pos, QPointF(50, 12));
        QCOMPARE(d.undoStack()->index(), index + 1);
        d.undoStack()->undo();
        QCOMPARE(strokes(d).first().points.size(), 3);
        d.currentLayer()->locked = true;
        paint();
        QCOMPARE(d.undoStack()->index(), index);
    }
    void fitting()
    {
        auto result
            = geom::smartShape({ { { 0, 0 } }, { { 25, 1 } }, { { 70, -1 } }, { { 100, 0 } } });
        QCOMPARE(result.size(), 2);
        result = geom::smartShape(
            { { { 0, 0 } }, { { 25, 14 } }, { { 50, 20 } }, { { 75, 15 } }, { { 100, 0 } } });
        QVERIFY(result.size() > 5);
        QVERIFY(result.at(result.size() / 2).pos.y() > 15);
        auto ellipse = geom::ellipsePoints({ -40, -18, 80, 36 }, 50);
        ellipse.append(ellipse.first());
        result = geom::smartShape(ellipse);
        QCOMPARE(result.size(), 65);
        QCOMPARE(result.first().pos, result.last().pos);
        QVERIFY(geom::smartShape(
            { { { 0, 0 } }, { { 60, 60 } }, { { 0, 60 } }, { { 60, 0 } }, { { 10, 0 } } })
                .isEmpty());
    }
    void holdPencil()
    {
        Document d;
        setup(d);
        PencilTool tool;
        tool.setContext(&d, nullptr, nullptr);
        tool.settings().smartShape = true;
        tool.settings().lineBuilding = false;
        tool.settings().stabilizerMode = 0;
        auto points = geom::ellipsePoints({ -40, -20, 80, 40 }, 60);
        tool.press(eventAt(40, 0));
        for (const auto &pt : points)
            tool.move(eventAt(pt.pos.x(), pt.pos.y()));
        tool.move(eventAt(40, 0));
        QTest::qWait(360);
        tool.move(eventAt(40.1, 0));
        QTest::qWait(320);
        tool.release(eventAt(40, 0));
        QCOMPARE(strokes(d).size(), 1);
        QVERIFY(strokes(d).first().closed);
        d.undoStack()->undo();
        QVERIFY(strokes(d).isEmpty());
    }
    void selectionCommands()
    {
        Document d;
        setup(d);
        strokes(d) = { line(0, 20), line(20, 40) };
        ToolManager tools(&d, nullptr);
        tools.setCurrentTool("select");
        auto *select = qobject_cast<SelectTool *>(tools.currentTool());
        QVERIFY(select);
        select->selectAll();
        AppContext c;
        c.doc = &d;
        c.tools = &tools;
        auto connect = command("drawing.connectLines");
        QVERIFY(connect.run && connect.enabled(c));
        connect.run(c);
        QCOMPARE(strokes(d).size(), 1);
        QCOMPARE(strokes(d).first().points.size(), 5);
        auto simplify = command("drawing.simplifyLines");
        QVERIFY(simplify.run && simplify.enabled(c));
        QTimer::singleShot(0, [] {
            auto *dlg = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
            if (dlg)
                dlg->accept();
        });
        simplify.run(c);
        QCOMPARE(strokes(d).first().points.size(), 2);
        auto style = command("drawing.restyleLines");
        QVERIFY(style.run && style.enabled(c));
        QTimer::singleShot(0, [] {
            auto *dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dlg)
                return;
            for (auto *box : dlg->findChildren<QCheckBox *>())
                box->setChecked(true);
            dlg->findChild<QDoubleSpinBox *>()->setValue(13);
            dlg->accept();
        });
        style.run(c);
        QCOMPARE(strokes(d).first().width, 13.f);
        QCOMPARE(strokes(d).first().color, d.currentColor());
        d.undoStack()->undo();
        QCOMPARE(strokes(d).first().width, 4.f);
        d.undoStack()->undo();
        d.undoStack()->undo();
        QCOMPARE(strokes(d).size(), 2);
        d.currentLayer()->locked = true;
        QVERIFY(!style.enabled(c));
    }
    void dashesAndWidth()
    {
        auto s = line(0, 100);
        s.modifiers = { 0, 0, 2, 2, 10, 10 };
        const auto path = geom::modifiedOutline(s, 0);
        QVERIFY(path.contains({ 5, 3 }));
        QVERIFY(!path.contains({ 15, 0 }));
        QVERIFY(path.contains({ 25, 0 }));
        QCOMPARE(s.width, 4.f);
        s.modifiers = { 4, 0, 1, 1, 0, 0 };
        QVERIFY(geom::modifiedOutline(s, 0).boundingRect().right() < 30);
        QVERIFY(geom::modifiedOutline(s, 3).boundingRect().right() > 99);
    }
    void animatedExposureAndFile()
    {
        Document d;
        setup(d);
        auto s = line(-60, 60);
        s.color = d.currentColor();
        s.modifiers = { 3, 4, 2, 1.2, 0, 0 };
        strokes(d).append(s);
        auto *layer = d.currentLayer();
        layer->exposure[4].clear();
        LayerRunCache cache;
        const auto leaves = cache.leaves(d);
        QCOMPARE(leaves.size(), 1);
        QVERIFY(!leaves.front().cacheable);
        auto render = [&](int f) { return Renderer::renderFrame(d.scene(), f, 1, true); };
        const auto first = render(0);
        QVERIFY(first != render(1));
        QCOMPARE(render(2), render(3));
        QVERIFY(render(3) != render(4));
        QCOMPARE(render(5), first);
        QVERIFY(render(7) != render(9));
        QCOMPARE(render(7), render(2));
        QTemporaryDir dir;
        const auto path = dir.filePath("vector.wpro");
        QString error;
        QVERIFY2(io::saveScene(d.scene(), path, &error), qPrintable(error));
        auto copy = io::loadScene(path, &error);
        QVERIFY2(copy, qPrintable(error));
        QCOMPARE(Renderer::renderFrame(*copy, 7, 1, true), render(7));
        QCOMPARE(strokes(d).first().points[0].pos, QPointF(-60, 0));
    }
};
QTEST_MAIN(TestVectorLines)
#include "tst_vector_lines.moc"
