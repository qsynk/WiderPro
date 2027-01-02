#include "agent/Wpl.h"
#include "canvas/CanvasView.h"
#include "comic/Panels.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "io/ProjectIO.h"
#include "render/Renderer.h"
#include "tools/comic/PanelTool.h"

#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

using namespace wp;
using namespace wp::comic;

namespace {

struct Bench {
    Document doc;
    CanvasView view { &doc };
    PanelTool tool;

    Bench()
    {
        doc.scene().backgroundColor = Qt::white;
        view.resize(1200, 900);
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
    void drag(const QPointF &from, const QPointF &to, Qt::KeyboardModifiers keys = {})
    {
        tool.press(at(from, keys));
        tool.move(at((from + to) / 2, keys));
        tool.move(at(to, keys));
        tool.release(at(to, keys));
    }
    QImage picture() { return Renderer::renderFrame(doc.scene(), 0); }
    // The colour of the picture at a place on the stage.
    QColor seen(const QImage &img, const QPointF &p)
    {
        return img.pixelColor((p + QPointF(doc.scene().width, doc.scene().height) / 2).toPoint());
    }
    // Paint everything of the current layer red, as a very careless painter would.
    void flood()
    {
        const Uid layer = doc.currentLayerUid();
        const Drawing *d = doc.layer(layer)->drawingAt(0);
        QVERIFY(d);
        Drawing made = *d;
        BitmapCanvas &bc = made.layer(ArtLayer::Line).bitmap;
        bc.setImage(QImage(doc.scene().width, doc.scene().height, QImage::Format_ARGB32_Premultiplied));
        bc.edit().fill(Qt::red);
        bc.origin = doc.scene().cameraRect().topLeft();
        doc.setDrawing(layer, made, "Flood");
    }
};

} // namespace

class TestComicPanels : public QObject {
    Q_OBJECT
private slots:
    void dragMakesAPanelThatKeepsPaintInside()
    {
        Bench b;
        b.drag({ -400, -300 }, { 200, 100 });
        QCOMPARE(b.doc.undoStack()->count(), 1);
        auto all = panels(b.doc);
        QCOMPARE(all.size(), 1);
        QCOMPARE(all[0].frame.bounds(), QRectF(-400, -300, 600, 400));
        // The empty layer inside is ready to be drawn on.
        QCOMPARE(b.doc.currentLayerUid(), drawingLayerOf(b.doc, all[0].layer));
        b.flood();
        const QImage img = b.picture();
        QCOMPARE(b.seen(img, { -100, -100 }), QColor(Qt::red));
        QCOMPARE(b.seen(img, { -397, -100 }), QColor(Qt::black)); // The border
        QCOMPARE(b.seen(img, { -404, -100 }), QColor(Qt::white)); // Nothing outside it
        QCOMPARE(b.seen(img, { 300, 200 }), QColor(Qt::white));
        b.doc.undoStack()->undo(); // The paint
        b.doc.undoStack()->undo(); // The panel
        QVERIFY(panels(b.doc).isEmpty());
        b.doc.undoStack()->redo();
        QCOMPARE(panels(b.doc).size(), 1);
    }

    void nothingShowsOutsideAHandDrawnLine()
    {
        Bench b;
        b.tool.look().hand = 1;
        b.tool.look().line = 12;
        b.drag({ -400, -300 }, { 400, 300 });
        b.flood();
        const QImage img = b.picture();
        // Coming from outside, the first thing met is the line, not the paint.
        for (int x = -380; x <= 380; x += 7) {
            int y = -340;
            while (b.seen(img, { double(x), double(y) }).green() > 200)
                ++y;
            const QColor first = b.seen(img, { double(x), double(y + 1) });
            QVERIFY2(first.red() < 140, qPrintable(QStringLiteral("%1 %2").arg(x).arg(first.name())));
        }
    }

    void aLineThroughAPanelCutsItWithAGap()
    {
        Bench b;
        b.drag({ -400, -300 }, { 400, 300 });
        b.flood();
        b.tool.gaps() = { 20, 40 };
        const int steps = b.doc.undoStack()->count();
        b.drag({ -460, 2 }, { 460, -2 }); // Nearly level: made level
        auto all = panels(b.doc);
        QCOMPARE(all.size(), 2);
        QCOMPARE(b.doc.undoStack()->count(), steps + 1);
        std::sort(all.begin(), all.end(),
            [](const Panel &x, const Panel &y) { return x.frame.bounds().top() < y.frame.bounds().top(); });
        QCOMPARE(all[0].frame.bounds().bottom(), -18.0);
        QCOMPARE(all[1].frame.bounds().top(), 22.0);
        const QImage img = b.picture();
        QCOMPARE(b.seen(img, { 0, -100 }), QColor(Qt::red)); // The paint stayed in the upper one
        QCOMPARE(b.seen(img, { 0, 2 }), QColor(Qt::white));
        QCOMPARE(b.seen(img, { 0, 100 }), QColor(Qt::white));
        b.doc.undoStack()->undo();
        QCOMPARE(panels(b.doc).size(), 1);
        QCOMPARE(panels(b.doc)[0].frame.bounds(), QRectF(-400, -300, 800, 600));
    }

    void aSlantedCutAndAJoin()
    {
        Bench b;
        b.drag({ -400, -300 }, { 400, 300 });
        b.tool.gaps() = { 30, 30 };
        b.drag({ -100, -380 }, { 100, 380 });
        auto all = panels(b.doc);
        QCOMPARE(all.size(), 2);
        for (const Panel &p : all) {
            QCOMPARE(p.frame.corners.size(), 4);
            QVERIFY(area(p.frame.corners) > 100000);
        }
        b.tool.press(b.at(all[0].frame.bounds().center() + QPointF(0, 40)));
        b.tool.release(b.at(all[0].frame.bounds().center() + QPointF(0, 40)));
        const auto other = all[1].frame.bounds().center() + QPointF(0, 40);
        b.tool.press(b.at(other, Qt::ShiftModifier));
        b.tool.release(b.at(other, Qt::ShiftModifier));
        QCOMPARE(b.tool.selected().size(), 2);
        b.tool.joinSelected();
        all = panels(b.doc);
        QCOMPARE(all.size(), 1);
        QCOMPARE(all[0].frame.corners.size(), 4);
        QCOMPARE(all[0].frame.bounds(), QRectF(-400, -300, 800, 600));
    }

    void draggingASideTakesThePanelsAcrossTheGapAlong()
    {
        Bench b;
        // One wide panel above two.
        applyLayout(b.doc, "top-wide", QRectF(-500, -400, 1000, 800), { 20, 20 }, Frame());
        auto before = panels(b.doc);
        QCOMPARE(before.size(), 3);
        const QRectF top = before[0].frame.bounds();
        b.drag({ -250, top.bottom() }, { -250, top.bottom() + 60 });
        const auto after = panels(b.doc);
        QCOMPARE(after[0].frame.bounds().bottom(), top.bottom() + 60);
        QCOMPARE(after[1].frame.bounds().top(), before[1].frame.bounds().top() + 60);
        QCOMPARE(after[2].frame.bounds().top(), before[2].frame.bounds().top() + 60);
        QCOMPARE(after[1].frame.bounds().bottom(), before[1].frame.bounds().bottom());
        b.doc.undoStack()->undo();
        QCOMPARE(panels(b.doc)[2].frame.bounds(), before[2].frame.bounds());
    }

    void everyLayoutFitsThePage()
    {
        const QRectF page(-500, -700, 1000, 1400);
        for (const Layout &l : layouts()) {
            const auto frames = layoutFrames(l.id, page, {}, Frame());
            QVERIFY2(!frames.isEmpty(), qPrintable(l.id));
            for (int i = 0; i < frames.size(); ++i) {
                QVERIFY2(page.adjusted(-1, -1, 1, 1).contains(frames[i].bounds()), qPrintable(l.id));
                for (int j = i + 1; j < frames.size(); ++j) {
                    const double shared = std::abs(area(frames[i].corners.intersected(frames[j].corners)));
                    QVERIFY2(shared < 1, qPrintable(l.id));
                }
            }
        }
    }

    void panelsSurviveSaving()
    {
        Bench b;
        Frame look;
        look.round = 30;
        look.hand = 0.5;
        look.line = 12;
        applyLayout(b.doc, "two", QRectF(-500, -400, 1000, 800), {}, look);
        const auto made = panels(b.doc);
        QTemporaryDir dir;
        const QString path = dir.filePath("p.wpro");
        QString error;
        QVERIFY2(io::saveScene(b.doc.scene(), path, &error), qPrintable(error));
        auto scene = io::loadScene(path, &error);
        QVERIFY2(scene, qPrintable(error));
        Document again;
        again.resetScene(std::move(scene));
        const auto read = panels(again);
        QCOMPARE(read.size(), 2);
        QCOMPARE(read[0].frame.toJson(), made[0].frame.toJson());
        QVERIFY(again.layer(read[0].layer)->hasActiveMask());
        // The same picture, but for what rounding the saved places does to soft edges.
        const QImage one = Renderer::renderFrame(again.scene(), 0), two = b.picture();
        int most = 0;
        for (int y = 0; y < one.height(); ++y)
            for (int x = 0; x < one.width(); ++x)
                most = std::max(most, std::abs(qGray(one.pixel(x, y)) - qGray(two.pixel(x, y))));
        QVERIFY2(most <= 8, qPrintable(QString::number(most)));
    }

    void aClientMakesAndCutsPanels()
    {
        Bench b;
        auto r = agent::draw(b.doc, "panel 100 100 900 900 line=10 gap=20\ncol #00ff00\nR 0 0 1000 1000");
        QVERIFY2(!r.error, qPrintable(r.text));
        QCOMPARE(panels(b.doc).size(), 1);
        QImage img = b.picture();
        QCOMPARE(img.pixelColor(img.width() / 2, img.height() / 2), QColor(Qt::green));
        QCOMPARE(img.pixelColor(img.width() / 20, img.height() / 2), QColor(Qt::white));
        r = agent::draw(b.doc, "panel cut 1 0 500 1000 500");
        QVERIFY2(!r.error, qPrintable(r.text));
        QCOMPARE(panels(b.doc).size(), 2);
        r = agent::draw(b.doc, "panel list");
        QVERIFY2(r.text.startsWith("ok"), qPrintable(r.text));
    }
};

QTEST_MAIN(TestComicPanels)
#include "tst_comic_panels.moc"
