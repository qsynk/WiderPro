#include "agent/Mcp.h"
#include "app/Preferences.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "panels/timeline/TimelinePanel.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QMainWindow>
#include <QScrollBar>
#include <QTest>

using namespace wp;

class TestTimelineSplit : public QObject {
    Q_OBJECT
private slots:
    void secondViewHasItsOwnPlaceAndZoom()
    {
        Document doc;
        auto scene = Scene::createDefault();
        scene->setFrameCount(2000);
        doc.resetScene(std::move(scene));
        Preferences::instance()->setValue("timeline/split", false);
        TimelinePanel panel(AppContext { &doc });
        panel.resize(900, 260);
        panel.show();
        QVERIFY(!panel.isSplit());
        panel.setSplit(true);
        QCoreApplication::processEvents();
        TimelineView *first = panel.view(), *second = panel.secondView();
        QVERIFY(second);
        QTRY_VERIFY(second->firstShownFrame() > 0); // Starts where the first one ends
        QCOMPARE(second->treeViewport().width(), 0);

        second->setFrameWidth(8);
        QVERIFY(first->frameWidth() != 8);
        second->showFrom(1500);
        const int there = second->firstShownFrame();
        // The playhead moves the first view, not the second.
        doc.setCurrentFrame(900);
        QCOMPARE(second->firstShownFrame(), there);
        QVERIFY(first->firstShownFrame() > 0);

        // A click there goes to that frame.
        const QPoint at = second->cellCenter(0, there + 3);
        QTest::mouseClick(second, Qt::LeftButton, {}, at);
        QCOMPARE(doc.currentFrame(), there + 3);

        // It is the same project: another one is shown by both.
        doc.resetScene(Scene::createDefault());
        QCOMPARE(second->rowCount(), first->rowCount());

        panel.setSplit(false);
        QVERIFY(!panel.secondView());
    }

    void connectedAppsSplitAndPlaceIt()
    {
        Preferences::instance()->setValue("timeline/split", false);
        Document doc;
        auto scene = Scene::createDefault();
        scene->setFrameCount(2000);
        doc.resetScene(std::move(scene));
        QMainWindow window;
        auto *panel = new TimelinePanel(AppContext { &doc }, &window);
        window.setCentralWidget(panel);
        window.resize(900, 260);
        window.show();
        agent::McpSession session(AppContext { &doc, nullptr, nullptr, nullptr, &window });
        const auto run = [&](const QString &line) {
            return session.call("wp_do", { { "script", line } })["content"].toArray().first().toObject()["text"].toString();
        };
        session.call("wp_get", { { "what", "scene" } });
        QVERIFY2(run("timeline split 500 8").startsWith("ok"), "split");
        QCoreApplication::processEvents();
        QCOMPARE(panel->secondView()->firstShownFrame(), 499);
        QCOMPARE(panel->secondView()->frameWidth(), 8);
        QVERIFY(run("timeline split 9000").startsWith("timeline split"));
        QVERIFY(run("timeline split off").startsWith("ok"));
        QVERIFY(!panel->isSplit());
    }
};

QTEST_MAIN(TestTimelineSplit)
#include "tst_timeline_split.moc"
