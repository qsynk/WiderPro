// A stroke keeps only what it painted for undo. Whatever the brush, undo, redo
// and cancel must give back exactly the pictures there were, pixel for pixel.

#include "agent/Journal.h"
#include "canvas/CanvasView.h"
#include "core/BrushLibrary.h"
#include "core/Document.h"
#include "core/Guide.h"
#include "core/Selection.h"
#include "tools/BrushTool.h"
#include "tools/ToolManager.h"
#include "tools/drawing/EraserTool.h"
#include "tools/drawing/PencilTool.h"

#include <QPainter>
#include <QRandomGenerator>
#include <QTest>
#include <QUndoStack>

#include <cmath>
#include <memory>

using namespace wp;

namespace {

struct Stage {
    Document doc;
    std::unique_ptr<CanvasView> canvas;
    std::unique_ptr<ToolManager> tools;

    explicit Stage(bool painted = true)
    {
        doc.setSceneSettings(1000, 700, 24, 4, Qt::white);
        doc.setCurrentArtLayer(ArtLayer::Line);
        canvas = std::make_unique<CanvasView>(&doc);
        tools = std::make_unique<ToolManager>(&doc, canvas.get());
        canvas->setToolManager(tools.get());
        canvas->resize(800, 600);
        if (!painted)
            return;
        // Something to paint over: blots of every kind of alpha.
        const QString name = doc.createDrawing(doc.currentLayerUid(), 0);
        doc.exposeDrawing(doc.currentLayerUid(), 0, 1, name);
        BitmapCanvas &b = bitmap();
        b.ensureCovers(QRectF(-500, -350, 1000, 700));
        QPainter p(&b.image);
        QRandomGenerator random(7);
        p.setPen(Qt::NoPen);
        for (int i = 0; i < 400; ++i) {
            p.setBrush(QColor(random.bounded(256), random.bounded(256), random.bounded(256), random.bounded(256)));
            p.drawEllipse(QPointF(random.bounded(b.image.width()), random.bounded(b.image.height())),
                random.bounded(5, 60), random.bounded(5, 60));
        }
    }

    BitmapCanvas &bitmap() { return doc.scene().findLayer(doc.currentLayerUid())->drawingAt(0)->layer(ArtLayer::Line).bitmap; }

    // A copy that shares nothing with the drawing.
    BitmapCanvas taken()
    {
        BitmapCanvas out = bitmap();
        out.image = out.image.copy();
        return out;
    }

    void stroke(Tool *tool, QPointF from, QPointF to, bool lift = true)
    {
        ToolEvent e;
        e.stagePos = from;
        e.pressure = 0.5f;
        e.timestampMs = 10;
        tool->press(e);
        for (int i = 1; i <= 25; ++i) {
            e.stagePos = from + (to - from) * i / 25.0 + QPointF(0, 30 * std::sin(i * 0.4));
            e.pressure = float(0.3 + 0.7 * std::abs(std::sin(i * 0.3)));
            e.timestampMs += 4;
            tool->move(e);
        }
        if (lift)
            tool->release(e);
    }
};

bool same(const BitmapCanvas &a, const BitmapCanvas &b)
{
    return a.origin == b.origin && a.scale == b.scale && a.image == b.image;
}

#define SAME(a, b) QVERIFY2(same(a, b), "the picture is not the one it was")

} // namespace

class TestPenUndo : public QObject {
    Q_OBJECT

private:
    // Two strokes, one going off the picture, undone and redone, then a
    // cancelled one.
    void check(Stage &stage, Tool *tool)
    {
        const BitmapCanvas start = stage.taken();
        stage.stroke(tool, { -200, -100 }, { 150, 60 });
        const BitmapCanvas first = stage.taken();
        QVERIFY(!same(start, first));
        stage.stroke(tool, { 100, -200 }, { -120, 180 });
        const BitmapCanvas second = stage.taken();
        stage.stroke(tool, { 300, 200 }, { 900, 600 }); // The canvas grows
        const BitmapCanvas grown = stage.taken();
        QUndoStack &undo = *stage.doc.undoStack();
        const int steps = undo.index();
        undo.undo();
        SAME(stage.bitmap(), second);
        undo.undo();
        SAME(stage.bitmap(), first);
        // A stroke after an undo, and one that is cancelled.
        stage.stroke(tool, { -300, 100 }, { 0, -150 });
        undo.undo();
        SAME(stage.bitmap(), first);
        stage.stroke(tool, { -100, 0 }, { 250, 30 }, false);
        tool->cancel();
        SAME(stage.bitmap(), first);
        stage.stroke(tool, { -100, 0 }, { 900, -500 }, false); // Growing, then cancelled
        tool->cancel();
        SAME(stage.bitmap(), first);
        stage.stroke(tool, { -50, -50 }, { 80, 90 });
        undo.undo();
        SAME(stage.bitmap(), first);
        undo.undo();
        SAME(stage.bitmap(), start);
        undo.redo();
        SAME(stage.bitmap(), first);
        QVERIFY(undo.index() < steps);
        Q_UNUSED(grown);
    }

private slots:
    void brushes_data()
    {
        QTest::addColumn<QString>("id");
        BrushLibrary *lib = BrushLibrary::instance();
        for (const char *group : { brushgroup::Pen, brushgroup::Pencil, brushgroup::Ink, brushgroup::Paint,
                 brushgroup::Airbrush, brushgroup::Blend, brushgroup::Decoration })
            for (const BrushPreset *p : lib->presets(QString::fromLatin1(group)))
                if (p->builtin)
                    QTest::addRow("%s", qPrintable(p->id)) << p->id;
    }
    void brushes()
    {
        QFETCH(QString, id);
        Stage stage;
        BrushLibrary::instance()->setCurrentPresetId(QStringLiteral("brush"), id);
        stage.tools->setCurrentTool(QStringLiteral("brush"));
        auto *tool = qobject_cast<BrushTool *>(stage.tools->currentTool());
        tool->settings() = BrushTool::Settings();
        check(stage, tool);
    }

    void pencilAndEraser_data()
    {
        QTest::addColumn<QString>("id");
        QTest::addRow("pencil") << QStringLiteral("pencil");
        QTest::addRow("eraser") << QStringLiteral("eraser");
    }
    void pencilAndEraser()
    {
        QFETCH(QString, id);
        Stage stage;
        stage.tools->setCurrentTool(id);
        if (auto *pencil = qobject_cast<PencilTool *>(stage.tools->currentTool()))
            pencil->settings() = PencilTool::Settings();
        if (auto *eraser = qobject_cast<EraserTool *>(stage.tools->currentTool()))
            eraser->settings() = EraserTool::Settings();
        check(stage, stage.tools->currentTool());
    }

    // The first stroke of an empty cell, with the drawing it makes.
    void emptyCell()
    {
        Stage stage(false);
        stage.tools->setCurrentTool(QStringLiteral("pencil"));
        stage.stroke(stage.tools->currentTool(), { -100, 0 }, { 100, 50 });
        const BitmapCanvas first = stage.taken();
        stage.stroke(stage.tools->currentTool(), { -100, 90 }, { 100, -50 });
        const BitmapCanvas second = stage.taken();
        stage.doc.undoStack()->undo();
        SAME(stage.bitmap(), first);
        stage.doc.undoStack()->undo();
        stage.doc.undoStack()->redo();
        SAME(stage.bitmap(), first);
        stage.doc.undoStack()->redo();
        SAME(stage.bitmap(), second);
    }

    // A recording sees every stroke, undo and cancelled stroke as they were.
    void recorded()
    {
        Stage stage;
        QVector<agent::Step> log;
        agent::Journal journal({ &stage.doc }, [&](const agent::Step &step) {
            log.push_back(step);
            return true;
        });
        stage.tools->setCurrentTool(QStringLiteral("pencil"));
        auto *pencil = qobject_cast<PencilTool *>(stage.tools->currentTool());
        pencil->settings() = PencilTool::Settings();
        const auto replayed = [&](const char *after) {
            agent::Replay replay;
            for (const agent::Step &step : std::as_const(log))
                if (!replay.apply(step))
                    return false;
            const auto scene = replay.scene(0);
            const BitmapCanvas &b
                = scene->findLayer(stage.doc.currentLayerUid())->drawingAt(0)->art[int(ArtLayer::Line)].bitmap;
            if (!same(b, stage.bitmap()))
                qWarning("the recording differs %s", after);
            return same(b, stage.bitmap());
        };
        const auto draw = [&](QPointF from, QPointF to, bool keep) {
            ToolEvent e;
            e.stagePos = from;
            agent::Journal::dispatch(pencil, &Tool::press, e);
            e.stagePos = to;
            agent::Journal::dispatch(pencil, &Tool::move, e);
            if (keep)
                agent::Journal::dispatch(pencil, &Tool::release, e);
            else
                pencil->cancel();
        };
        draw({ -200, 0 }, { 100, 50 }, true);
        QVERIFY(replayed("after a stroke"));
        draw({ -100, -90 }, { 50, 120 }, false);
        draw({ -100, 90 }, { 100, -50 }, true);
        QVERIFY(replayed("after a cancelled stroke and another"));
        stage.doc.undoStack()->undo();
        journal.note(QStringLiteral("undo"));
        QVERIFY(replayed("after undo"));
    }

    // Filled shapes, a selection, locked transparency: painted beyond the dabs
    // or taken back after them.
    void specialStrokes_data()
    {
        QTest::addColumn<QString>("what");
        for (const char *what : { "fill", "selection", "lock", "straight", "symmetry" })
            QTest::addRow("%s", what) << QString::fromLatin1(what);
    }
    void specialStrokes()
    {
        QFETCH(QString, what);
        Stage stage;
        const bool straight = what == QLatin1String("straight");
        stage.tools->setCurrentTool(straight ? QStringLiteral("pencil") : QStringLiteral("brush"));
        BrushTool::Settings settings;
        settings.fillEnclosed = what == QLatin1String("fill");
        if (auto *brush = qobject_cast<BrushTool *>(stage.tools->currentTool()))
            brush->settings() = settings;
        if (what == QLatin1String("selection")) {
            QPainterPath area;
            area.addEllipse(QPointF(0, 0), 120, 90);
            stage.doc.setSelection(SelectionMask::fromPath(area), QStringLiteral("Select"));
        }
        if (what == QLatin1String("symmetry")) {
            Guide guide = Guide::create(Guide::Type::SymmetryRotation);
            stage.doc.scene().guides.push_back(guide);
        }
        if (what == QLatin1String("lock"))
            stage.doc.scene().findLayer(stage.doc.currentLayerUid())->lockAlpha = true;
        const BitmapCanvas start = stage.taken();
        Tool *tool = stage.tools->currentTool();
        ToolEvent e;
        e.stagePos = { -200, -50 };
        tool->press(e);
        for (const QPointF &at : { QPointF(-50, -180), QPointF(180, -20), QPointF(40, 160) }) {
            e.stagePos = at;
            e.modifiers = straight ? Qt::ShiftModifier : Qt::NoModifier;
            tool->move(e);
        }
        tool->release(e);
        const BitmapCanvas after = stage.taken();
        QVERIFY(!same(start, after));
        stage.doc.undoStack()->undo();
        SAME(stage.bitmap(), start);
        stage.doc.undoStack()->redo();
        SAME(stage.bitmap(), after);
    }
};

QTEST_MAIN(TestPenUndo)
#include "tst_pen_undo.moc"
