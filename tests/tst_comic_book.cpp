#include "comic/Book.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "io/package/ZipFile.h"
#include "render/Renderer.h"

#include <QFile>
#include <QImage>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>
#include <QXmlStreamReader>

using namespace wp;
using namespace wp::comic;

namespace {

void colour(Document &doc, const QColor &c)
{
    const Uid layer = doc.currentLayerUid();
    Drawing d;
    d.name = "1";
    BitmapCanvas &bc = d.layer(ArtLayer::Line).bitmap;
    bc.setImage(QImage(doc.scene().width, doc.scene().height, QImage::Format_ARGB32_Premultiplied));
    bc.edit().fill(c);
    bc.origin = doc.scene().cameraRect().topLeft();
    doc.setDrawing(layer, d, "Colour");
    doc.exposeDrawing(layer, 0, 0, "1");
}

// Two pages, red and blue.
void prepare(Document &doc)
{
    doc.setProjectKind(ProjectKind::Illustration);
    doc.setSceneSettings(120, 180, 24, 1, Qt::white);
    colour(doc, Qt::red);
    doc.addPage(0);
    colour(doc, Qt::blue);
}

bool wellFormed(const QByteArray &xml)
{
    QXmlStreamReader r(xml);
    while (!r.atEnd())
        r.readNext();
    return !r.hasError();
}

} // namespace

class TestComicBook : public QObject {
    Q_OBJECT
private slots:
    void cbzHasAPicturePerPageAndComesBack()
    {
        Document doc;
        prepare(doc);
        QTemporaryDir dir;
        BookSettings s;
        s.path = dir.filePath("book.cbz");
        s.title = "Test <book>";
        s.rightToLeft = true;
        int written = 0;
        QCOMPARE(writeBook(doc.scene(), s, &written), QString());
        QCOMPARE(written, 2);
        QFile file(s.path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        io::ZipReader zip;
        QVERIFY(zip.open(&file));
        QCOMPARE(zip.names(), QStringList({ "001.png", "002.png", "ComicInfo.xml" }));
        QByteArray data;
        QVERIFY(zip.read("002.png", &data));
        const QImage second = QImage::fromData(data);
        QCOMPARE(second.size(), QSize(120, 180));
        QCOMPARE(second.pixelColor(60, 90), QColor(Qt::blue));
        QVERIFY(zip.read("ComicInfo.xml", &data));
        QVERIFY(wellFormed(data));
        QVERIFY(data.contains("YesAndRightToLeft"));

        Document other;
        other.setSceneSettings(300, 300, 24, 1, Qt::white);
        int pages = 0;
        QCOMPARE(readBook(other, s.path, &pages), QString());
        QCOMPARE(pages, 2);
        QCOMPARE(other.pages().size(), 2);
        QCOMPARE(other.scene().width, 120);
        QCOMPARE(Renderer::renderFrame(other.scene(), 0).pixelColor(60, 90), QColor(Qt::blue));
        other.goToPage(0);
        QCOMPARE(Renderer::renderFrame(other.scene(), 0).pixelColor(60, 90), QColor(Qt::red));
        other.undoStack()->undo(); // The leafing
        other.undoStack()->undo(); // The import, in one
        QCOMPARE(other.pages().size(), 1);
        QCOMPARE(other.scene().width, 300);
    }

    void epubHasFixedPages()
    {
        Document doc;
        prepare(doc);
        QTemporaryDir dir;
        BookSettings s;
        s.epub = true;
        s.jpeg = true;
        s.rightToLeft = true;
        s.title = "A & B";
        s.path = dir.filePath("book.epub");
        QCOMPARE(writeBook(doc.scene(), s), QString());
        QFile file(s.path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        // Readers look for these very bytes at the start.
        QCOMPARE(file.peek(58).mid(30), QByteArray("mimetypeapplication/epub+zip"));
        io::ZipReader zip;
        QVERIFY(zip.open(&file));
        for (const QString &name : { "META-INF/container.xml", "OEBPS/content.opf", "OEBPS/nav.xhtml",
                 "OEBPS/p001.xhtml", "OEBPS/p002.xhtml" }) {
            QByteArray data;
            QVERIFY2(zip.read(name, &data), qPrintable(name));
            QVERIFY2(wellFormed(data), qPrintable(name));
        }
        QByteArray opf;
        QVERIFY(zip.read("OEBPS/content.opf", &opf));
        QVERIFY(opf.contains("pre-paginated"));
        QVERIFY(opf.contains("page-progression-direction=\"rtl\""));
        QVERIFY(zip.contains("OEBPS/images/002.jpg"));
    }

    void aBrokenFileLeavesTheProjectAlone()
    {
        Document doc;
        QTemporaryDir dir;
        QFile bad(dir.filePath("bad.cbz"));
        QVERIFY(bad.open(QIODevice::WriteOnly));
        {
            io::ZipWriter zip(&bad);
            QImage ok(10, 10, QImage::Format_RGB32);
            ok.fill(Qt::green);
            QTemporaryDir other;
            QVERIFY(ok.save(other.filePath("a.png")));
            QFile png(other.filePath("a.png"));
            QVERIFY(png.open(QIODevice::ReadOnly));
            QVERIFY(zip.add("1.png", png.readAll()));
            QVERIFY(zip.add("2.png", "not a picture"));
            QVERIFY(zip.finish());
        }
        bad.close();
        const int width = doc.scene().width;
        QVERIFY(!readBook(doc, bad.fileName()).isEmpty());
        QCOMPARE(doc.pages().size(), 1);
        QCOMPARE(doc.scene().width, width);
        QVERIFY(!readBook(doc, dir.filePath("none.cbz")).isEmpty());
    }
};

QTEST_MAIN(TestComicBook)
#include "tst_comic_book.moc"
