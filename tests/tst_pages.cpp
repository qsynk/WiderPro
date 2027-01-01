// Projects with several pages: order, undo, files, and the endless strip.

#include "canvas/CanvasView.h"
#include "canvas/PagePictures.h"
#include "core/Document.h"
#include "core/Pages.h"
#include "io/ProjectIO.h"
#include "render/Renderer.h"
#include "tools/ToolManager.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>
#include <QWheelEvent>

using namespace wp;

namespace {

void paper(Document &doc, const QColor &colour)
{
    const Scene &s = doc.scene();
    doc.setSceneSettings(s.width, s.height, s.fps, s.frameCount, colour);
}

void startWebtoon(Document &doc)
{
    auto scene = Scene::createDefault();
    scene->kind = ProjectKind::Webtoon;
    scene->width = 400;
    scene->height = 600;
    doc.resetScene(std::move(scene));
}

// A filled box on the edited page, in its stage coordinates.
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

// The view at rest, with all pictures of the pages around.
QImage settled(CanvasView &view)
{
    view.grab();
    view.pagePictures()->finish();
    QTest::qWait(200);
    return view.grab().toImage();
}

} // namespace

class TestPages : public QObject {
    Q_OBJECT
private slots:
    void addMoveRenameRemove()
    {
        Document doc;
        startWebtoon(doc);
        QCOMPARE(doc.pages().size(), 1);
        QVERIFY(doc.addPage(0));
        QVERIFY(doc.addPage(1));
        QCOMPARE(doc.pages().size(), 3);
        QCOMPARE(doc.currentPage(), 2);
        QVERIFY(doc.addPage(-1)); // In front of all
        QCOMPARE(doc.currentPage(), 0);
        const QStringList four = doc.pages();
        QVERIFY(doc.movePage(0, 3));
        QCOMPARE(doc.pages().last(), four.first());
        QCOMPARE(doc.currentPage(), 3);
        QVERIFY(doc.renamePage(1, "Market"));
        QCOMPARE(doc.pages()[1], QString("Market"));
        QCOMPARE(doc.currentPage(), 3);
        QVERIFY(!doc.renamePage(2, "Market"));
        QVERIFY(doc.removePage(3)); // The edited one: goes to its neighbour
        QCOMPARE(doc.pages().size(), 3);
        QCOMPARE(doc.currentPage(), 2);
        // All of it can be taken back and done again.
        const QStringList end = doc.pages();
        while (doc.undoStack()->canUndo())
            doc.undoStack()->undo();
        QCOMPARE(doc.pages().size(), 1);
        while (doc.undoStack()->canRedo())
            doc.undoStack()->redo();
        QCOMPARE(doc.pages(), end);
        while (doc.pages().size() > 1)
            QVERIFY(doc.removePage(0));
        QVERIFY(!doc.removePage(0)); // One stays
    }

    void leafingIsOneStep()
    {
        Document doc;
        startWebtoon(doc);
        for (int i = 0; i < 3; ++i)
            doc.addPage(i);
        QSignalSpy replaced(&doc, &Document::projectReplaced);
        const int steps = doc.undoStack()->count();
        for (const int i : { 0, 1, 2, 1 })
            QVERIFY(doc.goToPage(i));
        QCOMPARE(doc.undoStack()->count(), steps + 1);
        doc.undoStack()->undo();
        QCOMPARE(doc.currentPage(), 3);
        QCOMPARE(replaced.count(), 0); // Recordings and connections go on
    }

    void drawingsStayOnTheirPage()
    {
        Document doc;
        startWebtoon(doc);
        box(doc, { -50, -50, 100, 100 }, Qt::red);
        doc.addPage(0);
        QVERIFY(!doc.currentDrawing());
        box(doc, { -50, -50, 100, 100 }, Qt::blue);
        doc.goToPage(0);
        QCOMPARE(Renderer::renderFrame(doc.scene(), 0).pixelColor(200, 300), QColor(Qt::red));
        doc.goToPage(1);
        QCOMPARE(Renderer::renderFrame(doc.scene(), 0).pixelColor(200, 300), QColor(Qt::blue));
        doc.addPage(1, true);
        QCOMPARE(Renderer::renderFrame(doc.scene(), 0).pixelColor(200, 300), QColor(Qt::blue));
        QCOMPARE(doc.currentPage(), 2);
    }

    void filesKeepPages()
    {
        QTemporaryDir dir;
        Document doc;
        startWebtoon(doc);
        doc.addPage(0);
        doc.addPage(0);
        doc.setPageNotes("Start with the eyes");
        const QString path = dir.filePath("a.wpro");
        QString why;
        QVERIFY2(io::saveScene(doc.scene(), path, &why), qPrintable(why));
        auto back = io::loadScene(path, &why);
        QVERIFY2(back, qPrintable(why));
        QCOMPARE(back->kind, ProjectKind::Webtoon);
        QCOMPARE(pages::names(*back), doc.pages());
        QCOMPARE(back->timelineName, doc.scene().timelineName);
        QCOMPARE(back->pageNotes, QString("Start with the eyes"));
    }

    void paperGrowsBelow()
    {
        Document doc;
        startWebtoon(doc);
        box(doc, { -200, -300, 50, 50 }, Qt::red); // The upper left corner
        doc.addPage(0);
        doc.goToPage(0);
        const double next = pages::strip(doc.scene())[1].rect.top();
        QVERIFY(doc.setPageHeight(900));
        const QImage img = Renderer::renderFrame(doc.scene(), 0);
        QCOMPARE(img.size(), QSize(400, 900));
        QCOMPARE(img.pixelColor(10, 10), QColor(Qt::red)); // Stays at the top
        QCOMPARE(pages::strip(doc.scene())[1].rect.top(), next + 300);
        doc.undoStack()->undo();
        QCOMPARE(Renderer::renderFrame(doc.scene(), 0).size(), QSize(400, 600));
    }

    // ---- On the canvas ----

    void stripIsSeamlessAndFollowsThePen()
    {
        Document doc;
        startWebtoon(doc);
        paper(doc, QColor("#ffeeee"));
        doc.addPage(0);
        paper(doc, QColor("#eeeeff"));
        box(doc, { -100, -200, 200, 100 }, Qt::blue);
        doc.goToPage(0);
        CanvasView view(&doc);
        ToolManager tools(&doc, &view);
        view.setToolManager(&tools);
        view.resize(600, 800);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        view.resetView();
        QCOMPARE(view.zoom(), 1.0);
        QImage img = settled(view);
        const auto at = [&](double x, double y) { return img.pixelColor(QPoint(int(x), int(y)) * img.devicePixelRatio()); };
        QCOMPARE(at(300, 300), QColor("#ffeeee"));
        QCOMPARE(at(300, 24 + 595), QColor("#ffeeee"));
        QCOMPARE(at(300, 24 + 605), QColor("#eeeeff")); // The next page follows at once
        QCOMPARE(at(300, 24 + 600 + 150), QColor(Qt::blue));
        QVERIFY(at(50, 300) != QColor("#ffeeee"));

        // A press on the second page edits it, and nothing moves on screen.
        tools.setCurrentTool("pencil");
        QTest::mousePress(&view, Qt::LeftButton, {}, { 300, 24 + 700 });
        QTest::mouseRelease(&view, Qt::LeftButton, {}, { 300, 24 + 700 });
        QCOMPARE(doc.currentPage(), 1);
        img = settled(view);
        QCOMPARE(at(300, 24 + 300), QColor("#ffeeee"));
        QCOMPARE(at(300, 24 + 595), QColor("#ffeeee"));
        QCOMPARE(at(220, 24 + 600 + 150), QColor(Qt::blue));
    }

    void noHairLineBetweenParts()
    {
        Document doc;
        startWebtoon(doc);
        for (int i = 0; i < 3; ++i) {
            if (i)
                doc.addPage(i - 1);
            // Art that covers the white paper up to its edges.
            box(doc, { -200, -300, 400, 600 }, QColor("#305070"));
        }
        doc.goToPage(1);
        CanvasView view(&doc);
        ToolManager tools(&doc, &view);
        view.setToolManager(&tools);
        view.resize(600, 900);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        view.resetView();
        for (const double zoom : { 1.0, 0.77, 0.5, 0.31 })
            for (const double shift : { 0.0, 0.3, 0.63 }) {
                view.setZoom(zoom);
                view.scrollBy(view.mapToView(pages::strip(doc.scene())[1].rect.center()).y() - 450 + shift, false);
                const QImage img = settled(view);
                const auto strip = pages::strip(doc.scene());
                for (const double edge : { strip[1].rect.top(), strip[1].rect.bottom() }) {
                    const int y = int(view.mapToView({ 0, edge }).y());
                    for (int at = std::max(2, y - 3); at < std::min(img.height() - 2, y + 4); ++at)
                        QVERIFY2(std::abs(img.pixelColor(300, at).red() - 0x30) < 12,
                            qPrintable(QString("zoom %1 shift %2 row %3 of %4: %5").arg(zoom).arg(shift).arg(at).arg(y).arg(img.pixelColor(300, at).name())));
                }
            }
    }

    void wheelScrollsToTheEndAndAddsAPart()
    {
        Document doc;
        startWebtoon(doc);
        for (int i = 0; i < 9; ++i)
            doc.addPage(i);
        doc.goToPage(0);
        CanvasView view(&doc);
        ToolManager tools(&doc, &view);
        view.setToolManager(&tools);
        view.resize(600, 800);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        view.resetView();
        const double zoom = view.zoom();
        const double before = view.mapToView({ 0, 0 }).y();
        QWheelEvent down(QPointF(300, 300), view.mapToGlobal(QPointF(300, 300)), {}, { 0, -120 }, Qt::NoButton, {}, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&view, &down);
        QTRY_VERIFY(view.mapToView({ 0, 0 }).y() < before - 130);
        QCOMPARE(view.zoom(), zoom);
        QCOMPARE(doc.currentPage(), 0); // Reading changes nothing
        // To the end and not beyond it.
        for (int i = 0; i < 200; ++i)
            view.scrollBy(500, false);
        const double end = view.mapToView(pages::strip(doc.scene()).last().rect.bottomLeft()).y();
        QVERIFY2(end > 300 && end < 500, qPrintable(QString::number(end)));
        QTest::mouseClick(&view, Qt::LeftButton, {}, QPoint(300, int(end) + 30));
        QCOMPARE(doc.pages().size(), 11);
        QCOMPARE(doc.currentPage(), 10);
        // Pictures of a long strip stay within their limit.
        QVERIFY(view.pagePictures()->bytes() < 170 * 1024 * 1024);
    }
};

QTEST_MAIN(TestPages)
#include "tst_pages.moc"
