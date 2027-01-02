#include "agent/Mcp.h"
#include "app/Preferences.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "panels/PanelRegistry.h"
#include "tools/ModifierKeys.h"
#include "tools/ToolManager.h"
#include "widgets/OptionsForm.h"

#include <QComboBox>
#include <QJsonArray>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTest>

using namespace wp;
using modkeys::Key;

class TestModifierKeys : public QObject {
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName("widerpro-test");
        QCoreApplication::setApplicationName("tst_modifier_keys");
        Preferences::instance()->settings().clear();
    }

    void heldKeysDoWhatWasSet()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        CanvasView canvas(&doc);
        ToolManager tools(&doc, &canvas);
        canvas.setToolManager(&tools);
        canvas.resize(800, 600);
        canvas.show();
        tools.setCurrentTool("brush");
        const auto drawings = [&] { return int(doc.currentLayer()->drawings.size()); };

        // Alt picks a colour with the brush unless set otherwise: no line.
        QTest::mousePress(&canvas, Qt::LeftButton, Qt::AltModifier, { 400, 300 });
        QCOMPARE(tools.currentTool()->id(), "dropper");
        QTest::mouseRelease(&canvas, Qt::LeftButton, Qt::AltModifier, { 400, 300 });
        QCOMPARE(tools.currentTool()->id(), "brush");
        QVERIFY(!doc.currentDrawing() || doc.currentDrawing()->isEmpty());

        // Shift moves the view once set so.
        modkeys::setAction("brush", Key::Shift, "pan");
        const QPointF before = canvas.view().pan;
        QTest::mousePress(&canvas, Qt::LeftButton, Qt::ShiftModifier, { 400, 300 });
        QTest::mouseMove(&canvas, { 450, 320 });
        QTest::mouseRelease(&canvas, Qt::LeftButton, Qt::ShiftModifier, { 450, 320 });
        QCOMPARE(canvas.view().pan - before, QPointF(50, 20));

        // Ctrl changes the brush size by dragging.
        modkeys::setAction("brush", Key::Ctrl, "size");
        tools.currentTool()->setBrushSize(20); // Kept from run to run, up to the largest
        const double size = tools.currentTool()->brushSize();
        QTest::mousePress(&canvas, Qt::LeftButton, Qt::ControlModifier, { 400, 300 });
        QTest::mouseMove(&canvas, { 460, 300 });
        QTest::mouseRelease(&canvas, Qt::LeftButton, Qt::ControlModifier, { 460, 300 });
        QVERIFY(tools.currentTool()->brushSize() > size);

        // "Nothing" takes the key away: an ordinary line.
        modkeys::setAction("brush", Key::Alt, "nothing");
        QTest::mousePress(&canvas, Qt::LeftButton, Qt::AltModifier, { 300, 300 });
        QTest::mouseMove(&canvas, { 340, 330 });
        QTest::mouseRelease(&canvas, Qt::LeftButton, Qt::AltModifier, { 340, 330 });
        QCOMPARE(tools.currentTool()->id(), "brush");
        QVERIFY(drawings() == 1 && !doc.currentDrawing()->isEmpty());

        // Back to what it was.
        modkeys::setAction("brush", Key::Alt, {});
        QCOMPARE(modkeys::action("brush", Key::Alt), "use:dropper");
        QCOMPARE(modkeys::action("select", Key::Alt), "own");
        modkeys::setAction("brush", Key::Shift, {});
        modkeys::setAction("brush", Key::Ctrl, {});
    }

    void theOptionsShowAndSetThem()
    {
        Document doc;
        CanvasView canvas(&doc);
        ToolManager tools(&doc, &canvas);
        tools.setCurrentTool("brush");
        std::unique_ptr<QWidget> options(tools.currentTool()->createOptionsWidget(nullptr));
        const auto before = options->findChildren<QComboBox *>().size();
        modkeys::addOptions(tools.currentTool(), options.get());
        const auto boxes = options->findChildren<QComboBox *>();
        QCOMPARE(boxes.size(), before + 4);
        QComboBox *alt = boxes[before + int(Key::Alt)];
        QCOMPARE(alt->currentText(), tools.tool("dropper")->name());
        alt->setCurrentIndex(1);
        QCOMPARE(modkeys::action("brush", Key::Alt), "nothing");
        modkeys::setAction("brush", Key::Alt, {});
    }

    void connectedAppsSetThem()
    {
        Document doc;
        CanvasView canvas(&doc);
        ToolManager tools(&doc, &canvas);
        agent::McpSession session(AppContext { &doc, &tools, &canvas });
        const auto run = [&](const QString &line) {
            return session.call("wp_do", { { "script", line } })["content"].toArray().first().toObject()["text"].toString();
        };
        session.call("wp_get", { { "what", "scene" } });
        QVERIFY(run("modifiers paint").contains("alt use:dropper"));
        QVERIFY(run("modifiers paint shift zoom").startsWith("ok"));
        QCOMPARE(modkeys::action("paint", Key::Shift), "zoom");
        QVERIFY(run("modifiers paint shift fly").startsWith("one of"));
        QVERIFY(run("modifiers paint shift default").startsWith("ok"));
        QCOMPARE(modkeys::action("paint", Key::Shift), "own");
    }
};

QTEST_MAIN(TestModifierKeys)
#include "tst_modifier_keys.moc"
