#include "TestSupport.h"
#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "tools/ToolManager.h"
#include "tools/drawing/EraserTool.h"
#include "tools/drawing/PencilTool.h"
#include "tools/drawing/PresetBar.h"
#include "tools/drawing/StrokeTool.h"

#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

using namespace wp;

namespace {

ToolEvent ev(double x, double y, float pressure = 1.0f, Qt::KeyboardModifiers mods = {})
{
    ToolEvent e;
    e.stagePos = QPointF(x, y);
    e.viewPos = e.stagePos;
    e.pressure = pressure;
    e.rawPressure = pressure;
    e.modifiers = mods;
    return e;
}

void drag(Tool &t, const QVector<QPointF> &pts, float pressure = 1.0f,
    Qt::KeyboardModifiers mods = {})
{
    t.press(ev(pts.first().x(), pts.first().y(), pressure, mods));
    for (int i = 1; i < pts.size(); ++i)
        t.move(ev(pts[i].x(), pts[i].y(), pressure, mods));
    t.release(ev(pts.last().x(), pts.last().y(), pressure, mods));
}

} // namespace

class TestDrawingTools : public QObject {
    Q_OBJECT

private:
    ArtContent &art(Document &doc)
    {
        Drawing *d = doc.currentLayer()->drawingAt(doc.currentFrame());
        Q_ASSERT(d);
        return d->layer(doc.currentArtLayer());
    }
    bool hasDrawing(Document &doc)
    {
        return doc.currentLayer()->drawingAt(doc.currentFrame()) != nullptr;
    }
    template <class T> T *makeTool(Document &doc)
    {
        auto *t = new T;
        t->setContext(&doc, nullptr, nullptr);
        t->setParent(&doc);
        return t;
    }

private slots:
    void initTestCase()
    {
        m_dir = new QTemporaryDir;
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_dir->path());
    }
    void cleanupTestCase() { delete m_dir; }

    void pencilCreatesStrokeWithPressure()
    {
        Document doc;
        wptest::useVectorArt(doc);
        auto *pencil = makeTool<PencilTool>(doc);
        pencil->settings().stabilizerMode = 0;
        pencil->settings().smoothing = 0;
        pencil->settings().size = 6;
        pencil->settings().minSizeRatio = 0.25;
        pencil->settings().cap = 2;
        pencil->settings().join = 2;
        pencil->press(ev(0, 0, 0.2f));
        pencil->move(ev(30, 5, 0.6f));
        pencil->move(ev(60, 0, 1.0f));
        pencil->release(ev(60, 0, 1.0f));
        QVERIFY(hasDrawing(doc));
        QCOMPARE(art(doc).strokes.size(), 1);
        const VectorStroke &s = art(doc).strokes.first();
        QCOMPARE(s.type, StrokeType::Pencil);
        QCOMPARE(s.width, 6.0f);
        QCOMPARE(s.minWidth, 1.5f);
        QCOMPARE(s.cap, Qt::SquareCap);
        QCOMPARE(s.join, Qt::BevelJoin);
        QVERIFY(s.points.size() >= 2);
        QVERIFY(s.points.first().pressure < s.points.last().pressure);
        QCOMPARE(s.color, doc.currentColor());

        doc.undoStack()->undo();
        QVERIFY(!hasDrawing(doc) || art(doc).strokes.isEmpty());
        doc.undoStack()->redo();
        QCOMPARE(art(doc).strokes.size(), 1);
    }

    void pencilShiftStraightLine()
    {
        Document doc;
        wptest::useVectorArt(doc);
        auto *pencil = makeTool<PencilTool>(doc);
        pencil->press(ev(0, 0));
        pencil->move(ev(10, 20));
        pencil->move(ev(40, 40, 1.0f, Qt::ShiftModifier));
        pencil->release(ev(40, 40, 1.0f, Qt::ShiftModifier));
        QCOMPARE(art(doc).strokes.size(), 1);
        const VectorStroke &s = art(doc).strokes.first();
        QCOMPARE(s.points.size(), 2);
        QCOMPARE(s.points.last().pos, QPointF(40, 40));
    }

    void pencilLineBuilding()
    {
        Document doc;
        wptest::useVectorArt(doc);
        auto *pencil = makeTool<PencilTool>(doc);
        pencil->settings().stabilizerMode = 0;
        pencil->settings().smoothing = 0;
        pencil->settings().lineBuilding = true;
        drag(*pencil, { { 0, 0 }, { 50, 0 } });
        drag(*pencil, { { 51, 1 }, { 100, 0 } });
        QCOMPARE(art(doc).strokes.size(), 1);
        QCOMPARE(art(doc).strokes.first().points.last().pos, QPointF(100, 0));
        doc.undoStack()->undo();
        QCOMPARE(art(doc).strokes.size(), 1);
        QCOMPARE(art(doc).strokes.first().points.last().pos, QPointF(50, 0));
        doc.undoStack()->redo();
        QCOMPARE(art(doc).strokes.size(), 1);

        // Far away: separate stroke. Disabled: always separate.
        drag(*pencil, { { 0, 100 }, { 20, 100 } });
        QCOMPARE(art(doc).strokes.size(), 2);
        pencil->settings().lineBuilding = false;
        drag(*pencil, { { 21, 100 }, { 40, 100 } });
        QCOMPARE(art(doc).strokes.size(), 3);
    }

    void pencilOnBitmap()
    {
        Document doc;
        wptest::useVectorArt(doc);
        doc.currentLayer()->artMode[size_t(int(doc.currentArtLayer()))] = ArtMode::Bitmap;
        auto *pencil = makeTool<PencilTool>(doc);
        pencil->settings().stabilizerMode = 0;
        pencil->settings().size = 4;
        drag(*pencil, { { -20, 0 }, { 20, 0 } });
        BitmapCanvas &bm = art(doc).bitmap;
        QVERIFY(!bm.isNull());
        const QPoint px = bm.toPixel(QPointF(0, 0)).toPoint();
        QVERIFY(qAlpha(bm.image().pixel(px)) > 200);
        QVERIFY(art(doc).strokes.isEmpty());
        doc.undoStack()->undo();
        QVERIFY(!hasDrawing(doc) || art(doc).bitmap.isNull()
            || qAlpha(art(doc).bitmap.image().pixel(px)) == 0);
    }

    void eraserSplitsStroke()
    {
        Document doc;
        wptest::useVectorArt(doc);
        auto *pencil = makeTool<PencilTool>(doc);
        pencil->settings().stabilizerMode = 0;
        pencil->settings().smoothing = 0;
        drag(*pencil, { { -50, 0 }, { 50, 0 } });
        QCOMPARE(art(doc).strokes.size(), 1);

        auto *eraser = makeTool<EraserTool>(doc);
        eraser->settings().size = 10;
        eraser->settings().pressureSize = false;
        drag(*eraser, { { 0, 0 }, { 1, 0 } });
        QCOMPARE(art(doc).strokes.size(), 2);
        for (const VectorStroke &s : art(doc).strokes)
            QVERIFY(s.points.size() >= 2);

        doc.undoStack()->undo();
        QCOMPARE(art(doc).strokes.size(), 1);
        doc.undoStack()->redo();
        QCOMPARE(art(doc).strokes.size(), 2);
    }

    void eraserRemovesFillsAndRespectsProtection()
    {
        Document doc;
        wptest::useVectorArt(doc);
        auto *pencil = makeTool<PencilTool>(doc);
        pencil->settings().stabilizerMode = 0;
        pencil->settings().smoothing = 0;
        const ColorId color = doc.currentColor();
        doc.modifyPalettes(QStringLiteral("protect"), [color](PaletteList &pl) {
            for (Palette &p : pl.palettes)
                if (Swatch *s = p.find(color))
                    s->isProtected = true;
        });
        drag(*pencil, { { -50, 0 }, { 50, 0 } });
        FillRegion f;
        f.uid = newUid();
        f.color = color;
        f.path.addRect(QRectF(-20, -20, 40, 40));
        art(doc).fills.push_back(f);

        auto *eraser = makeTool<EraserTool>(doc);
        eraser->settings().size = 30;
        eraser->settings().pressureSize = false;
        drag(*eraser, { { 0, 0 }, { 2, 0 } });
        QCOMPARE(art(doc).strokes.size(), 1); // Protected: untouched
        QCOMPARE(art(doc).fills.size(), 1);
        QCOMPARE(art(doc).fills.first().path.boundingRect(), QRectF(-20, -20, 40, 40));

        // Unprotect: stroke is cut and the fill loses area.
        doc.modifyPalettes(QStringLiteral("unprotect"), [color](PaletteList &pl) {
            for (Palette &p : pl.palettes)
                if (Swatch *s = p.find(color))
                    s->isProtected = false;
        });
        drag(*eraser, { { 0, 0 }, { 2, 0 } });
        QCOMPARE(art(doc).strokes.size(), 2);
        QVERIFY(!art(doc).fills.first().path.contains(QPointF(0, 0)));
        QVERIFY(art(doc).fills.first().path.contains(QPointF(-19, -19)));
        doc.undoStack()->undo();
        QCOMPARE(art(doc).strokes.size(), 1);
        QVERIFY(art(doc).fills.first().path.contains(QPointF(0, 0)));
    }

    void eraserNoDrawingDoesNothing()
    {
        Document doc;
        wptest::useVectorArt(doc);
        auto *eraser = makeTool<EraserTool>(doc);
        const int undoCount = doc.undoStack()->count();
        drag(*eraser, { { 0, 0 }, { 5, 5 } });
        QCOMPARE(doc.undoStack()->count(), undoCount);
        QVERIFY(!hasDrawing(doc));
    }

    void eraserBitmap()
    {
        Document doc;
        wptest::useVectorArt(doc);
        doc.currentLayer()->artMode[size_t(int(doc.currentArtLayer()))] = ArtMode::Bitmap;
        auto *pencil = makeTool<PencilTool>(doc);
        pencil->settings().stabilizerMode = 0;
        pencil->settings().size = 10;
        drag(*pencil, { { -30, 0 }, { 30, 0 } });
        BitmapCanvas &bm = art(doc).bitmap;
        const QPoint centre = bm.toPixel(QPointF(0, 0)).toPoint();
        const QPoint outside = bm.toPixel(QPointF(25, 0)).toPoint();
        QVERIFY(qAlpha(bm.image().pixel(centre)) > 200);

        auto *eraser = makeTool<EraserTool>(doc);
        eraser->settings().size = 12;
        eraser->settings().hardness = 1.0;
        eraser->settings().pressureSize = false;
        drag(*eraser, { { -4, 0 }, { 4, 0 } });
        QCOMPARE(qAlpha(art(doc).bitmap.image().pixel(centre)), 0);
        QVERIFY(qAlpha(art(doc).bitmap.image().pixel(outside)) > 200);
        doc.undoStack()->undo();
        QVERIFY(qAlpha(art(doc).bitmap.image().pixel(centre)) > 200);
        doc.undoStack()->redo();
        QCOMPARE(qAlpha(art(doc).bitmap.image().pixel(centre)), 0);
    }

    void strokeToolInvisible()
    {
        Document doc;
        wptest::useVectorArt(doc);
        auto *tool = makeTool<StrokeTool>(doc);
        drag(*tool, { { 0, 0 }, { 20, 10 }, { 40, 0 }, { 60, 10 } });
        QCOMPARE(art(doc).strokes.size(), 1);
        const VectorStroke &s = art(doc).strokes.first();
        QCOMPARE(s.type, StrokeType::Invisible);
        QCOMPARE(s.width, 0.0f);

        // Straight mode + connect line ends: start snaps to the existing end (60,10).
        tool->settings().mode = 1;
        drag(*tool, { { 63, 12 }, { 100, 50 } });
        QCOMPARE(art(doc).strokes.size(), 2);
        QCOMPARE(art(doc).strokes.last().points.size(), 2);
        QCOMPARE(art(doc).strokes.last().points.first().pos, QPointF(60, 10));

        // A click without a drag does nothing.
        const int count = doc.undoStack()->count();
        tool->press(ev(300, 300));
        tool->release(ev(300, 300));
        QCOMPARE(art(doc).strokes.size(), 2);
        QCOMPARE(doc.undoStack()->count(), count);

        doc.undoStack()->undo();
        QCOMPARE(art(doc).strokes.size(), 1);
        doc.undoStack()->redo();
        QCOMPARE(art(doc).strokes.size(), 2);
    }

    void lockedLayerIsRespected()
    {
        Document doc;
        wptest::useVectorArt(doc);
        doc.modifyLayer(doc.currentLayerUid(), QStringLiteral("lock"),
            [](Layer &l) { l.locked = true; });
        auto *pencil = makeTool<PencilTool>(doc);
        drag(*pencil, { { 0, 0 }, { 10, 10 } });
        QVERIFY(!hasDrawing(doc));
        auto *stroke = makeTool<StrokeTool>(doc);
        drag(*stroke, { { 0, 0 }, { 10, 10 } });
        QVERIFY(!hasDrawing(doc));
    }

    void presets()
    {
        auto current = []() {
            QVariantMap m;
            m[QStringLiteral("size")] = 7.0;
            return m;
        };
        PresetBar bar(QStringLiteral("pencil-test"), current,
            { { QStringLiteral("Built"), { { QStringLiteral("size"), 1.0 } } } });
        QCOMPARE(bar.presetNames(), QStringList { QStringLiteral("Built") });
        QVariantMap chosen;
        connect(&bar, &PresetBar::presetChosen, this, [&](const QVariantMap &m) { chosen = m; });
        bar.selectPreset(QStringLiteral("Built"));
        QCOMPARE(chosen.value(QStringLiteral("size")).toDouble(), 1.0);
        QVERIFY(!bar.deleteCurrent()); // Built-ins are read-only
        QVERIFY(bar.saveCurrentAs(QStringLiteral("Mine/1")));
        QCOMPARE(bar.currentName(), QStringLiteral("Mine-1"));
        QCOMPARE(PresetBar::userPreset(QStringLiteral("pencil-test"), QStringLiteral("Mine-1"))
                     .value(QStringLiteral("size"))
                     .toDouble(),
            7.0);
        QVERIFY(bar.renameCurrent(QStringLiteral("Renamed")));
        QCOMPARE(PresetBar::userPresetNames(QStringLiteral("pencil-test")),
            QStringList { QStringLiteral("Renamed") });
        QVERIFY(bar.deleteCurrent());
        QVERIFY(PresetBar::userPresetNames(QStringLiteral("pencil-test")).isEmpty());
    }

    void pencilVariantRoundTrip()
    {
        PencilTool a, b;
        a.settings().size = 9;
        a.settings().cap = 2;
        a.settings().lineBuilding = false;
        b.fromVariant(a.toVariant());
        QCOMPARE(b.settings().size, 9.0);
        QCOMPARE(b.settings().cap, 2);
        QVERIFY(!b.settings().lineBuilding);
    }

    void sizeCommands()
    {
        Document doc;
        wptest::useVectorArt(doc);
        ToolManager tm(&doc, nullptr);
        auto *pencil = qobject_cast<PencilTool *>(tm.tool(QStringLiteral("pencil")));
        auto *eraser = qobject_cast<EraserTool *>(tm.tool(QStringLiteral("eraser")));
        QVERIFY(pencil && eraser);
        AppContext ctx;
        ctx.doc = &doc;
        ctx.tools = &tm;
        std::function<void(const AppContext &)> up, down;
        for (const CommandInfo &c : CommandRegistry::commands()) {
            if (c.id == QLatin1String("tools.sizeUp"))
                up = c.run;
            if (c.id == QLatin1String("tools.sizeDown"))
                down = c.run;
        }
        QVERIFY(up && down);
        tm.setCurrentTool(pencil);
        const double before = pencil->settings().size;
        up(ctx);
        QVERIFY(pencil->settings().size > before);
        down(ctx);
        down(ctx);
        QVERIFY(pencil->settings().size < before);
        tm.setCurrentTool(eraser);
        const double e0 = eraser->settings().size;
        up(ctx);
        QVERIFY(eraser->settings().size > e0);
    }

private:
    QTemporaryDir *m_dir = nullptr;
};

QTEST_MAIN(TestDrawingTools)
#include "tst_drawing_tools.moc"
