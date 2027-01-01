// The list of pages: pictures, going there, order, adding and deleting, and
// that a long project stays smooth.

#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/Pages.h"
#include "core/Scene.h"
#include "panels/pages/PageThumbnails.h"
#include "panels/pages/PagesPanel.h"
#include "tools/ToolManager.h"

#include <QElapsedTimer>
#include <QListView>
#include <QPlainTextEdit>
#include <QTest>
#include <QUndoStack>

using namespace wp;

namespace {

void project(Document &doc, ProjectKind kind, int pagesWanted)
{
    auto scene = Scene::createDefault();
    scene->kind = kind;
    scene->width = 400;
    scene->height = 600;
    doc.resetScene(std::move(scene));
    for (int i = 1; i < pagesWanted; ++i)
        doc.addPage(i - 1);
    doc.goToPage(0);
}

void box(Document &doc, const QRectF &r, const QColor &colour)
{
    const Uid layer = doc.currentLayerUid();
    if (!doc.currentDrawing())
        doc.createDrawing(layer, 0);
    Drawing d = *doc.currentDrawing();
    FillRegion f;
    f.uid = newUid();
    f.path.addRect(r);
    f.color = freeColor(colour);
    d.layer(ArtLayer::Line).fills << f;
    doc.setDrawing(layer, d, "Box");
}

AppContext context(Document &doc, CanvasView *canvas = nullptr)
{
    AppContext ctx;
    ctx.doc = &doc;
    ctx.canvas = canvas;
    return ctx;
}

} // namespace

class TestPagesPanel : public QObject {
    Q_OBJECT
private slots:
    void listsGoesAndReorders()
    {
        Document doc;
        project(doc, ProjectKind::Webtoon, 5);
        PagesPanel panel(context(doc));
        panel.resize(260, 600);
        panel.show();
        QCOMPARE(panel.view()->model()->rowCount(), 5);
        const QStringList start = doc.pages();

        QTest::mouseClick(panel.view()->viewport(), Qt::LeftButton, {},
            panel.view()->visualRect(panel.view()->model()->index(2, 0)).center());
        QCOMPARE(doc.currentPage(), 2);
        QTest::keyClick(panel.view(), Qt::Key_Down);
        QCOMPARE(doc.currentPage(), 3);

        panel.addAfter(1);
        QCOMPARE(doc.pages().size(), 6);
        QCOMPARE(doc.currentPage(), 2);
        QCOMPARE(doc.scene().width, 400); // A new part is as wide
        panel.addAfter(-1);
        QCOMPARE(doc.currentPage(), 0);

        const QStringList seven = doc.pages();
        panel.moveRows({ 0, 2 }, 7);
        QCOMPARE(doc.pages(), QStringList({ seven[1], seven[3], seven[4], seven[5], seven[6], seven[0], seven[2] }));
        QCOMPARE(panel.chosen(), QVector<int>({ 5, 6 }));
        doc.undoStack()->undo(); // One step
        QCOMPARE(doc.pages(), seven);

        panel.duplicate({ 1, 3 });
        QCOMPARE(doc.pages().size(), 9);
        doc.undoStack()->undo();
        QCOMPARE(doc.pages(), seven);

        panel.goTo(0);
        QTest::keyClick(panel.view(), Qt::Key_Delete);
        QCOMPARE(doc.pages().size(), 6);
        panel.remove({ 0, 1, 2, 3, 4, 5 });
        QCOMPARE(doc.pages().size(), 1); // One stays
        doc.undoStack()->undo();
        QCOMPARE(doc.pages().size(), 6);
        Q_UNUSED(start);
    }

    void heightsOfSeveralParts()
    {
        Document doc;
        project(doc, ProjectKind::Webtoon, 4);
        PagesPanel panel(context(doc));
        panel.setHeights({ 1, 2 }, 900);
        QCOMPARE(doc.currentPage(), 0);
        QCOMPARE(pages::find(doc.scene(), doc.pages()[1])->height, 900);
        QCOMPARE(pages::find(doc.scene(), doc.pages()[2])->height, 900);
        QCOMPARE(pages::find(doc.scene(), doc.pages()[3])->height, 600);
        doc.undoStack()->undo();
        QCOMPARE(pages::find(doc.scene(), doc.pages()[1])->height, 600);
    }

    void picturesFollowTheDrawing()
    {
        Document doc;
        project(doc, ProjectKind::Webtoon, 3);
        box(doc, { -200, -300, 400, 600 }, Qt::red);
        PageThumbnails thumbs(&doc);
        const QString first = doc.pages()[0];
        QVERIFY(thumbs.picture(first, { 50, 70 }).isNull()); // Never made while asking
        thumbs.finish();
        QImage img = thumbs.picture(first, { 50, 70 });
        QCOMPARE(img.size(), QSize(47, 70));
        QCOMPARE(img.pixelColor(20, 30), QColor(Qt::red));
        box(doc, { -200, -300, 400, 600 }, Qt::blue);
        thumbs.touch(first);
        thumbs.picture(first, { 50, 70 });
        thumbs.finish();
        QCOMPARE(thumbs.picture(first, { 50, 70 }).pixelColor(20, 30), QColor(Qt::blue));
        // A name that is used again does not show the old page.
        doc.renamePage(0, "Old");
        doc.renamePage(1, first);
        thumbs.picture(first, { 50, 70 });
        thumbs.finish();
        QCOMPARE(thumbs.picture(first, { 50, 70 }).pixelColor(20, 30), QColor(Qt::white));
    }

    void followsTheStripAndShowsNotes()
    {
        Document doc;
        project(doc, ProjectKind::Webtoon, 40);
        CanvasView view(&doc);
        ToolManager tools(&doc, &view);
        view.setToolManager(&tools);
        view.resize(600, 800);
        view.show();
        PagesPanel panel(context(doc, &view));
        panel.resize(260, 500);
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        view.resetView();
        QCOMPARE(panel.inView().first, 0);
        for (int i = 0; i < 20; ++i)
            view.scrollBy(600, false);
        QVERIFY2(panel.inView().first >= 18, qPrintable(QString::number(panel.inView().first)));
        QCOMPARE(doc.currentPage(), 0); // Reading changes nothing
        QVERIFY(panel.view()->visualRect(panel.view()->model()->index(panel.inView().first, 0))
                    .intersects(panel.view()->viewport()->rect()));
        QVERIFY(!panel.notes()->isVisible());

        project(doc, ProjectKind::Slides, 2);
        QVERIFY(panel.notes()->isVisible());
        panel.notes()->setPlainText("Draw a ball");
        QCOMPARE(doc.scene().pageNotes, QString("Draw a ball"));
        panel.goTo(1);
        QVERIFY(panel.notes()->toPlainText().isEmpty());
        panel.goTo(0);
        QCOMPARE(panel.notes()->toPlainText(), QString("Draw a ball"));
    }

    void twoHundredPagesStaySmooth()
    {
        Document doc;
        project(doc, ProjectKind::Webtoon, 200);
        QElapsedTimer t;
        t.start();
        PagesPanel panel(context(doc));
        panel.resize(260, 800);
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        const qint64 open = t.elapsed();
        double worst = 0, all = 0;
        for (int i = 0; i < 200; i += 5) {
            t.restart();
            panel.view()->scrollTo(panel.view()->model()->index(i, 0), QAbstractItemView::PositionAtTop);
            panel.view()->viewport()->repaint();
            const double ms = t.nsecsElapsed() / 1e6;
            worst = std::max(worst, ms);
            all += ms;
        }
        panel.thumbnails()->finish();
        t.restart();
        panel.goTo(150);
        const double go = t.nsecsElapsed() / 1e6;
        qInfo("200 pages: open %lld ms, scroll %.1f ms average, %.1f ms worst, going to a page %.1f ms, "
              "pictures made %d, %lld KB",
            open, all / 40, worst, go, panel.thumbnails()->made(),
            qlonglong(panel.thumbnails()->bytes() / 1024));
        QVERIFY(all / 40 < 60);
        QVERIFY(panel.thumbnails()->made() < 200); // Only what was seen
        QVERIFY(panel.thumbnails()->bytes() <= 12 * 1024 * 1024);
    }
};

QTEST_MAIN(TestPagesPanel)
#include "tst_pages_panel.moc"
