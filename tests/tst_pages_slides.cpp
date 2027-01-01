// Slides: presenting them without changing the project, writing them out, and
// the pieces tutorials are made of.

#include "app/present/PresentWindow.h"
#include "app/present/SlideBlocks.h"
#include "core/Document.h"
#include "core/Pages.h"
#include "core/Scene.h"
#include "io/ProjectIO.h"
#include "io/export/ExportWriters.h"
#include "io/export/PageExport.h"
#include "io/export/SlideExport.h"

#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

using namespace wp;

namespace {

void slides(Document &doc, int count)
{
    auto scene = Scene::createDefault();
    scene->kind = ProjectKind::Slides;
    scene->width = 640;
    scene->height = 360;
    scene->setFrameCount(24);
    doc.resetScene(std::move(scene));
    for (int i = 1; i < count; ++i)
        doc.addPage(i - 1);
    doc.goToPage(0);
}

void box(Document &doc, const QColor &colour, int frame = 0, const QString &name = "Box", double x = -100)
{
    const Uid layer = doc.currentLayerUid();
    doc.setCurrentFrame(frame);
    if (!doc.currentDrawing())
        doc.createDrawing(layer, frame);
    Drawing d = *doc.currentDrawing();
    FillRegion f;
    f.uid = newUid();
    f.path.addRect(x, -100, 200, 200);
    f.color = freeColor(colour);
    d.layer(ArtLayer::Line).fills = { f };
    doc.setDrawing(layer, d, name);
    doc.setCurrentFrame(0);
}

const FillRegion *textOf(const Document &doc, const QString &text)
{
    const FillRegion *found = nullptr;
    for (const Layer *l : doc.scene().drawingLayers())
        if (const Drawing *d = l->drawingAt(0))
            for (const FillRegion &f : d->layer(ArtLayer::Line).fills)
                if (f.textSource.value("text").toString() == text)
                    found = &f;
    return found;
}

} // namespace

class TestPagesSlides : public QObject {
    Q_OBJECT
private slots:
    void presentingChangesNothing()
    {
        Document doc;
        slides(doc, 3);
        box(doc, Qt::red);
        doc.goToPage(1);
        box(doc, Qt::blue);
        const int steps = doc.undoStack()->count();
        const quint64 serial = doc.editSerial();
        PresentWindow show(io::snapshotPages(doc.scene()), 0);
        show.resize(640, 360);
        show.QWidget::show();
        QVERIFY(QTest::qWaitForWindowExposed(&show));
        const auto colour = [&] { return show.grab().toImage().pixelColor(320, 180); };
        QCOMPARE(colour(), QColor(Qt::red));
        QTest::keyClick(&show, Qt::Key_Right);
        QCOMPARE(show.current(), 1);
        QCOMPARE(colour(), QColor(Qt::blue));
        QTest::keyClick(&show, Qt::Key_Space);
        QTest::keyClick(&show, Qt::Key_Space); // The last one stays
        QCOMPARE(show.current(), 2);
        QTest::keyClick(&show, Qt::Key_Left);
        QCOMPARE(show.current(), 1);
        // A click goes on, a swipe goes either way.
        QTest::mouseClick(&show, Qt::LeftButton, {}, { 300, 100 });
        QCOMPARE(show.current(), 2);
        QTest::mousePress(&show, Qt::LeftButton, {}, { 100, 100 });
        QTest::mouseRelease(&show, Qt::LeftButton, {}, { 400, 110 });
        QCOMPARE(show.current(), 1);
        QTest::mousePress(&show, Qt::LeftButton, {}, { 400, 100 });
        QTest::mouseRelease(&show, Qt::LeftButton, {}, { 100, 110 });
        QCOMPARE(show.current(), 2);
        // The pen marks the screen only, and each slide keeps its marks.
        QTest::keyClick(&show, Qt::Key_P);
        QTest::mousePress(&show, Qt::LeftButton, {}, { 100, 100 });
        QTest::mouseMove(&show, { 200, 100 });
        QMouseEvent move(QEvent::MouseMove, QPointF(300, 100), QPointF(300, 100), Qt::NoButton, Qt::LeftButton, {});
        QCoreApplication::sendEvent(&show, &move);
        QTest::mouseRelease(&show, Qt::LeftButton, {}, { 300, 100 });
        QCOMPARE(show.current(), 2);
        QCOMPARE(show.drawing().size(), 1);
        QVERIFY(show.grab().toImage().pixelColor(200, 100).red() > 200);
        QVERIFY(show.grab().toImage().pixelColor(200, 100).green() < 80);
        QTest::keyClick(&show, Qt::Key_Left);
        QVERIFY(show.drawing().isEmpty());
        QTest::keyClick(&show, Qt::Key_Right);
        QCOMPARE(show.drawing().size(), 1);
        QTest::keyClick(&show, Qt::Key_E);
        QVERIFY(show.drawing().isEmpty());
        QTest::keyClick(&show, Qt::Key_Escape);
        QVERIFY(!show.isVisible());
        QCOMPARE(doc.undoStack()->count(), steps);
        QCOMPARE(doc.editSerial(), serial);
    }

    void aMovingSlidePlays()
    {
        Document doc;
        slides(doc, 2);
        box(doc, Qt::red, 0, "1");
        box(doc, Qt::green, 12, "2");
        QVERIFY(io::slideMoves(doc.scene()));
        PresentWindow show(io::snapshotPages(doc.scene()), 0);
        show.resize(640, 360);
        show.QWidget::show();
        QVERIFY(show.isPlaying());
        QTRY_VERIFY_WITH_TIMEOUT(show.playingFrame() >= 12, 3000);
        QCOMPARE(show.grab().toImage().pixelColor(320, 180).green(), 255);
        show.next();
        QVERIFY(!show.isPlaying());
    }

    void blocksAreEditableObjects()
    {
        Document doc;
        slides(doc, 1);
        const int layers = int(doc.scene().drawingLayers().size());
        const int steps = doc.undoStack()->count();
        slideblocks::addStep(doc);
        QCOMPARE(doc.undoStack()->count(), steps + 1);
        slideblocks::addStep(doc);
        QVERIFY(textOf(doc, "1") && textOf(doc, "2"));
        slideblocks::addArrow(doc);
        slideblocks::addCaption(doc);
        slideblocks::addDivider(doc);
        QVERIFY(textOf(doc, "Caption") && textOf(doc, "Before") && textOf(doc, "After"));
        QCOMPARE(int(doc.scene().drawingLayers().size()), layers + 5);
        QVERIFY(textOf(doc, "Before")->path.boundingRect().center().x() < 0);
        QVERIFY(textOf(doc, "After")->path.boundingRect().center().x() > 0);
        while (doc.undoStack()->count() && doc.undoStack()->index() > steps)
            doc.undoStack()->undo();
        QCOMPARE(int(doc.scene().drawingLayers().size()), layers);
    }

    void writesPdfPicturesAndKeepsTimes()
    {
        QTemporaryDir dir;
        Document doc;
        slides(doc, 3);
        box(doc, Qt::red);
        doc.setPageNotes("Start with a circle");
        doc.setPageSeconds(2);
        QString why;
        QVERIFY(io::saveScene(doc.scene(), dir.filePath("a.wpro"), &why));
        auto back = io::loadScene(dir.filePath("a.wpro"), &why);
        QCOMPARE(back->pageSeconds, 2.0);
        const auto pages = io::snapshotPages(doc.scene());

        const auto pdf = [&](const QString &name, bool notes) {
            const QString path = dir.filePath(name);
            QString error;
            if (!io::exportSlidesPdf(pages, path, notes, &error))
                qWarning() << error;
            QFile f(path);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        const QByteArray plain = pdf("a.pdf", false), noted = pdf("b.pdf", true);
        QCOMPARE(plain.count("/Type /Page\n"), 3);
        QVERIFY(!plain.contains("/Subtype /Image")); // Shapes, not pixels
        QVERIFY(noted.contains("/Font"));

        QStringList files;
        QVERIFY(io::exportSlidePictures(pages, dir.filePath("s.png"), &files, &why));
        QCOMPARE(files.size(), 3);
        QCOMPARE(QImage(files[0]).pixelColor(320, 180), QColor(Qt::red));

        io::SlideReel reel(pages, 4, 10);
        QCOMPARE(reel.frameCount(), 20 + 40 + 40);
        QCOMPARE(reel.slideAt(19), 0);
        QCOMPARE(reel.slideAt(20), 1);
        QCOMPARE(reel.frame(0).pixelColor(320, 180), QColor(Qt::red));
        QCOMPARE(reel.frame(25).pixelColor(320, 180), QColor(Qt::white));
    }

    void video()
    {
        QTemporaryDir dir;
        Document doc;
        slides(doc, 2);
        const std::atomic<bool> go { false };
        QString why;
        const bool ok = io::exportSlidesVideo(
            io::snapshotPages(doc.scene()), dir.filePath("a.mp4"), 1, 12, go, {}, &why);
        if (io::findFfmpeg().isEmpty()) {
            QVERIFY(!ok && why.contains("FFmpeg"));
            QSKIP("FFmpeg is not installed: the video itself is not checked here.");
        }
        QVERIFY2(ok, qPrintable(why));
        QVERIFY(QFile(dir.filePath("a.mp4")).size() > 500);
    }
};

QTEST_MAIN(TestPagesSlides)
#include "tst_pages_slides.moc"
