// The webtoon strip written out: pictures of a height, no seams, cuts beside
// drawings, and little memory for a long one.

#include "core/Document.h"
#include "core/Scene.h"
#include "io/export/PageExport.h"

#include <QElapsedTimer>
#include <QFile>
#include <QImageReader>
#include <QTemporaryDir>
#include <QTest>

using namespace wp;

namespace {

void strip(Document &doc, int parts, int w, int h)
{
    auto scene = Scene::createDefault();
    scene->kind = ProjectKind::Webtoon;
    scene->width = w;
    scene->height = h;
    doc.resetScene(std::move(scene));
    for (int i = 1; i < parts; ++i)
        doc.addPage(i - 1);
}

// A box on the edited part; `r` counts from its upper left corner.
void box(Document &doc, const QRectF &r, const QColor &colour)
{
    const Uid layer = doc.currentLayerUid();
    if (!doc.currentDrawing())
        doc.createDrawing(layer, 0);
    Drawing d = *doc.currentDrawing();
    FillRegion f;
    f.uid = newUid();
    f.path.addRect(r.translated(-doc.scene().width / 2.0, -doc.scene().height / 2.0));
    f.color = freeColor(colour);
    d.layer(ArtLayer::Line).fills << f;
    doc.setDrawing(layer, d, "Box");
}

io::StripResult write(Document &doc, const io::StripSettings &s)
{
    const std::atomic<bool> go { false };
    return io::exportStrip(io::snapshotPages(doc.scene()), s, go);
}

qint64 status(const char *key)
{
    QFile f("/proc/self/status");
    if (!f.open(QIODevice::ReadOnly))
        return -1;
    for (const QByteArray &line : f.readAll().split('\n'))
        if (line.startsWith(key))
            return line.mid(int(qstrlen(key)) + 1).trimmed().split(' ').first().toLongLong();
    return -1;
}

} // namespace

class TestPagesExport : public QObject {
    Q_OBJECT
private slots:
    void picturesOfOneHeightWithoutSeams()
    {
        QTemporaryDir dir;
        Document doc;
        strip(doc, 3, 400, 500);
        doc.goToPage(0);
        box(doc, { 100, 450, 40, 100 }, Qt::black); // Over into the second part
        doc.goToPage(1);
        box(doc, { 300, -30, 40, 60 }, Qt::red); // Over into the first
        io::StripSettings s;
        s.sliceHeight = 600;
        s.quietCuts = false;
        s.path = dir.filePath("a.png");
        const auto r = write(doc, s);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.files.size(), 3);
        QVERIFY(r.files[0].endsWith("a_001.png"));
        const QImage a(r.files[0]), b(r.files[1]), c(r.files[2]);
        QCOMPARE(a.size(), QSize(400, 600));
        QCOMPARE(c.size(), QSize(400, 300));
        // The lines over the edges are whole: across the part edge and the cut.
        for (int y = 452; y < 548; ++y)
            QCOMPARE(a.pixelColor(120, y), QColor(Qt::black));
        for (int y = 472; y < 528; ++y)
            QCOMPARE(a.pixelColor(320, y), QColor(Qt::red));
        QCOMPARE(a.pixelColor(10, 500), QColor(Qt::white));
    }

    void cutsGoBesideTheDrawings()
    {
        Document doc;
        strip(doc, 2, 300, 1000);
        doc.goToPage(0);
        box(doc, { 50, 500, 100, 200 }, Qt::black); // Where a cut would fall
        const io::StripPicture picture(io::snapshotPages(doc.scene()), 1.0);
        QCOMPARE(io::stripCuts(picture, 600, false, 300).value(1), 600);
        const auto cuts = io::stripCuts(picture, 600, true, 300);
        QVERIFY2(cuts[1] < 500 && cuts[1] > 470, qPrintable(QString::number(cuts[1])));
        for (int i = 1; i < cuts.size(); ++i)
            QVERIFY(cuts[i] - cuts[i - 1] <= 600);
        // Nowhere quiet: cut where asked.
        box(doc, { 0, 0, 20, 900 }, Qt::black);
        const io::StripPicture busy(io::snapshotPages(doc.scene()), 1.0);
        QCOMPARE(io::stripCuts(busy, 600, true, 300).value(1), 600);
    }

    void longPictureJpegPdfAndScale()
    {
        QTemporaryDir dir;
        Document doc;
        strip(doc, 3, 400, 500);
        box(doc, { 0, 0, 200, 200 }, Qt::blue);
        io::StripSettings s;
        s.sliceHeight = 0;
        s.scale = 0.5;
        s.format = io::StripSettings::Format::Jpeg;
        s.path = dir.filePath("long.jpg");
        auto r = write(doc, s);
        QVERIFY2(r.ok, qPrintable(r.error));
        const QImage img(r.files.value(0));
        QCOMPARE(img.size(), QSize(200, 750));
        QVERIFY(img.pixelColor(20, 520).blue() > 200 && img.pixelColor(20, 520).red() < 40);

        s.format = io::StripSettings::Format::Pdf;
        s.sliceHeight = 640;
        s.path = dir.filePath("a.pdf");
        r = write(doc, s);
        QVERIFY2(r.ok, qPrintable(r.error));
        QFile pdf(s.path);
        QVERIFY(pdf.open(QIODevice::ReadOnly));
        const QByteArray bytes = pdf.readAll();
        QVERIFY(bytes.startsWith("%PDF"));
        QCOMPARE(bytes.count("/Type /Page\n"), 2);

        // Too long for one picture: says so and writes nothing.
        s.format = io::StripSettings::Format::Png;
        s.sliceHeight = 0;
        s.scale = 40;
        s.path = dir.filePath("no.png");
        r = write(doc, s);
        QVERIFY(!r.ok && !r.error.isEmpty());
        QVERIFY(!QFile::exists(s.path));
    }

    void cancelStops()
    {
        QTemporaryDir dir;
        Document doc;
        strip(doc, 20, 400, 600);
        io::StripSettings s;
        s.path = dir.filePath("a.png");
        s.threads = 1;
        std::atomic<bool> stop { false };
        const auto r = io::exportStrip(io::snapshotPages(doc.scene()), s, stop, [&](int done, int) {
            if (done == 2)
                stop = true;
        });
        QVERIFY(r.cancelled && !r.ok);
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files).size(), 2);
    }

    void twoHundredPartsNeedLittleMemory()
    {
        QTemporaryDir dir;
        Document doc;
        strip(doc, 200, 800, 2400);
        for (int i = 0; i < 200; ++i) {
            doc.goToPage(i);
            for (int k = 0; k < 12; ++k)
                box(doc, { 40.0 + k * 55, 100.0 + k * 180, 60, 90 }, QColor::fromHsv(k * 30, 200, 200));
        }
        const auto pages = io::snapshotPages(doc.scene());
        QFile reset("/proc/self/clear_refs");
        if (reset.open(QIODevice::WriteOnly))
            reset.write("5");
        reset.close();
        const qint64 before = status("VmRSS:");
        io::StripSettings s;
        s.path = dir.filePath("a.png");
        const std::atomic<bool> go { false };
        QElapsedTimer t;
        t.start();
        const auto r = io::exportStrip(pages, s, go);
        QVERIFY2(r.ok, qPrintable(r.error));
        const qint64 peak = status("VmHWM:");
        qInfo("200 parts of 800x2400: %lld ms, %d pictures, peak %lld MB above %lld MB",
            qlonglong(t.elapsed()), int(r.files.size()), qlonglong((peak - before) / 1024), qlonglong(before / 1024));
        int rows = 0;
        for (const QString &f : r.files) {
            const int h = QImageReader(f).size().height();
            QVERIFY(h <= 1280);
            rows += h;
        }
        QCOMPARE(rows, 200 * 2400);
        if (before > 0)
            QVERIFY((peak - before) / 1024 < 300);
    }
};

QTEST_MAIN(TestPagesExport)
#include "tst_pages_export.moc"
