#include "app/CommandRegistry.h"
#include "canvas/LayerRunCache.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "render/Renderer.h"
#include "tools/ToolManager.h"
#include "tools/select/SelectTool.h"

#include <QApplication>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUndoStack>

using namespace wp;

class PencilGrainTest : public QObject {
    Q_OBJECT
    static VectorStroke &stroke(Document &doc)
    {
        return doc.currentDrawing()->layer(ArtLayer::Line).strokes.first();
    }

private slots:
    void heldPencil()
    {
        QStandardPaths::setTestModeEnabled(true);
        Document doc;
        doc.setSceneSettings(160, 120, 24, 20, Qt::transparent);
        auto *layer = doc.currentLayer();
        doc.setCurrentArtLayer(ArtLayer::Line);
        layer->artMode[int(ArtLayer::Line)] = ArtMode::Vector;
        const auto name = doc.createDrawing(layer->uid, 0);
        doc.exposeDrawing(layer->uid, 0, 20, name);
        layer->exposure[4].clear();
        VectorStroke line;
        line.uid = newUid();
        line.type = StrokeType::Pencil;
        line.width = line.minWidth = 12;
        line.points = { { { -50, 0 } }, { { 50, 0 } } };
        line.color = doc.currentColor();
        doc.currentDrawing()->layer(ArtLayer::Line).strokes.append(line);
        auto render = [&](int frame) { return Renderer::renderFrame(doc.scene(), frame, 1, true); };
        const auto plain = render(0);
        QCOMPARE(render(3), plain);

        ToolManager tools(&doc, nullptr);
        tools.setCurrentTool("select");
        auto *select = qobject_cast<SelectTool *>(tools.currentTool());
        QVERIFY(select);
        select->selectAll();
        AppContext context;
        context.doc = &doc;
        context.tools = &tools;
        CommandInfo command;
        for (const auto &cmd : CommandRegistry::commands())
            if (cmd.id == "drawing.strokeModifiers")
                command = cmd;
        QVERIFY(command.run && command.enabled(context));
        doc.undoStack()->clear();
        QTimer::singleShot(0, [] {
            auto *dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dlg)
                return;
            auto *amount = dlg->findChild<QDoubleSpinBox *>("pencilGrain");
            auto *size = dlg->findChild<QDoubleSpinBox *>("grainScale");
            auto *step = dlg->findChild<QSpinBox *>("grainStep");
            if (!amount || !size || !step) {
                dlg->reject();
                return;
            }
            amount->setValue(80);
            size->setValue(150);
            step->setValue(3);
            dlg->accept();
        });
        command.run(context);
        QCOMPARE(doc.undoStack()->count(), 1);
        QCOMPARE(stroke(doc).modifiers.grain, .8);
        QCOMPARE(stroke(doc).modifiers.grainScale, 1.5);
        QCOMPARE(stroke(doc).modifiers.grainStep, 3);
        QVERIFY(!stroke(doc).modifiers.changesOutline());
        LayerRunCache cache;
        QVERIFY(!cache.leaves(doc).first().cacheable);
        const auto first = render(0), next = render(3);
        QVERIFY(first != plain);
        QVERIFY(first != next);
        QCOMPARE(render(2), first);
        QCOMPARE(render(5), first);
        QCOMPARE(render(8), next);
        QCOMPARE(render(0), first);
        for (int y = 0; y < plain.height(); ++y)
            for (int x = 0; x < plain.width(); ++x) {
                const int original = qAlpha(plain.pixel(x, y));
                const int grain = qAlpha(first.pixel(x, y));
                QVERIFY(grain <= original);
                if (original == 255)
                    QVERIFY(grain > 0);
            }
        doc.undoStack()->undo();
        QCOMPARE(render(3), plain);
        doc.undoStack()->redo();
        QCOMPARE(render(3), next);
        QCOMPARE(stroke(doc).points.first().pos, QPointF(-50, 0));
        doc.modifyLayer(layer->uid, "Move",
            [](Layer &l) { l.transform.channel(Channel::PosX).setBaseValue(11); });
        // Qt's filtered texture sampling at 150% can round alpha one level
        // differently after translation. Check alignment across the entire line.
        const auto moved = render(3);
        for (int y = 45; y < 75; ++y)
            for (int x = 20; x < 140; ++x) {
                const int delta = qAlpha(moved.pixel(x + 11, y)) - qAlpha(next.pixel(x, y));
                QVERIFY(delta >= -1 && delta <= 1);
            }
        QTemporaryDir dir;
        const auto path = dir.filePath("grain.wpro");
        QString error;
        QVERIFY2(io::saveScene(doc.scene(), path, &error), qPrintable(error));
        auto copy = io::loadScene(path, &error);
        QVERIFY2(copy, qPrintable(error));
        for (int f : { 8, 0, 4, 5, 2, 3 })
            QCOMPARE(Renderer::renderFrame(*copy, f, 1, true), render(f));
    }
};
QTEST_MAIN(PencilGrainTest)
#include "tst_pencil_grain.moc"
