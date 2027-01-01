#include "agent/Wpl.h"
#include "core/Document.h"
#include "render/Renderer.h"
#include "tools/drawing/PencilTool.h"

#include <QElapsedTimer>
#include <QSet>
#include <QTest>

using namespace wp;

class TestWpl : public QObject {
    Q_OBJECT
private slots:
    void desktopParity()
    {
        Document desktop, model;
        for (auto *doc : { &desktop, &model })
            doc->setSceneSettings(200, 100, 24, 3, Qt::white);
        desktop.createDrawing(desktop.currentLayerUid(), 0);
        PencilTool pencil;
        pencil.setContext(&desktop, nullptr, nullptr);
        pencil.settings().stabilizerMode = 0;
        pencil.settings().smoothing = 0;
        pencil.settings().lineBuilding = false;
        pencil.settings().size = 8;
        ToolEvent e;
        e.isTablet = true;
        e.stagePos = { -80, -30 };
        e.rawPressure = e.pressure = 1.f / 3;
        pencil.press(e);
        e.stagePos = { 0, 30 };
        e.rawPressure = e.pressure = 1;
        e.timestampMs = 8;
        pencil.move(e);
        e.buttons = Qt::NoButton;
        pencil.release(e);
        auto result = agent::draw(model, "sz 8\ns 100 200 3 400 600 9");
        QVERIFY2(!result.error, qPrintable(result.text));
        const auto image = Renderer::renderFrame(model.scene(), 0);
        // The same line; only the dot of the pen touching down may touch the edge.
        const auto byHand = Renderer::renderFrame(desktop.scene(), 0);
        QCOMPARE(image.size(), byHand.size());
        int different = 0;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                different += image.pixel(x, y) != byHand.pixel(x, y);
        QVERIFY2(different <= 24, qPrintable(QString::number(different)));
        QVERIFY(image.pixelColor(100, 80) != QColor(Qt::white));
    }

    void independentCels()
    {
        Document doc;
        const auto base = doc.undoStack()->count();
        const auto result = agent::draw(doc,
            "ly+ Actor\nfr 2\ncol #183ba7\nS 100 200 2 500 650 9 800 300 5\n"
            "> 0 0 0 -100 20 10\n+\nC 100 200 9 250 450 650 450 800 300 5");
        QVERIFY2(!result.error, qPrintable(result.text));
        auto *layer = doc.currentLayer();
        const auto id = layer->uid;
        QVERIFY(!layer->drawingAt(0));
        QCOMPARE(layer->drawings.size(), size_t(3));
        const auto before = Renderer::renderFrame(doc.scene(), 1, .25);
        QVERIFY(before != Renderer::renderFrame(doc.scene(), 2, .25));
        QCOMPARE(doc.undoStack()->count(), base + 1);
        QVERIFY(!agent::draw(doc, "fr 3\nP 20 20 100 300").error);
        QCOMPARE(Renderer::renderFrame(doc.scene(), 1, .25), before);
        doc.undoStack()->undo();
        doc.undoStack()->undo();
        QVERIFY(!doc.layer(id));
        doc.undoStack()->redo();
        QCOMPARE(Renderer::renderFrame(doc.scene(), 1, .25), before);
    }

    void invalidIsAtomic()
    {
        Document doc;
        const auto count = doc.undoStack()->count();
        for (const auto &line :
            { "fr 0", "S 1 2 10", "P 1", "C 1 2 3", "> 999999 0", "* 100001 1 0", "sz nan",
                "run file.quit", "grid 500", "@ 0 0 3 1 0", "ly+", "ly+ x op=much", "D M0 0L", "rm 999",
                "fill lin 0 0 1", "in Z", "br nosuch", "undo", "render a.png" }) {
            auto result = agent::draw(doc, QString("ly+ safe\nP 10 20 30 40\n%1").arg(line));
            QVERIFY2(result.error && result.text.startsWith("E3: "),
                qPrintable(QString(line) + " -> " + result.text));
        }
        QCOMPARE(doc.undoStack()->count(), count);
        QVERIFY(!doc.currentDrawing());
        auto *layer = doc.currentLayer();
        const auto name = doc.createDrawing(layer->uid, 0);
        doc.exposeDrawing(layer->uid, 0, 2, name);
        QVERIFY(agent::draw(doc, "P 10 10 30 30").error);
        layer->locked = true;
        QVERIFY(agent::draw(doc, "fr 4\nP 10 10 30 30").error);
        QVERIFY(!layer->drawingAt(3));
    }

    void sparseMatchesExplicit()
    {
        Document a, b;
        const QString start = "ly+ Wing\nP 50 100 200 300 350 500\nP 20 40 60 80\n";
        QVERIFY(!agent::draw(a, start + "@ 10 20 2 0 -30 5 1 2").error);
        QVERIFY(!agent::draw(b, start + "+\nP 60 120 210 290 360 520\nP 30 60 71 102").error);
        QCOMPARE(Renderer::renderFrame(a.scene(), 1), Renderer::renderFrame(b.scene(), 1));
    }

    void frameSamples()
    {
        Document a, b;
        const QString start = "ly+ Body\nP 50 100 200 300 350 500\nP 20 40 60 80\n";
        QVERIFY(!agent::draw(a, start + "T 3 0 y y2,5 : 20 -30 10 20").error);
        QVERIFY(!agent::draw(b,
            start
                + "+\nP 53 120 203 290 353 520\nP 23 60 63 70"
                  "\n+\nP 56 130 206 320 356 530\nP 26 70 66 100")
                .error);
        for (int i = 0; i < 3; ++i)
            QCOMPARE(Renderer::renderFrame(a.scene(), i), Renderer::renderFrame(b.scene(), i));
        for (const auto *bad : { "T 0 0 y2,2 : 10", "T 0 0 y6 : 20", "T 0 0 x y : 5", "T" })
            QVERIFY(agent::draw(a, start + bad).error);
        QCOMPARE(a.undoStack()->count(), 1);
    }

    void poses()
    {
        Document doc;
        doc.setSceneSettings(400, 200, 24, 720, Qt::white);
        doc.undoStack()->clear();
        QMap<QString, QString> library;
        auto run = [&](QString text) { return agent::draw(doc, text, nullptr, &library); };
        QVERIFY(
            !run("def a\ncol #cc140a\nF 0 0 80 0 80 80 0 80\nO 0 50 20 70\nP 10 10 30 20").error);
        QVERIFY(
            !run("def b\ncol #cc140a\nF 0 0 80 0 80 80 0 80\nO 0 50 20 70\nP 10 10 70 50").error);
        QVERIFY(!run("vary v a x1,4=5 y2=10").error);
        QVERIFY(library.value("v").contains("F 5 0 80 10 80 80 5 80"));
        QVERIFY(run("vary v a x1,1=2").error);
        QVERIFY(run("vary v a x99=-4").error);
        QVERIFY(run("def c\nuse a 0 0").error);
        QVERIFY(run("ly+ Test\ncycle a,b 720 0 0 3 0").error); // Far off the page
        QCOMPARE(doc.undoStack()->count(), 0);
        auto r = run("ly+ Test\ntween a b 3 100 100 10 0");
        QVERIFY2(!r.error, qPrintable(r.text));
        auto *layer = doc.currentLayer();
        QSet<Uid> ids;
        for (int i = 0; i < 3; ++i) {
            const auto &art = layer->drawingAt(i)->layer(ArtLayer::Line);
            QCOMPARE(art.fills.size(), 2);
            QCOMPARE(art.strokes.size(), 1);
            ids.insert(art.fills[0].uid);
            QCOMPARE(Renderer::renderFrame(doc.scene(), i).pixelColor(60, 25), QColor("#cc140a"));
        }
        QCOMPARE(ids.size(), 3);
        QVERIFY(!run("fr 4\nuse b 50 60 200\nuse a 300 100").error);
        QCOMPARE(doc.currentDrawing()->layer(ArtLayer::Line).fills.size(), 4);
        QVERIFY(!run("fr 5\ncycle a,b 716 0 0 1 0").error);
        QCOMPARE(doc.currentFrame(), 719);
        QCOMPARE(doc.undoStack()->count(), 3);
        doc.undoStack()->undo();
        QVERIFY(!doc.currentDrawing());
    }

    void snapToGridIsIgnored()
    {
        Document plain, snapping;
        auto view = snapping.viewOptions();
        view.snapToGrid = true;
        view.gridSpacing = 100;
        snapping.setViewOptions(view);
        for (auto *doc : { &plain, &snapping })
            QVERIFY(!agent::draw(*doc, "ly+ s\nP 103 107 300 300").error);
        auto first = [](Document &doc) {
            return doc.currentDrawing()->layer(ArtLayer::Line).strokes.first().points.first().pos;
        };
        QCOMPARE(first(snapping), first(plain));
    }

    void posesAreParsedOncePerScript()
    {
        Document doc;
        QMap<QString, QString> library;
        auto run = [&](QString text) { return agent::draw(doc, text, nullptr, &library); };
        QVERIFY(!run("def p\n" + QString("sz 3\n").repeated(12000) + "P 10 10 30 30").error);
        QElapsedTimer timer;
        timer.start();
        // The bad last line stops before painting, so only parsing is measured.
        const auto result = run("ly+ t\n" + QString("use p 0 0\n").repeated(500) + "bad");
        QVERIFY2(result.error && result.text.startsWith("E502: unknown verb \"bad\""), qPrintable(result.text));
        QVERIFY2(timer.elapsed() < 5000, qPrintable(QString::number(timer.elapsed())));

        // A pose that is defined again is read again.
        QVERIFY(!run("def p\nP 500 500 600 600\nP 1 1 9 9").error);
        QVERIFY(!run("ly+ u\nuse p 0 0").error);
        QCOMPARE(doc.currentDrawing()->layer(ArtLayer::Line).strokes.size(), 2);
    }

    void posesIgnoreEditorState()
    {
        Document doc;
        QMap<QString, QString> library;
        auto run = [&](QString text) { return agent::draw(doc, text, nullptr, &library); };
        QPainterPath area;
        area.addRect(0, 0, 50, 50);
        doc.setSelection(SelectionMask::fromPath(area), "Select");
        QVERIFY(!run("def dot\nP 10 10 30 30").error);
        QVERIFY(run("use dot 0 0").text.startsWith("E1: exit selection/mask/sub-layer editing first"));
        QCOMPARE(doc.undoStack()->count(), 1);
        doc.clearSelection();
        // The reason a pose cannot be read is passed on.
        library.insert("broken", "P 1 2 3");
        const auto broken = run("use broken 0 0").text;
        QVERIFY2(broken.startsWith("E1: ") && broken.contains("broken") && broken.contains("E2"), qPrintable(broken));
    }

    void thirtySeconds()
    {
        Document doc;
        doc.setSceneSettings(1920, 1080, 24, 720, Qt::white);
        const QString script = "ly+ Motion\nsz 7\nP 30 500 60 460 90 500\n* 719 1 0 1 0 1 0";
        QElapsedTimer timer;
        timer.start();
        auto result = agent::draw(doc, script);
        QVERIFY2(!result.error, qPrintable(result.text));
        qInfo() << "720-frame stroke execution (ms)" << timer.elapsed();
        QSet<Uid> ids;
        double last = -1e9;
        for (int i = 0; i < 720; ++i) {
            const auto *cel = doc.currentLayer()->drawingAt(i);
            QVERIFY(cel);
            const auto &strokes = cel->layer(ArtLayer::Line).strokes;
            QCOMPARE(strokes.size(), 1);
            ids.insert(strokes.first().uid);
            const auto x = strokes.first().points.first().pos.x();
            QVERIFY(x > last);
            last = x;
        }
        QCOMPARE(ids.size(), 720);
    }
};

QTEST_MAIN(TestWpl)
#include "tst_agent_wpl.moc"
