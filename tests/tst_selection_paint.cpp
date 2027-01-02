#include "app/CommandRegistry.h"
#include "geom/Deform.h"
#include "tools/ToolManager.h"
#include "tools/select/SelectionPaint.h"

#include <QKeyEvent>
#include <QLineF>
#include <QStandardPaths>
#include <QTest>
#include <QUndoStack>

#include <algorithm>
#include <memory>

using namespace wp;
using namespace wp::selops;

class SelectionPaintTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    static BitmapCanvas ramp()
    {
        QImage img(80, 80, QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < 80; ++y)
            for (int x = 0; x < 80; ++x)
                img.setPixel(x, y, qRgb(x * 3, y * 3, 0));
        return { img, { -40, -40 }, 1 };
    }
    void liquifyModes()
    {
        using Mode = geom::LiquifyMode;
        auto original = ramp();
        auto push = original, pinch = original, expand = original, twirl = original,
             reverse = original;
        QVERIFY(geom::liquifyDab(push, { .5, .5 }, { 5, 0 }, 25, 1, Mode::Push));
        QCOMPARE(push.image().pixel(40, 40), original.image().pixel(35, 40));
        QVERIFY(geom::liquifyDab(pinch, { .5, .5 }, { }, 25, 1, Mode::Pinch));
        QVERIFY(geom::liquifyDab(expand, { .5, .5 }, { }, 25, 1, Mode::Expand));
        QVERIFY(qRed(pinch.image().pixel(50, 40)) > 150);
        QVERIFY(qRed(expand.image().pixel(50, 40)) < 150);
        QVERIFY(geom::liquifyDab(twirl, { .5, .5 }, { }, 25, 1, Mode::Twirl));
        QVERIFY(geom::liquifyDab(reverse, { .5, .5 }, { }, 25, -1, Mode::Twirl));
        QVERIFY(qGreen(twirl.image().pixel(50, 40)) < 120);
        QVERIFY(qGreen(reverse.image().pixel(50, 40)) > 120);
        QCOMPARE(twirl.image().pixel(12, 12), original.image().pixel(12, 12));
        QVERIFY(!geom::liquifyDab(twirl, { .5, .5 }, { }, 5000, 1, Mode::Twirl));
    }
    void liquifyStroke()
    {
        Document doc;
        doc.createDrawing(doc.currentLayerUid(), 0);
        const auto original = ramp();
        auto art = [&]() -> BitmapCanvas & {
            return doc.currentDrawing()->layer(doc.currentArtLayer()).bitmap;
        };
        art() = original;
        ToolManager tools(&doc, nullptr);
        auto *t = tools.tool("liquify");
        QVERIFY(t);
        tools.setCurrentTool(t);
        t->setBrushSize(30);
        const auto index = doc.undoStack()->index();
        ToolEvent start, finish;
        start.stagePos = { -8, 0 };
        finish.stagePos = { 8, 0 };
        t->press(start);
        t->move(finish);
        QVERIFY(art().image() != original.image());
        t->cancel();
        QCOMPARE(art().image(), original.image());
        QCOMPARE(doc.undoStack()->index(), index);
        t->press(start);
        t->release(finish);
        QVERIFY(art().image() != original.image());
        QCOMPARE(doc.undoStack()->index(), index + 1);
        doc.undoStack()->undo();
        QCOMPARE(art().image(), original.image());
        doc.currentLayer()->locked = true;
        t->press(start);
        t->release(finish);
        QCOMPARE(art().image(), original.image());
    }
    void rigidPins()
    {
        const QVector<geom::Pin> pins { { { -10, 0 }, { 0, -10 } }, { { 10, 0 }, { 0, 10 } } };
        QCOMPARE(geom::puppetPoint({ -10, 0 }, pins), QPointF(0, -10));
        QCOMPARE(geom::puppetPoint({ 10, 0 }, pins), QPointF(0, 10));
        const auto p = geom::puppetPoint({ 3, 4 }, pins);
        QVERIFY(QLineF(p, QPointF(-4, 3)).length() < .00001);
        const auto grid = geom::puppetGrid({ -20, -20, 40, 40 }, pins);
        QVERIFY(grid.isValid());
        QVERIFY(QLineF(grid.map({ 3, 4 }), p).length() < .0001);
        QVERIFY(geom::puppetGrid({ -20, -20, 40, 40 }, { }).isIdentity());
        QCOMPARE(geom::puppetPoint({ 5, 3 }, { { { 1, 1 }, { 3, 5 } } }), QPointF(7, 7));
    }
    void puppetPose()
    {
        Document doc;
        doc.createDrawing(doc.currentLayerUid(), 0);
        const auto original = ramp();
        auto art = [&]() -> BitmapCanvas & {
            return doc.currentDrawing()->layer(doc.currentArtLayer()).bitmap;
        };
        art() = original;
        ToolManager tools(&doc, nullptr);
        auto *t = tools.tool("puppet-warp");
        QVERIFY(t);
        tools.setCurrentTool(t);
        const auto index = doc.undoStack()->index();
        auto pose = [&] {
            ToolEvent e;
            e.stagePos = { -20, 0 };
            t->press(e);
            t->release(e);
            e.stagePos = { 20, 0 };
            t->press(e);
            e.stagePos = { 20, 12 };
            t->release(e);
        };
        pose();
        QCOMPARE(art().image(), original.image());
        t->cancel();
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QVERIFY(!t->keyPress(&enter));
        QCOMPARE(doc.undoStack()->index(), index);
        pose();
        QVERIFY(t->wantsKey(&enter));
        QVERIFY(t->keyPress(&enter));
        QCOMPARE(doc.undoStack()->index(), index + 1);
        QVERIFY(art().image() != original.image());
        doc.undoStack()->undo();
        QCOMPARE(art().image(), original.image());
        QCOMPARE(art().origin, original.origin);
    }
    void penAndQuickMask()
    {
        Document doc;
        ToolManager tools(&doc, nullptr);
        auto *tool = tools.tool("selectionpen");
        QVERIFY(tool);
        tools.setCurrentTool("brush");
        auto *brush = tools.currentTool();
        QVERIFY(brush);
        AppContext context;
        context.doc = &doc;
        context.tools = &tools;
        const auto commands = CommandRegistry::commands();
        const auto cmd = std::find_if(commands.begin(), commands.end(),
            [](const auto &c) { return c.id == "selection.quickMask"; });
        QVERIFY(cmd != commands.end());
        cmd->run(context);
        QCOMPARE(tools.currentTool(), tool);
        QVERIFY(cmd->checked(context));
        tool->setBrushSize(8);
        ToolEvent e;
        e.stagePos = { -20, 5 };
        tool->press(e);
        e.stagePos = { 20, 5 };
        tool->release(e);
        QCOMPARE(doc.undoStack()->index(), 1);
        QVERIFY(doc.selection().valueAt({ 20, 5 }) > 200);
        QVERIFY(doc.selection().valueAt({ 0, 5 }) > 200);
        QVERIFY(!doc.currentDrawing());
        e.stagePos = { 0, 5 };
        e.modifiers = Qt::AltModifier;
        tool->press(e);
        tool->release(e);
        QCOMPARE(doc.selection().valueAt({ 0, 5 }), 0);
        doc.undoStack()->undo();
        QVERIFY(doc.selection().valueAt({ 0, 5 }) > 200);
        tool->press(e);
        tool->cancel();
        tool->release(e);
        QCOMPARE(doc.undoStack()->index(), 1);
        cmd->run(context);
        QCOMPARE(tools.currentTool(), brush);
        QVERIFY(!cmd->checked(context));
        QVERIFY(doc.hasSelection());
    }

    void disconnectedColours()
    {
        QImage src(9, 3, QImage::Format_ARGB32_Premultiplied);
        src.fill(Qt::transparent);
        src.setPixelColor(0, 1, Qt::red);
        src.setPixelColor(4, 1, QColor(251, 0, 0));
        src.setPixelColor(8, 1, Qt::red);
        const auto exact = colourGamut(src, { 0, 1 }, 0, { -4, -1 });
        QCOMPARE(exact.valueAt({ 4, 0 }), 255);
        QCOMPARE(exact.valueAt({ 0, 0 }), 0);
        QCOMPARE(exact.valueAt({ -1, 0 }), 0);
        QCOMPARE(colourGamut(src, { 0, 1 }, 4, { -4, -1 }).valueAt({ 0, 0 }), 255);
        QVERIFY(colourGamut(src, { -1, 5 }, 4, { }).isEmpty());
    }

    void gamutAcrossLayers()
    {
        Document doc;
        doc.setSceneSettings(100, 100, 24, 5, Qt::white);
        for (int x : { -15, 15 }) {
            auto l = std::make_unique<Layer>(LayerType::Drawing, "art");
            auto &d = l->drawings["1"];
            d.name = "1";
            QImage img(10, 10, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::red);
            d.layer(ArtLayer::Line).bitmap = { img, { double(x), 0 }, 1 };
            l->exposure.fill("1", 5);
            QVERIFY(doc.insertLayer(std::move(l), doc.rootLayer()->uid, 0, "Add"));
        }
        QVERIFY(selectGamut(doc, { -10, 5 }, Refer::AllVisible, 0, SelectionMask::Op::Replace));
        QCOMPARE(doc.selection().valueAt({ 20, 5 }), 255);
        QCOMPARE(doc.selection().valueAt({ -10, 5 }), 255);
        QCOMPARE(doc.selection().valueAt({ 0, 5 }), 0);
        doc.undoStack()->undo();
        QVERIFY(!doc.hasSelection());
    }

    void outlinePositions()
    {
        QPainterPath path;
        path.addRect(-10, -10, 20, 20);
        path.addRect(-3, -3, 6, 6);
        const auto mask = SelectionMask::fromPath(path);
        auto alpha = [](const BitmapCanvas &b, int x) {
            return qAlpha(b.image().pixel(b.toPixel({ double(x), 0 }).toPoint()));
        };
        const auto inside = selectionOutline(mask, 2, Alignment::Inside, Qt::red);
        const auto outside = selectionOutline(mask, 2, Alignment::Outside, Qt::red);
        const auto centre = selectionOutline(mask, 2, Alignment::Centre, Qt::red);
        QCOMPARE(alpha(inside, 8), 255);
        QCOMPARE(alpha(inside, 10), 0);
        QCOMPARE(alpha(inside, 2), 0);
        QCOMPARE(alpha(outside, 2), 255);
        QCOMPARE(alpha(outside, 9), 0);
        QCOMPARE(alpha(outside, 11), 255);
        QCOMPARE(alpha(centre, 9), 255);
        QCOMPARE(alpha(centre, 10), 255);
        QCOMPARE(alpha(centre, 11), 0);
        const auto inverse = selectionOutline(
            mask.invertedAll({ -20, -20, 40, 40 }), 2, Alignment::Inside, Qt::red);
        QCOMPARE(alpha(inverse, 11), 255);
        QCOMPARE(alpha(inverse, 9), 0);
        Document doc;
        doc.setSelection(mask, "Select");
        doc.setCurrentFrame(4);
        QVERIFY(addOutline(doc, 2, Alignment::Inside));
        QCOMPARE(doc.scene().drawingLayers().size(), 2);
        const auto *l = doc.scene().drawingLayers().front();
        QCOMPARE(l->exposure.at(4), "1");
        QVERIFY(l->exposure.at(5).isEmpty());
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().drawingLayers().size(), 1);
        QVERIFY(doc.hasSelection());
    }
};

QTEST_MAIN(SelectionPaintTest)
#include "tst_selection_paint.moc"
