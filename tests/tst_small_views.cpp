#include "agent/Mcp.h"
#include "app/Preferences.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "io/ProjectIO.h"
#include "panels/layers/BlendChoice.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QMenu>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

using namespace wp;

class TestSmallViews : public QObject {
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName("widerpro-test");
        QCoreApplication::setApplicationName("tst_small_views");
        Preferences::instance()->settings().clear();
    }

    void lockedFlagsStay()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        const auto add = [&](int frame) {
            doc.modifyFlags("add", [frame](QVector<FrameFlag> &all) { all.append({ frame, "a", {} }); });
        };
        add(3);
        doc.setFlagsLocked(true);
        add(9);
        doc.modifyFlags("gone", [](QVector<FrameFlag> &all) { all.clear(); });
        QCOMPARE(doc.scene().marks.flags.size(), 1);
        QTemporaryDir dir;
        QVERIFY(io::saveScene(doc.scene(), dir.filePath("a.wpro")));
        QVERIFY(io::loadScene(dir.filePath("a.wpro"))->marks.locked);
        doc.undoStack()->undo(); // The lock itself can be undone
        QVERIFY(!doc.scene().marks.locked);
        add(9);
        QCOMPARE(doc.scene().marks.flags.size(), 2);

        agent::McpSession session(AppContext { &doc });
        const auto run = [&](const QString &line) {
            return session.call("wp_do", { { "script", line } })["content"].toArray().first().toObject()["text"].toString();
        };
        session.call("wp_get", { { "what", "scene" } });
        QVERIFY(run("flags lock").startsWith("ok"));
        QVERIFY(doc.scene().marks.locked);
        QVERIFY(run("blendfav multiply on").startsWith("ok"));
        QCOMPARE(run("blendfav"), "multiply");
        QCOMPARE(BlendChoice::favourites(), QVector<BlendMode> { BlendMode::Multiply });
    }

    void favouriteModesComeFirst()
    {
        BlendChoice::setFavourite(BlendMode::Screen, true);
        BlendChoice choice(nullptr);
        choice.show();
        choice.showPopup();
        QVERIFY(choice.menu());
        QCOMPARE(choice.menu()->actions().first()->text(), blendModeName(BlendMode::Multiply));
        QCOMPARE(choice.menu()->actions().at(1)->text(), blendModeName(BlendMode::Screen));
        // The last entry keeps or drops the mode in use.
        QAction *keep = choice.menu()->actions().last();
        QVERIFY(keep->isCheckable() && !keep->isChecked());
        keep->trigger();
        QVERIFY(BlendChoice::favourites().contains(BlendMode::Normal));
        choice.hidePopup();
    }

    void slowPlaybackUsesHalfSize()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        CanvasView canvas(&doc);
        canvas.resize(400, 300);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        canvas.grab(); // A whole render, measured
        // No machine keeps up with this rate.
        doc.scene().fps = 1e7;
        doc.scene().setFrameCount(5);
        canvas.setPlaying(true, 0, 4);
        doc.setCurrentFrame(2);
        canvas.grab();
        QVERIFY(canvas.playsAtHalfSize());
        canvas.setPlaying(false, 0, 4);
        QVERIFY(!canvas.playsAtHalfSize());
        Preferences::instance()->setValue("playback/halfWhenSlow", false);
        canvas.setPlaying(true, 0, 4);
        doc.setCurrentFrame(3);
        canvas.grab();
        QVERIFY(!canvas.playsAtHalfSize());
        canvas.setPlaying(false, 0, 4);
    }
};

QTEST_MAIN(TestSmallViews)
#include "tst_small_views.moc"
