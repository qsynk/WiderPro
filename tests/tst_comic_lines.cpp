#include "agent/Wpl.h"
#include "comic/EffectLines.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "io/ProjectIO.h"
#include "render/Renderer.h"
#include "tools/shapes/EffectLinesTool.h"

#include <QKeyEvent>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

#include <cmath>
#include <numbers>

using namespace wp;
using namespace wp::comic;

namespace {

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

const ArtContent &art(const Document &doc, Uid layer)
{
    return doc.layer(layer)->drawings.begin()->second.layer(ArtLayer::Line);
}

double ink(const QImage &img, const QRect &area)
{
    int n = 0;
    for (int y = area.top(); y <= area.bottom(); ++y)
        for (int x = area.left(); x <= area.right(); ++x)
            n += qGray(img.pixel(x, y)) < 128;
    return double(n) / (area.width() * area.height());
}

void prepare(Document &doc)
{
    doc.setSceneSettings(640, 480, 24, 1, Qt::white);
    doc.undoStack()->clear();
}

} // namespace

class TestComicLines : public QObject {
    Q_OBJECT
private slots:
    void drawnLinesStayOneAdjustableLayer()
    {
        Document doc;
        prepare(doc);
        FocusLinesTool tool;
        tool.setContext(&doc, nullptr, nullptr);
        tool.setKeepsEditable(true);
        tool.activate();
        const Uid before = doc.currentLayerUid();
        drag(tool, { 0, 0 }, { 100, 60 });
        tool.apply();
        const Uid layer = tool.editing();
        QVERIFY(layer && layer != before);
        QCOMPARE(doc.currentLayerUid(), layer);
        QCOMPARE(art(doc, layer).strokes.size(), 140);
        QCOMPARE(doc.undoStack()->count(), 1);

        // The handle on the right widens the clear area of the drawn lines.
        drag(tool, { 100, 0 }, { 180, 0 });
        QCOMPARE(effectLinesOf(*doc.layer(layer))->place.b, QPointF(180, 60));
        for (const VectorStroke &s : art(doc, layer).strokes)
            QVERIFY(std::hypot(s.points.last().pos.x() / 180, s.points.last().pos.y() / 60) >= 0.999);
        QCOMPARE(doc.undoStack()->count(), 2);
        doc.undoStack()->undo();
        QCOMPARE(tool.placement().b, QPointF(100, 60)); // The handles follow an undo
        doc.undoStack()->redo();

        // Away to another layer and back: still in hand.
        doc.setCurrentLayer(before);
        QVERIFY(!tool.editing());
        doc.setCurrentLayer(layer);
        QCOMPARE(tool.editing(), layer);
        tool.release();
        QVERIFY(!effectLinesOf(*doc.layer(layer)));
        QCOMPARE(art(doc, layer).strokes.size(), 140);
        QVERIFY(!tool.isPending());
        tool.deactivate();
    }

    void flashIsBlackAroundAWhiteMiddle()
    {
        Document doc;
        prepare(doc);
        auto r = agent::draw(doc, "lines focus 500 500 200 200 style=flash col=#000000");
        QVERIFY2(!r.error, qPrintable(r.text));
        const QImage img = Renderer::renderFrame(doc.scene(), 0);
        QVERIFY(ink(img, QRect(290, 220, 60, 40)) < 0.01);
        QVERIFY(ink(img, QRect(0, 0, 60, 60)) > 0.99);
        QVERIFY(ink(img, QRect(580, 420, 60, 60)) > 0.99);
    }

    void speedLinesBendAndRainScatters()
    {
        EffectLines e;
        e.focus = false;
        e.place = { { -300, 0 }, { 300, 0 }, 50, 0 };
        e.settings.count = 40;
        const QRectF frame(-320, -240, 640, 480);
        for (const EffectLine &l : effectLines(e, frame))
            QCOMPARE(l.at(0.5).y(), l.from.y());
        e.place.bend = 120;
        double lowest = 0, ends = 0;
        for (const EffectLine &l : effectLines(e, frame)) {
            QVERIFY(l.bent);
            lowest = std::max(lowest, l.at(0.5).y());
            if (std::abs(l.from.x()) > 250)
                ends = std::max(ends, std::abs(l.from.y()));
        }
        QVERIFY(lowest > 60); // The middle is pushed aside
        QVERIFY(ends < lowest);
        e.place.bend = 0;
        e.settings.rain = true;
        e.settings.count = 200;
        for (const EffectLine &l : effectLines(e, frame))
            QVERIFY(l.to.x() - l.from.x() < 0.25 * 600 * e.settings.length);
    }

    void bundlesGatherTheLines()
    {
        EffectLines e;
        e.place = { { 0, 0 }, { 50, 50 }, 0, 0 };
        e.settings.count = 120;
        e.settings.bundle = 10;
        const auto lines = effectLines(e, QRectF(-320, -240, 640, 480));
        QCOMPARE(lines.size(), 120);
        // Lines of one bundle leave from nearly the same side.
        for (int g = 0; g < 12; ++g)
            for (int i = 1; i < 10; ++i) {
                const QPointF a = lines[g * 10].to, b = lines[g * 10 + i].to;
                const double turn = std::remainder(std::atan2(a.y(), a.x()) - std::atan2(b.y(), b.x()), 2 * std::numbers::pi);
                QVERIFY(std::abs(turn) < std::numbers::pi / 12);
            }
    }

    void pointedEndsCanBeTurnedOff()
    {
        EffectLines e;
        QCOMPARE(linePressure(e, 1.0), 0.0);
        e.settings.taper = 0;
        QCOMPARE(linePressure(e, 1.0), 1.0);
    }

    void effectLayersSurviveSaving()
    {
        Document doc;
        prepare(doc);
        auto r = agent::draw(doc, "lines speed 100 500 900 500 bend=80 bundle=4 count=60 seed=9");
        QVERIFY2(!r.error, qPrintable(r.text));
        const auto made = effectLinesOf(*doc.currentLayer());
        QVERIFY(made);
        QTemporaryDir dir;
        const QString path = dir.filePath("l.wpro");
        QString error;
        QVERIFY2(io::saveScene(doc.scene(), path, &error), qPrintable(error));
        auto scene = io::loadScene(path, &error);
        QVERIFY2(scene, qPrintable(error));
        Document again;
        again.resetScene(std::move(scene));
        bool found = false;
        for (const Layer *l : again.scene().layersInOrder())
            if (const auto read = effectLinesOf(*l)) {
                QCOMPARE(read->toJson(), made->toJson());
                found = true;
            }
        QVERIFY(found);
        QVERIFY(agent::draw(doc, "lines focus 1 2").error);
    }
};

QTEST_MAIN(TestComicLines)
#include "tst_comic_lines.moc"
