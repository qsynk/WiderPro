// Several projects in one window: each keeps its pages, its history, its view
// and what is unsaved; nothing of one gets into another.

#include "agent/Mcp.h"
#include "app/MainWindow.h"
#include "app/ProjectSaver.h"
#include "app/shell/PageManager.h"
#include "app/shell/TopBar.h"
#include "app/tabs/ProjectTabs.h"
#include "app/tabs/TabStrip.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "panels/layers/LayerTreeModel.h"
#include "render/Renderer.h"
#include "tools/ToolManager.h"

#include <QDropEvent>
#include <QJsonArray>
#include <QJsonObject>
#include <QMessageBox>
#include <QMimeData>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUndoStack>
#include <QtTest>

using namespace wp;

namespace {

void draw(Document &doc, double y, double width = 8)
{
    doc.setCurrentLayer(doc.scene().drawingLayers().first()->uid);
    Layer *l = doc.currentLayer();
    if (l->drawings.empty())
        doc.createDrawing(l->uid, 0);
    Drawing d = l->drawings.begin()->second;
    VectorStroke s;
    s.uid = newUid();
    s.width = width;
    s.points = { { QPointF(-300, y) }, { QPointF(300, y) } };
    d.layer(ArtLayer::Line).strokes.append(s);
    doc.setDrawing(l->uid, d, QStringLiteral("stroke"));
}

qsizetype strokes(const Scene &scene)
{
    const auto &drawings = scene.drawingLayers().first()->drawings;
    return drawings.empty() ? 0 : drawings.begin()->second.layer(ArtLayer::Line).strokes.size();
}

QImage picture(const Scene &scene)
{
    return Renderer::renderFrame(scene, 0, 0.25);
}

std::unique_ptr<Scene> made(ProjectKind kind, int width, int height, const QString &name)
{
    auto scene = Scene::createDefault();
    scene->kind = kind;
    scene->width = width;
    scene->height = height;
    scene->name = name;
    return scene;
}

// Answers the question that comes, and counts it.
struct Answer {
    explicit Answer(QMessageBox::StandardButton button)
    {
        timer.setInterval(20);
        QObject::connect(&timer, &QTimer::timeout, [this, button] {
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                ++asked;
                box->button(button)->click();
            }
        });
        timer.start();
    }
    QTimer timer;
    int asked = 0;
};

} // namespace

class TestTabs : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    QString path(const char *name) { return m_dir.filePath(QString::fromLatin1(name)); }

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void eachKeepsItsWorkAndItsHistory()
    {
        MainWindow w;
        Document &doc = *w.document();
        ProjectTabs &tabs = *w.tabs();
        QCOMPARE(tabs.count(), 1);
        draw(doc, -100);
        draw(doc, 0);
        doc.setCurrentFrame(5);
        const QImage first = picture(doc.scene());
        const Scene *scene = &doc.scene();

        w.showProject(made(ProjectKind::Illustration, 800, 600, "Portrait"));
        QCOMPARE(tabs.count(), 2);
        QCOMPARE(tabs.current(), 1);
        QCOMPARE(tabs.name(1), QString("Portrait"));
        QCOMPARE(doc.scene().width, 800);
        QVERIFY(!doc.isModified());
        QVERIFY(!doc.undoStack()->canUndo());
        QVERIFY(tabs.isModified(0));
        draw(doc, 50);
        const QImage second = picture(doc.scene());

        QVERIFY(tabs.activate(0));
        QCOMPARE(&doc.scene(), scene); // The very same, nothing was copied
        QCOMPARE(picture(doc.scene()), first);
        QCOMPARE(doc.currentFrame(), 5);
        QCOMPARE(strokes(doc.scene()), 2);
        doc.undoStack()->undo();
        QCOMPARE(strokes(doc.scene()), 1);
        doc.undoStack()->redo();
        QCOMPARE(picture(doc.scene()), first);

        QVERIFY(tabs.activate(1));
        QCOMPARE(picture(doc.scene()), second);
        doc.undoStack()->undo();
        doc.undoStack()->undo(); // The drawing itself
        QCOMPARE(strokes(doc.scene()), 0);
        QVERIFY(!doc.undoStack()->canUndo());
        QVERIFY(!doc.isModified());
        QVERIFY(tabs.isModified(0));
        tabs.activate(0);
        QCOMPARE(picture(doc.scene()), first);
    }

    void viewAndWorkspaceComeBack()
    {
        MainWindow w;
        w.resize(1400, 900);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        ProjectTabs &tabs = *w.tabs();
        draw(*w.document(), 0);
        w.canvas()->setZoom(2.5);
        w.canvas()->setRotation(30);
        const auto view = w.canvas()->view();
        const QString workspace = w.pages()->currentPage();
        w.showProject(made(ProjectKind::Webtoon, 800, 3000, "Strip"));
        QCOMPARE(w.pages()->currentPage(), QString("webtoon"));
        QVERIFY(w.canvas()->view().zoom != 2.5);
        tabs.activate(0);
        QCOMPARE(w.pages()->currentPage(), workspace);
        QCOMPARE(w.canvas()->view().zoom, view.zoom);
        QCOMPARE(w.canvas()->view().rotation, view.rotation);
        QCOMPARE(w.canvas()->view().pan, view.pan);
        tabs.step(1);
        QCOMPARE(w.pages()->currentPage(), QString("webtoon"));
    }

    void anUntouchedProjectMakesRoom()
    {
        MainWindow w;
        w.showProject(made(ProjectKind::Animation, 640, 480, "A"));
        w.showProject(made(ProjectKind::Animation, 800, 480, "B"));
        QCOMPARE(w.tabs()->count(), 1);
        QCOMPARE(w.document()->scene().width, 800);
        // Something read from elsewhere is work, although nobody changed it yet.
        w.showProject(made(ProjectKind::Animation, 900, 480, "C"), {}, true);
        w.showProject(made(ProjectKind::Animation, 1000, 480, "D"));
        QCOMPARE(w.tabs()->count(), 2);
        QCOMPARE(w.tabs()->name(0), QString("C"));
    }

    void openingNeverAsksAndNeverOpensTwice()
    {
        MainWindow w;
        QVERIFY(io::saveScene(*made(ProjectKind::Animation, 640, 480, "a"), path("a.wpro")));
        QVERIFY(io::saveScene(*made(ProjectKind::Animation, 800, 480, "b"), path("b.wpro")));
        draw(*w.document(), 0); // Unsaved
        Answer answer(QMessageBox::Cancel);
        QVERIFY(w.openFile(path("a.wpro")));
        QVERIFY(w.openFile(path("b.wpro")));
        QCOMPARE(w.tabs()->count(), 3);
        QCOMPARE(answer.asked, 0);
        draw(*w.document(), 10);
        QVERIFY(w.openFile(path("a.wpro")));
        QCOMPARE(w.tabs()->count(), 3);
        QCOMPARE(w.document()->filePath(), path("a.wpro"));
        QVERIFY(w.openFile(path("b.wpro")));
        QCOMPARE(strokes(w.document()->scene()), 1); // As it was left
    }

    void savesReachTheProjectTheyBelongTo()
    {
        MainWindow w;
        Document &doc = *w.document();
        ProjectTabs &tabs = *w.tabs();
        draw(doc, 0);
        QVERIFY(w.saveAsPath(path("one.wpro")));
        draw(doc, 20);
        QVERIFY(w.save());
        // Another project while the first is being written.
        w.showProject(made(ProjectKind::Animation, 800, 480, "Two"));
        draw(doc, 30);
        QVERIFY(w.waitForSaves());
        QVERIFY(!tabs.isModified(0));
        QVERIFY(tabs.isModified(1));
        QVERIFY(doc.filePath().isEmpty());
        QCOMPARE(strokes(*io::loadScene(path("one.wpro"))), 2);

        // Asked for in front, finished in front again after a look at the other.
        tabs.activate(0);
        draw(doc, 40);
        QVERIFY(w.save());
        tabs.activate(1);
        tabs.activate(0);
        QVERIFY(w.waitForSaves());
        QVERIFY(!doc.isModified());
        QCOMPARE(strokes(*io::loadScene(path("one.wpro"))), 3);

        // Changed after that: not saved.
        QVERIFY(w.save());
        draw(doc, 50);
        tabs.activate(1);
        QVERIFY(w.waitForSaves());
        QVERIFY(tabs.isModified(0));
    }

    void whatIsPutAsideUnsavedIsAutosaved()
    {
        MainWindow w;
        draw(*w.document(), 0);
        draw(*w.document(), 20);
        w.showProject(made(ProjectKind::Animation, 800, 480, "Two"));
        OpenProject *first = w.tabs()->at(0);
        QTRY_VERIFY_WITH_TIMEOUT(first->autosaved == first->asideSerial, 8000);
        QVERIFY(QFileInfo::exists(first->untitled));
        QCOMPARE(strokes(*io::loadScene(first->untitled)), 2);
        QVERIFY(w.tabs()->isModified(0)); // An autosave is no save
        const QString file = first->untitled;
        draw(*w.document(), 30);
        w.autosave();
        OpenProject *second = w.tabs()->at(1);
        QTRY_VERIFY_WITH_TIMEOUT(!second->untitled.isEmpty() && second->autosaved != 0, 8000);
        QVERIFY(second->untitled != file);
        w.tabs()->drop(0);
        QVERIFY(!QFileInfo::exists(file)); // Dropped on purpose: no lost work
    }

    void closingAsksForUnsavedWork()
    {
        MainWindow w;
        ProjectTabs &tabs = *w.tabs();
        draw(*w.document(), 0);
        w.showProject(made(ProjectKind::Animation, 800, 480, "Two"), {}, true);
        {
            Answer stay(QMessageBox::Cancel);
            QVERIFY(!tabs.close(0));
            QCOMPARE(stay.asked, 1);
        }
        QCOMPARE(tabs.count(), 2);
        QCOMPARE(tabs.current(), 0); // Shown, as it was asked about
        {
            Answer discard(QMessageBox::Discard);
            QVERIFY(tabs.close(0));
            QCOMPARE(discard.asked, 1);
        }
        QCOMPARE(tabs.count(), 1);
        QCOMPARE(w.document()->scene().width, 800);
        // The window asks for each that is not saved.
        draw(*w.document(), 0);
        w.showProject(made(ProjectKind::Animation, 640, 480, "Three"));
        draw(*w.document(), 0);
        Answer discard(QMessageBox::Discard);
        QVERIFY(w.close());
        QCOMPARE(discard.asked, 2);
    }

    // Closed yesterday with three films open: they are back in their order, and only
    // the one in front has been read.
    void lastProjectsComeBackWhenOneGoesThere()
    {
        const QStringList files { path("one.wpro"), path("two.wpro"), path("three.wpro") };
        for (const QString &file : files)
            QVERIFY(io::saveScene(*made(ProjectKind::Animation, 320, 240, QFileInfo(file).baseName()), file));
        {
            MainWindow w;
            for (const QString &file : files)
                QVERIFY(w.openFile(file));
            QCOMPARE(w.tabs()->count(), 3);
            QVERIFY(w.tabs()->activate(1));
        }
        MainWindow w;
        ProjectTabs &tabs = *w.tabs();
        QVERIFY(tabs.hasLast());
        tabs.restoreLast();
        QCOMPARE(tabs.count(), 3);
        QCOMPARE(tabs.current(), 1);
        for (int i = 0; i < 3; ++i)
            QCOMPARE(tabs.path(i), files[i]);
        QVERIFY(tabs.at(0)->asleep.size() && tabs.at(2)->asleep.size());
        QVERIFY(!tabs.isModified(0));
        // Going there reads it, in its place.
        QVERIFY(tabs.activate(2));
        QCOMPARE(tabs.current(), 2);
        QCOMPARE(w.document()->filePath(), files[2]);
        QVERIFY(tabs.at(2)->asleep.isEmpty());
        QVERIFY(tabs.at(1)->session);
        // Opening one that waits is the same.
        QVERIFY(w.openFile(files[0]));
        QCOMPARE(tabs.count(), 3);
        QCOMPARE(tabs.current(), 0);
        for (int i = 0; i < 3; ++i)
            QCOMPARE(tabs.path(i), files[i]);
        // Closed by mistake.
        QVERIFY(tabs.close(1));
        QCOMPARE(tabs.count(), 2);
        QVERIFY(tabs.reopenClosed());
        QCOMPARE(w.document()->filePath(), files[1]);
        QVERIFY(!tabs.hasClosed());
    }

    void aFileThatIsGoneIsPassedOver()
    {
        const QStringList files { path("a.wpro"), path("b.wpro"), path("c.wpro") };
        for (const QString &file : files)
            QVERIFY(io::saveScene(*made(ProjectKind::Animation, 320, 240, QFileInfo(file).baseName()), file));
        {
            MainWindow w;
            for (const QString &file : files)
                QVERIFY(w.openFile(file));
        }
        QVERIFY(QFile::remove(files[2])); // The one in front
        MainWindow w;
        w.tabs()->restoreLast();
        QCOMPARE(w.tabs()->count(), 2);
        QCOMPARE(w.document()->filePath(), files[1]);
        // Gone while it waits: said once, and then it is no longer in the row.
        QVERIFY(QFile::remove(files[0]));
        Answer answer(QMessageBox::Ok);
        QVERIFY(!w.tabs()->activate(0));
        QCOMPARE(answer.asked, 1);
        QCOMPARE(w.tabs()->count(), 1);
        QCOMPARE(w.document()->filePath(), files[1]);
    }

    void theStripShowsClosesAndMoves()
    {
        MainWindow w;
        w.resize(1500, 900);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        ProjectTabs &tabs = *w.tabs();
        TabStrip &strip = *w.topBar()->tabs();
        for (const char *name : { "One", "Two", "Three" })
            w.showProject(made(ProjectKind::Animation, 640, 480, name), {}, true);
        QCOMPARE(tabs.count(), 3);
        QVERIFY(strip.tabRect(2).right() < strip.width());
        QTest::mouseClick(&strip, Qt::LeftButton, {}, strip.tabRect(0).center());
        QCOMPARE(tabs.current(), 0);
        QCOMPARE(w.document()->scene().name, QString("One"));
        // Dragged behind the second.
        const QPoint from = strip.tabRect(0).center();
        QTest::mousePress(&strip, Qt::LeftButton, {}, from);
        for (int dx = 10; dx <= strip.tabRect(0).width() + 10; dx += 20) {
            QMouseEvent move(QEvent::MouseMove, from + QPoint(dx, 0), strip.mapToGlobal(from + QPoint(dx, 0)),
                Qt::NoButton, Qt::LeftButton, {});
            QApplication::sendEvent(&strip, &move);
        }
        QTest::mouseRelease(&strip, Qt::LeftButton, {}, strip.tabRect(1).center());
        QCOMPARE(tabs.name(0), QString("Two"));
        QCOMPARE(tabs.name(1), QString("One"));
        QCOMPARE(tabs.current(), 1);
        QCOMPARE(w.document()->scene().name, QString("One"));
        QTest::mouseClick(&strip, Qt::MiddleButton, {}, strip.tabRect(0).center());
        QCOMPARE(tabs.count(), 2);
        QTest::mouseClick(&strip, Qt::LeftButton, {}, strip.closeRect(1).center());
        QCOMPARE(tabs.count(), 1);
        QCOMPARE(tabs.name(0), QString("One"));
    }

    void layersDroppedOnATabAreCopiedThere()
    {
        MainWindow w;
        w.resize(1500, 900);
        w.show();
        Document &doc = *w.document();
        draw(doc, 0);
        doc.modifyLayer(doc.currentLayerUid(), "name", [](Layer &l) { l.name = "Hero"; });
        const Uid hero = doc.currentLayerUid();
        w.showProject(made(ProjectKind::Animation, 640, 480, "Two"), {}, true);
        const int had = int(doc.scene().root->children.size());
        w.tabs()->activate(0);
        TabStrip &strip = *w.topBar()->tabs();
        QMimeData data;
        data.setData(QString::fromLatin1(LayerTreeModel::kMimeType), QByteArray::number(qulonglong(hero)));
        const QPoint at = strip.tabRect(1).center();
        QDragEnterEvent enter(at, Qt::CopyAction | Qt::MoveAction, &data, Qt::LeftButton, {});
        QApplication::sendEvent(&strip, &enter);
        QDragMoveEvent over(at, Qt::CopyAction | Qt::MoveAction, &data, Qt::LeftButton, {});
        QApplication::sendEvent(&strip, &over);
        QDropEvent drop(at, Qt::CopyAction | Qt::MoveAction, &data, Qt::LeftButton, {});
        QApplication::sendEvent(&strip, &drop);
        QCOMPARE(w.tabs()->current(), 1);
        QCOMPARE(int(doc.scene().root->children.size()), had + 1);
        QCOMPARE(doc.currentLayer()->name, QString("Hero"));
        doc.undoStack()->undo();
        QCOMPARE(int(doc.scene().root->children.size()), had);
        w.tabs()->activate(0);
        QVERIFY(doc.layer(hero)); // It was copied, not moved
    }

    void unfinishedGesturesStayInTheirProject()
    {
        MainWindow w;
        w.resize(1400, 900);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        Document &doc = *w.document();
        draw(doc, 0);
        draw(doc, 60);
        const QImage before = picture(doc.scene());
        for (const Tool *t : w.tools()->tools()) {
            w.tools()->setCurrentTool(t->id());
            const QPoint c = w.canvas()->rect().center();
            QTest::mousePress(w.canvas(), Qt::LeftButton, {}, c);
            QTest::mouseMove(w.canvas(), c + QPoint(40, 25));
            QMouseEvent move(QEvent::MouseMove, c + QPoint(40, 25), w.canvas()->mapToGlobal(c + QPoint(40, 25)),
                Qt::NoButton, Qt::LeftButton, {});
            QApplication::sendEvent(w.canvas(), &move);
            w.showProject(made(ProjectKind::Animation, 640, 480, "Other"), {}, true);
            const QImage clean = picture(*made(ProjectKind::Animation, 640, 480, "Other"));
            QTest::mouseRelease(w.canvas(), Qt::LeftButton, {}, c + QPoint(40, 25));
            QVERIFY2(!doc.isModified(), qPrintable(t->id()));
            QCOMPARE(picture(doc.scene()), clean);
            if (QWidget *card = QApplication::activePopupWidget())
                card->close();
            w.tabs()->drop(w.tabs()->current());
            // What the tool had done until then may stay, as a step to undo.
            while (doc.undoStack()->count() > 3 && doc.undoStack()->canUndo()
                && doc.undoStack()->index() > 3)
                doc.undoStack()->undo();
            QVERIFY2(picture(doc.scene()) == before, qPrintable(t->id()));
        }
    }

    void connectedAppsSeeAndSwitchProjects()
    {
        MainWindow w;
        agent::McpSession session(w.context());
        const auto call = [&](const char *tool, const QJsonObject &args) {
            return session.call(QString::fromLatin1(tool), args)
                .value("content").toArray().at(0).toObject().value("text").toString();
        };
        const auto run = [&](const QString &script) { return call("wp_do", { { "script", script } }); };
        QVERIFY(run("new animation 1280x720").startsWith("ok"));
        QVERIFY(run("ly+ Ball vec\nO 100 100 300 300").startsWith("ok"));
        QVERIFY(run("new webtoon 800x2000").startsWith("ok")); // Without discard, and nothing is lost
        QCOMPARE(w.tabs()->count(), 2);
        const QString list = call("wp_get", { { "what", "projects" } });
        QVERIFY2(list.contains("1 ") && list.contains("animation 1280x720 unsaved") && list.contains("2*"),
            qPrintable(list));
        QVERIFY(run("tab 1").contains("1280x720"));
        QVERIFY(w.document()->scene().findLayer(w.document()->currentLayerUid())->name == "Ball");
        QVERIFY(run("close 1").contains("not saved"));
        QCOMPARE(w.tabs()->count(), 2);
        QVERIFY(run("close 1 discard").startsWith("ok"));
        QCOMPARE(w.tabs()->count(), 1);
        QCOMPARE(w.document()->scene().width, 800);
        QVERIFY(run("tab Nothing").contains("no open project"));
        // In place of the one in front.
        QVERIFY(run("new slides discard").startsWith("ok"));
        QCOMPARE(w.tabs()->count(), 1);
    }
};

QTEST_MAIN(TestTabs)
#include "tst_tabs.moc"
