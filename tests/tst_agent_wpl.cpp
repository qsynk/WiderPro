#include "agent/Wpl.h"
#include "core/Document.h"
#include "render/Renderer.h"
#include "tools/drawing/PencilTool.h"

#include <QElapsedTimer>
#include <QTest>
#include <QSet>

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
        e.stagePos = { 80, -30 };
        e.timestampMs = 16;
        pencil.move(e);
        e.buttons = Qt::NoButton;
        pencil.release(e);
        auto result = agent::draw(model, "sz 8\ns 100 200 3 400 600 9 400 -600 9");
        QVERIFY2(!result.error, qPrintable(result.text));
        const auto image = Renderer::renderFrame(model.scene(), 0);
        QCOMPARE(image, Renderer::renderFrame(desktop.scene(), 0));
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
        for (const auto &line : { "fr 0", "S 1 2 10", "P 1", "C 1 2 3", "> 999 0",
                 "* 721 1 0", "sz nan", "run file.quit", "grid 500", "@ 0 0 3 1 0", "ly+ x", "s 0 0 9 -1 1 2" }) {
            auto result = agent::draw(doc, QString("ly+ safe\nP 10 20 30 40\n%1").arg(line));
            QVERIFY2(result.error && result.text.startsWith("E3 "), line);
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
        QVERIFY(!agent::draw(b, start + "+\nP 53 120 203 290 353 520\nP 23 60 63 70"
            "\n+\nP 56 130 206 320 356 530\nP 26 70 66 100").error);
        for (int i = 0; i < 3; ++i)
            QCOMPARE(Renderer::renderFrame(a.scene(), i), Renderer::renderFrame(b.scene(), i));
        for (const auto *bad : { "T 0 0 y2,2 : 10", "T 0 0 y6 : 20", "T 0 0 x y : 5", "T" })
            QVERIFY(agent::draw(a, start + bad).error);
        QCOMPARE(a.undoStack()->count(), 1);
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
