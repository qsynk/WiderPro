// The start screen: what is made from it, how one comes and goes, and the list
// of recent and lost projects.

#include "agent/Journal.h"
#include "app/ActionManager.h"
#include "app/MainWindow.h"
#include "app/Preferences.h"
#include "app/shell/BarCustomiser.h"
#include "app/shell/QuickBar.h"
#include "app/shell/PageManager.h"
#include "app/shell/PanelHost.h"
#include "app/shell/ToolStrip.h"
#include "app/shell/TopBar.h"
#include "app/welcome/RecentList.h"
#include "app/welcome/StartScreen.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "panels/timeline/TimelinePanel.h"
#include "tools/ToolManager.h"

#include <QAbstractButton>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QLineEdit>
#include <QPushButton>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

using namespace wp;

namespace {

template <class T>
T *named(QWidget *in, const char *name)
{
    return in->findChild<T *>(QString::fromLatin1(name));
}

QString touch(const QTemporaryDir &dir, const char *name)
{
    QFile f(dir.filePath(QString::fromLatin1(name)));
    if (!f.open(QIODevice::WriteOnly))
        return {};
    f.write("x");
    f.close();
    return QFileInfo(f.fileName()).absoluteFilePath();
}

} // namespace

class TestStart : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        // A data folder of its own: other tests leave autosaves in the shared one.
        QCoreApplication::setApplicationName(QStringLiteral("tst_start"));
    }

    void init()
    {
        Preferences *prefs = Preferences::instance();
        prefs->settings().remove(QStringLiteral("start"));
        prefs->clearRecentFiles();
        prefs->settings().remove(QStringLiteral("pages"));
        prefs->settings().remove(QStringLiteral("interface"));
        const QDir data(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
        for (const QString &f : data.entryList({ "Untitled*.autosave" }, QDir::Files))
            QFile::remove(data.filePath(f));
    }

    void everyKindHasItsSizes()
    {
        for (ProjectKind kind : { ProjectKind::Illustration, ProjectKind::Animation, ProjectKind::Webtoon,
                 ProjectKind::Slides }) {
            const auto sizes = scenePresets(kind);
            QVERIFY(sizes.size() > 1);
            QVERIFY(sizes.last().isCustom());
        }
        const ScenePreset webtoon = scenePresets(ProjectKind::Webtoon).first();
        QCOMPARE(webtoon.width, 800);
        QCOMPARE(webtoon.height, 2400);
        QCOMPARE(webtoon.frameCount(), 1);
        QCOMPARE(scenePresets(ProjectKind::Animation).first().frameCount(), 144);
    }

    void fieldsSumsAndOwnSizes()
    {
        StartScreen screen;
        screen.chooseKind(ProjectKind::Animation);
        auto *width = named<QLineEdit>(&screen, "newWidth");
        auto *create = named<QPushButton>(&screen, "createScene");
        width->setText(QStringLiteral("960*2"));
        ScenePreset p;
        QVERIFY(screen.currentSettings(&p));
        QCOMPARE(p.width, 1920);
        width->setText(QStringLiteral("wide"));
        QVERIFY(!create->isEnabled());

        width->setText(QStringLiteral("640"));
        screen.saveAsPreset(QStringLiteral("Small test"));
        QCOMPARE(ownScenePresets().size(), 1);
        QCOMPARE(ownScenePresets().first().width, 640);
        QVERIFY(ownScenePresets().first().kind == ProjectKind::Animation);
        removeOwnScenePreset(QStringLiteral("Small test"));
    }

    void whatWasMadeLastIsChosenNextTime()
    {
        {
            StartScreen screen;
            screen.chooseKind(ProjectKind::Webtoon);
            named<QLineEdit>(&screen, "newHeight")->setText(QStringLiteral("3000"));
            screen.create();
        }
        StartScreen again;
        QVERIFY(again.kind() == ProjectKind::Webtoon);
        ScenePreset p;
        QVERIFY(again.currentSettings(&p));
        QCOMPARE(p.width, 800);
        QCOMPARE(p.height, 3000);
    }

    void eachKindHasItsInterface()
    {
        MainWindow w;
        w.show();
        w.showStart(false);
        auto make = [&w](ProjectKind kind) {
            w.showStart();
            w.startScreen()->chooseKind(kind);
            w.startScreen()->create();
            w.document()->undoStack()->setClean();
        };
        PanelHost *panels = w.panels();
        make(ProjectKind::Illustration);
        QCOMPARE(w.pages()->currentPage(), QStringLiteral("draw"));
        QVERIFY(!panels->isShown("timeline"));
        QVERIFY(panels->isShown("brushes"));
        QVERIFY(panels->isShown("layers"));
        QVERIFY(!w.toolStrip()->toolOf("view").contains("scrub"));
        make(ProjectKind::Animation);
        QCOMPARE(w.pages()->currentPage(), QStringLiteral("animate"));
        QVERIFY(panels->isShown("timeline"));
        make(ProjectKind::Webtoon);
        QCOMPARE(w.pages()->currentPage(), QStringLiteral("webtoon"));
        QVERIFY(panels->isOpen("navigator"));
        QVERIFY(!panels->isShown("timeline"));
        make(ProjectKind::Slides);
        QCOMPARE(w.pages()->currentPage(), QStringLiteral("slides"));
        QVERIFY(!panels->isShown("timeline"));
    }

    void onlyWhatMovesHasATimeline()
    {
        MainWindow w;
        w.show();
        w.showStart(false);
        w.startScreen()->chooseKind(ProjectKind::Illustration);
        w.startScreen()->create();
        PanelHost *panels = w.panels();
        QAction *toggle = panels->toggleAction("timeline");
        for (const char *page : { "draw", "composite", "export" }) {
            w.switchPage(page);
            QVERIFY2(!panels->isOpen("timeline"), page);
            panels->open("timeline");
            QVERIFY2(!panels->isOpen("timeline"), page);
            QVERIFY(!toggle->isEnabled());
        }
        // The workspace with everything has it for every kind.
        w.switchPage("studio");
        QVERIFY(panels->isOpen("timeline"));
        // An animation finds its timeline where it was, also in a workspace
        // that a drawing used meanwhile.
        w.switchPage("composite");
        w.showStart();
        w.startScreen()->chooseKind(ProjectKind::Animation);
        w.startScreen()->create();
        QVERIFY(panels->isShown("timeline"));
        w.switchPage("composite");
        QVERIFY(panels->isOpen("timeline"));
        QVERIFY(toggle->isEnabled());
    }

    void everythingOpensTheStudio()
    {
        MainWindow w;
        w.show();
        w.showStart(false);
        w.startScreen()->chooseEverything();
        w.startScreen()->create();
        QCOMPARE(w.pages()->currentPage(), QStringLiteral("studio"));
        for (const char *panel : { "brushes", "colourwheel", "layers", "onionskin", "effects", "timeline" })
            QVERIFY2(w.panels()->isOpen(panel), panel);
        w.document()->undoStack()->setClean();
        // Not taken as the usual workspace for animation.
        w.showStart();
        w.startScreen()->chooseKind(ProjectKind::Animation);
        w.startScreen()->create();
        QCOMPARE(w.pages()->currentPage(), QStringLiteral("animate"));
    }

    void eachKindHasItsOwnTools()
    {
        MainWindow w;
        w.show();
        w.showStart(false);
        auto make = [&w](ProjectKind kind) {
            w.showStart();
            w.startScreen()->chooseKind(kind);
            w.startScreen()->create();
        };
        auto strip = [&w]() { return w.toolStrip()->customiser()->shownIds(); };
        auto bar = [&w]() { return w.quickBar()->customiser()->shownIds(); };
        make(ProjectKind::Illustration);
        const QStringList drawing = strip();
        QVERIFY(drawing.contains("text") && drawing.contains("balloon")); // Drawings are lettered too
        make(ProjectKind::Slides);
        QVERIFY(strip().contains("text"));
        QVERIFY(strip().contains("shapes"));
        QVERIFY(!strip().contains("fill"));
        QVERIFY(strip() != drawing);
        // What the user adds for one kind stays there.
        w.toolStrip()->customiser()->setHidden("fill", false);
        make(ProjectKind::Animation);
        QVERIFY(!strip().contains("text") && !strip().contains("balloon"));
        make(ProjectKind::Slides);
        QVERIFY(strip().contains("fill"));
        QVERIFY(!bar().contains("actions/mirror"));
        w.switchPage("studio");
        QVERIFY(strip().contains("warp"));
        QVERIFY(bar().contains("actions/mirror"));
        w.toolStrip()->customiser()->setHidden("fill", true);
    }

    void theWorkspacePickedForAKindComesBack()
    {
        MainWindow w;
        w.show();
        w.showStart(false);
        auto make = [&w](ProjectKind kind) {
            w.showStart();
            w.startScreen()->chooseKind(kind);
            w.startScreen()->create();
        };
        make(ProjectKind::Illustration);
        w.switchPage("paint"); // While drawing
        make(ProjectKind::Animation);
        QCOMPARE(w.pages()->currentPage(), QStringLiteral("animate"));
        make(ProjectKind::Illustration);
        QCOMPARE(w.pages()->currentPage(), QStringLiteral("paint"));
    }

    void nothingMovesWhileSomebodyWorks()
    {
        MainWindow w;
        w.show();
        w.showStart(false);
        w.startScreen()->chooseKind(ProjectKind::Illustration);
        w.startScreen()->create();
        w.switchPage("composite");
        w.document()->addLayer(LayerType::Drawing);
        w.document()->addPage(0);
        QCOMPARE(w.pages()->currentPage(), QStringLiteral("composite"));
        // Changing the kind is asked for, so the interface follows.
        ActionManager::instance()->action(QStringLiteral("scene.kind.webtoon"))->trigger();
        QCOMPARE(w.pages()->currentPage(), QStringLiteral("webtoon"));
        w.document()->undoStack()->undo();
        QVERIFY(w.document()->scene().kind == ProjectKind::Illustration);
    }

    void smallWindowsKeepTheCanvas_data()
    {
        QTest::addColumn<QSize>("size");
        QTest::addColumn<int>("kind");
        for (const QSize size : { QSize(1366, 768), QSize(1280, 720) })
            for (int kind = 0; kind < 4; ++kind)
                QTest::addRow("%dx%d %s", size.width(), size.height(),
                    qPrintable(projectKindId(ProjectKind(kind))))
                    << size << kind;
    }

    void smallWindowsKeepTheCanvas()
    {
        QFETCH(QSize, size);
        QFETCH(int, kind);
        MainWindow w;
        w.resize(size);
        w.show();
        w.showStart(false);
        w.startScreen()->chooseKind(ProjectKind(kind));
        w.startScreen()->create();
        QCoreApplication::processEvents();
        QCOMPARE(w.size(), size);
        const QSize room = w.centralWidget()->size(), canvas = w.canvas()->size();
        const double share = double(canvas.width()) * canvas.height() / (double(room.width()) * room.height());
        qDebug() << "canvas share" << share << canvas << room;
        // The timeline takes a little of an animator's canvas.
        QVERIFY(share >= (ProjectKind(kind) == ProjectKind::Animation ? 0.55 : 0.6));
    }

    void enterMakesTheProjectThatWasChosen()
    {
        MainWindow w;
        w.show();
        w.showStart(false);
        StartScreen *screen = w.startScreen();
        QVERIFY(w.isStartShown());
        QVERIFY(!w.canvas()->isVisible()); // The editor is not seen
        QVERIFY(!w.topBar()->isVisible());
        named<QAbstractButton>(screen, "kind-webtoon")->click();
        QTest::keyClick(screen, Qt::Key_Return);
        QVERIFY(!w.isStartShown());
        QVERIFY(w.canvas()->isVisible());
        const Scene &scene = w.document()->scene();
        QVERIFY(scene.kind == ProjectKind::Webtoon);
        QCOMPARE(scene.width, 800);
        QCOMPARE(scene.height, 2400);
        QCOMPARE(scene.frameCount, 1);
        QCOMPARE(scene.timelineName, QStringLiteral("Part 1"));
    }

    void newLeadsToTheStartScreenAndEscapeBack()
    {
        MainWindow w;
        w.show();
        const Scene *before = &w.document()->scene();
        ActionManager::instance()->action(QStringLiteral("file.new"))->trigger();
        QVERIFY(w.isStartShown());
        QTest::keyClick(w.startScreen(), Qt::Key_Escape);
        QVERIFY(!w.isStartShown());
        QCOMPARE(&w.document()->scene(), before); // Nothing was replaced
        w.topBar()->homeButton()->click();
        QVERIFY(w.isStartShown());
        named<QPushButton>(w.startScreen(), "startBack")->click();
        QVERIFY(!w.isStartShown());
    }

    void atTheStartThereIsNoWayBack()
    {
        MainWindow w;
        w.show();
        w.showStart(false);
        QVERIFY(!named<QPushButton>(w.startScreen(), "startBack")->isVisible());
        QTest::keyClick(w.startScreen(), Qt::Key_Escape);
        QVERIFY(w.isStartShown());
    }

    void keysOfTheEditorAreQuietOnTheStartScreen()
    {
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowActive(&w));
        w.tools()->setCurrentTool(QStringLiteral("brush"));
        w.showStart();
        QTest::keyClick(w.startScreen(), Qt::Key_E, Qt::AltModifier);
        QCOMPARE(w.tools()->currentTool()->id(), QStringLiteral("brush"));
    }

    void theTimelineFollowsTheCurrentLayer()
    {
        MainWindow w;
        w.show();
        w.showStart(false);
        w.startScreen()->chooseKind(ProjectKind::Animation);
        w.startScreen()->create();
        Document *doc = w.document();
        const Uid first = doc->currentLayerUid();
        for (int i = 0; i < 30; ++i)
            doc->addLayer(LayerType::Drawing);
        auto *timeline = w.findChild<TimelineView *>();
        QVERIFY(timeline);
        for (const Uid layer : { first, doc->currentLayerUid() }) {
            doc->setCurrentLayer(layer);
            const int row = timeline->rowOfLayer(layer);
            QVERIFY(timeline->gridViewport().contains(timeline->cellCenter(row, 0)));
        }
        doc->undoStack()->setClean();
    }

    void handlesHideWhileAClientDraws()
    {
        MainWindow w;
        w.show();
        w.tools()->setCurrentTool(QStringLiteral("transform"));
        Document *doc = w.document();
        doc->addLayer(LayerType::Drawing);
        const QImage withHandles = w.canvas()->grab().toImage();
        {
            const agent::AgentScope drawing(doc);
        }
        QVERIFY(doc->isAgentDrawing());
        QVERIFY(w.canvas()->grab().toImage() != withHandles);
        QTRY_VERIFY_WITH_TIMEOUT(!doc->isAgentDrawing(), 6000);
        QCOMPARE(w.canvas()->grab().toImage(), withHandles);
        doc->undoStack()->setClean();
    }

    void aDroppedPictureStartsAnIllustrationOfItsSize()
    {
        QTemporaryDir dir;
        QImage picture(320, 200, QImage::Format_ARGB32_Premultiplied);
        picture.fill(Qt::red);
        const QString file = dir.filePath(QStringLiteral("apple.png"));
        QVERIFY(picture.save(file));
        MainWindow w;
        w.show();
        w.showStart(false);
        emit w.startScreen()->filesDropped({ file });
        QVERIFY(!w.isStartShown());
        QVERIFY(w.document()->scene().kind == ProjectKind::Illustration);
        QCOMPARE(w.document()->scene().width, 320);
        QCOMPARE(w.document()->scene().height, 200);
    }

    void recentProjectsSearchPinSortAndRemove()
    {
        QTemporaryDir dir;
        Preferences *prefs = Preferences::instance();
        QStringList files;
        for (const char *name : { "banana.wpro", "apple.wpro", "cherry.wpro" }) {
            files << touch(dir, name);
            prefs->addRecentFile(files.last());
        }
        prefs->addRecentFile(dir.filePath(QStringLiteral("gone.wpro")));
        StartScreen screen;
        RecentList *list = screen.recentList();
        QTRY_VERIFY(!list->loading());
        QCOMPARE(list->shownFiles().size(), 3); // The one that is not there is left out
        list->setSortByName(true);
        QCOMPARE(list->shownFiles(), QStringList({ files[1], files[0], files[2] }));
        list->setPinned(files[2], true);
        QCOMPARE(list->shownFiles().first(), files[2]);
        list->setSearch(QStringLiteral("ban"));
        QCOMPARE(list->shownFiles(), QStringList { files[0] });
        list->setSearch(QString());
        list->removeRecent(files[2]);
        QCOMPARE(list->shownFiles().size(), 2);
        QVERIFY(prefs->pinnedFiles().isEmpty());
        list->setSortByName(false);
    }

    void workThatWasNotClosedProperlyComesFirst()
    {
        QTemporaryDir dir;
        const QString file = touch(dir, "finished.wpro");
        Preferences::instance()->addRecentFile(file);
        // What a program leaves behind when it does not close.
        const QString lost = MainWindow::untitledAutosavePath();
        QDir().mkpath(QFileInfo(lost).absolutePath());
        Document doc;
        doc.scene().width = 555;
        QString error;
        QVERIFY2(io::saveScene(doc.scene(), lost, &error), qPrintable(error));

        MainWindow w;
        w.show();
        w.showStart(false);
        RecentList *list = w.startScreen()->recentList();
        // Also when it is read several times at once.
        for (int i = 0; i < 20; ++i) {
            RecentList other;
            for (int n = 0; n < 4; ++n)
                other.reload();
            list->reload();
            QTRY_VERIFY(!list->loading());
            QCOMPARE(list->shownFiles().size(), 2);
        }
        QVERIFY(list->isRecovery(list->shownFiles().first()));
        emit list->recoverRequested(list->shownFiles().first());
        QVERIFY(!w.isStartShown());
        QCOMPARE(w.document()->scene().width, 555);
        QVERIFY(w.document()->isModified());
        w.document()->undoStack()->setClean();
    }
};

QTEST_MAIN(TestStart)
#include "tst_start.moc"
