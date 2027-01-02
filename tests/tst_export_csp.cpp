// Video import, per-cel numbered export, TGA, background export, review package and studio spec
// checker (roadmap G67, G68, G83, G188, G184, G183).

#include "app/CommandRegistry.h"
#include "app/Preferences.h"
#include "core/Document.h"
#include "io/export/AtomicFile.h"
#include "io/export/BackgroundExport.h"
#include "io/export/CelExport.h"
#include "io/export/ExportWriters.h"
#include "io/export/TgaWriter.h"
#include "io/import/VideoImport.h"
#include "io/package/ZipFile.h"
#include "io/review/ReviewPackage.h"
#include "io/spec/SpecCheck.h"
#include "io/spec/SpecCheckDialog.h"
#include "render/Renderer.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>
#include <QUndoStack>

#include <atomic>

using namespace wp;

namespace {

QImage filled(int w, int h, QRgb c)
{
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    img.fill(c);
    return img;
}

// A document with no layers.
void resetDoc(Document &doc, int w = 100, int h = 60, int frames = 6, double fps = 24.0)
{
    auto sc = Scene::createDefault();
    sc->root->children.clear();
    sc->width = w;
    sc->height = h;
    sc->fps = fps;
    sc->setFrameCount(frames);
    doc.resetScene(std::move(sc));
}

// A bitmap layer: `exposure` lists the drawing name per frame ("" = empty); each distinct drawing
// is a size x size square of `colour` centred on the stage origin.
Layer *addCelLayer(Document &doc, const QString &name, const QStringList &exposure,
    QRgb colour = qRgb(255, 0, 0), int size = 40)
{
    Layer *l = doc.addLayer(LayerType::Drawing, name);
    QVector<QString> exp;
    QSet<QString> made;
    for (const QString &n : exposure) {
        exp.push_back(n);
        if (n.isEmpty() || made.contains(n))
            continue;
        made.insert(n);
        Drawing d;
        d.name = n;
        BitmapCanvas &bc = d.layer(ArtLayer::Colour).bitmap;
        bc.setImage(filled(size, size, colour));
        bc.origin = QPointF(-size / 2.0, -size / 2.0);
        bc.scale = 1.0;
        doc.setDrawing(l->uid, d, QStringLiteral("t"));
    }
    doc.setExposure(l->uid, exp, QStringLiteral("t"));
    return l;
}

QRgb pixel(const QImage &img, int x, int y)
{
    return img.convertToFormat(QImage::Format_ARGB32).pixel(x, y);
}

bool nearRgb(QRgb a, QRgb b, int tol)
{
    return std::abs(qRed(a) - qRed(b)) <= tol && std::abs(qGreen(a) - qGreen(b)) <= tol
        && std::abs(qBlue(a) - qBlue(b)) <= tol;
}

QStringList filesIn(const QString &dir, const QString &filter = QStringLiteral("*"))
{
    return QDir(dir).entryList({ filter }, QDir::Files, QDir::Name);
}

// Generates a 1 s, 10 fps, 64x48 video: 5 red frames then 5 blue frames (lossless FFV1).
QString makeVideo(const QString &dir)
{
    const QString ffmpeg = io::findFfmpeg();
    if (ffmpeg.isEmpty())
        return {};
    const QString out = QDir(dir).filePath(QStringLiteral("clip.mkv"));
    QProcess p;
    p.start(ffmpeg,
        { "-y", "-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i",
            "color=c=red:s=64x48:r=10:d=0.5", "-f", "lavfi", "-i", "color=c=blue:s=64x48:r=10:d=0.5",
            "-filter_complex", "[0][1]concat=n=2:v=1:a=0,format=yuv444p", "-c:v", "ffv1", out });
    if (!p.waitForFinished(60000) || p.exitCode() != 0 || !QFileInfo::exists(out))
        return {};
    return out;
}

} // namespace

class TestExportCsp : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    // ---- G83 TGA ---------------------------------------------------------------

    void tgaHeaderAndPixelBytes()
    {
        QImage img(3, 2, QImage::Format_ARGB32);
        for (int y = 0; y < 2; ++y)
            for (int x = 0; x < 3; ++x)
                img.setPixel(x, y, qRgba(10 + x, 20 + y, 30, 40 + x + 3 * y));
        const QByteArray b = io::encodeTga(img, false);
        QCOMPARE(b.size(), 18 + 3 * 2 * 4 + 26);
        QCOMPARE(int(uchar(b[0])), 0); // ID length
        QCOMPARE(int(uchar(b[1])), 0); // No colour map
        QCOMPARE(int(uchar(b[2])), 2); // Uncompressed true colour
        QCOMPARE(int(uchar(b[12])) | (int(uchar(b[13])) << 8), 3); // Width, little endian
        QCOMPARE(int(uchar(b[14])) | (int(uchar(b[15])) << 8), 2); // Height
        QCOMPARE(int(uchar(b[16])), 32); // Bits per pixel
        QCOMPARE(int(uchar(b[17])), 0x28); // 8 alpha bits, top-left origin
        // Pixel (0,0): B, G, R, A, straight alpha.
        QCOMPARE(int(uchar(b[18])), 30);
        QCOMPARE(int(uchar(b[19])), 20);
        QCOMPARE(int(uchar(b[20])), 10);
        QCOMPARE(int(uchar(b[21])), 40);
        // Pixel (2,1) is the last one.
        const int last = 18 + 5 * 4;
        QCOMPARE(int(uchar(b[last])), 30);
        QCOMPARE(int(uchar(b[last + 1])), 21);
        QCOMPARE(int(uchar(b[last + 2])), 12);
        QCOMPARE(int(uchar(b[last + 3])), 45);
        QCOMPARE(b.right(18), QByteArray("TRUEVISION-XFILE.\0", 18));
    }

    void tgaRleBytes()
    {
        QImage img(6, 1, QImage::Format_ARGB32);
        for (int x = 0; x < 5; ++x)
            img.setPixel(x, 0, qRgba(1, 2, 3, 4));
        img.setPixel(5, 0, qRgba(9, 8, 7, 6));
        const QByteArray b = io::encodeTga(img, true);
        QCOMPARE(int(uchar(b[2])), 10);
        // Run of 5 (0x80 | 4) with one pixel, then a raw packet of 1 pixel.
        const QByteArray body = b.mid(18, b.size() - 18 - 26);
        QCOMPARE(body, QByteArray("\x84\x03\x02\x01\x04\x00\x07\x08\x09\x06", 10));
    }

    void tgaRoundTrip()
    {
        QImage img(37, 19, QImage::Format_ARGB32);
        uint seed = 7;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x) {
                seed = seed * 1664525u + 1013904223u;
                // Mix flat areas (long runs) and noise.
                const bool flat = (x / 8 + y / 5) % 2 == 0;
                img.setPixel(x, y,
                    flat ? qRgba(200, 100, 50, 255)
                         : qRgba(seed >> 24, (seed >> 16) & 255, (seed >> 8) & 255, seed & 255));
            }
        for (bool rle : { false, true }) {
            QString err;
            const QImage back = io::decodeTga(io::encodeTga(img, rle), &err);
            QVERIFY2(!back.isNull(), qPrintable(err));
            QCOMPARE(back.size(), img.size());
            QCOMPARE(back.convertToFormat(QImage::Format_ARGB32), img);
        }
        // 24-bit: alpha dropped.
        const QImage rgb = io::decodeTga(io::encodeTga(img, true, false));
        QCOMPARE(int(uchar(io::encodeTga(img, false, false)[16])), 24);
        QCOMPARE(qAlpha(rgb.pixel(0, 0)), 255);
        QCOMPARE(qRed(rgb.pixel(0, 0)), 200);
        // Premultiplied sources are written as straight alpha.
        QImage pm(1, 1, QImage::Format_ARGB32_Premultiplied);
        pm.setPixelColor(0, 0, QColor(200, 100, 50, 128));
        const QImage pmBack = io::decodeTga(io::encodeTga(pm, false));
        QVERIFY(nearRgb(pmBack.pixel(0, 0), qRgb(200, 100, 50), 2));
        QVERIFY(std::abs(qAlpha(pmBack.pixel(0, 0)) - 128) <= 1);
    }

    void tgaDecodeBottomLeftOrigin()
    {
        QImage img(2, 2, QImage::Format_ARGB32);
        img.setPixel(0, 0, qRgba(255, 0, 0, 255));
        img.setPixel(1, 0, qRgba(0, 255, 0, 255));
        img.setPixel(0, 1, qRgba(0, 0, 255, 255));
        img.setPixel(1, 1, qRgba(255, 255, 255, 255));
        QByteArray b = io::encodeTga(img, false);
        // Rewrite as bottom-left origin: swap the rows and clear bit 5.
        QByteArray flipped = b.left(18);
        flipped[17] = char(0x08);
        flipped += b.mid(18 + 8, 8);
        flipped += b.mid(18, 8);
        const QImage back = io::decodeTga(flipped);
        QCOMPARE(back.convertToFormat(QImage::Format_ARGB32), img);
    }

    void tgaRejectsHostileInput()
    {
        QImage img(4, 4, QImage::Format_ARGB32);
        img.fill(Qt::red);
        const QByteArray good = io::encodeTga(img, true);
        QVERIFY(io::decodeTga(QByteArray()).isNull());
        QVERIFY(io::decodeTga(good.left(10)).isNull());
        QVERIFY(io::decodeTga(good.left(20)).isNull()); // Pixel data cut off
        QByteArray huge = good;
        huge[12] = char(0xFF);
        huge[13] = char(0xFF); // Width 65535
        QVERIFY(io::decodeTga(huge).isNull());
        QByteArray overrun = good;
        overrun[18] = char(0xFF); // A run of 128 pixels in a 16 pixel image
        QVERIFY(io::decodeTga(overrun).isNull());
        QByteArray badType = good;
        badType[2] = char(1);
        QVERIFY(io::decodeTga(badType).isNull());
        QVERIFY(io::encodeTga(QImage(), false).isEmpty());
    }

    void tgaSequenceExport()
    {
        Document doc;
        resetDoc(doc, 40, 30, 3);
        addCelLayer(doc, "A", { "1", "2", "3" }, qRgb(10, 200, 30), 20);
        doc.scene().backgroundColor = QColor(255, 255, 255);
        QTemporaryDir dir;
        io::ExportSettings s;
        s.format = io::ExportFormat::TgaSequence;
        s.from = 0;
        s.to = 2;
        s.transparent = true;
        s.path = dir.filePath("shot.tga");
        QString err;
        QVERIFY2(io::exportScene(doc.scene(), s, {}, &err), qPrintable(err));
        QCOMPARE(filesIn(dir.path()), QStringList({ "shot_0001.tga", "shot_0002.tga", "shot_0003.tga" }));
        QFile f(dir.filePath("shot_0002.tga"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray data = f.readAll();
        QCOMPARE(int(uchar(data[16])), 32);
        const QImage img = io::decodeTga(data);
        QCOMPARE(img.size(), QSize(40, 30));
        QCOMPARE(pixel(img, 20, 15), qRgb(10, 200, 30));
        QCOMPARE(qAlpha(pixel(img, 1, 1)), 0); // Transparent background keeps alpha
        // RLE option and the format metadata.
        s.tgaRle = true;
        s.path = dir.filePath("rle.tga");
        QVERIFY(io::exportScene(doc.scene(), s, {}, &err));
        QFile r(dir.filePath("rle_0001.tga"));
        QVERIFY(r.open(QIODevice::ReadOnly));
        QCOMPARE(int(uchar(r.readAll()[2])), 10);
        QCOMPARE(io::exportFormatExtension(io::ExportFormat::TgaSequence), QString("tga"));
        QVERIFY(io::exportFormatIsSequence(io::ExportFormat::TgaSequence));
        QVERIFY(io::exportFormatSupportsAlpha(io::ExportFormat::TgaSequence));
    }

    // ---- G68 cels per layer ---------------------------------------------------

    void celNames()
    {
        QCOMPARE(io::celBaseName("A", "1", 4), QString("A0001"));
        QCOMPARE(io::celBaseName("A", "12b", 4), QString("A0012b"));
        QCOMPARE(io::celBaseName("A", "x", 4), QString("A_x"));
        QCOMPARE(io::celBaseName("Layer 1", "3", 3), QString("Layer_1003"));
        QCOMPARE(io::celBaseName("A/B:C", "7", 4), QString("A_B_C0007"));
    }

    void celPlan()
    {
        Document doc;
        resetDoc(doc);
        Layer *a = addCelLayer(doc, "A", { "1", "1", "2", "", "1", "3" });
        io::CelExportOptions o;
        o.layers = { a->uid };

        auto plan = io::planCels(doc.scene(), o);
        QCOMPARE(plan.size(), 3);
        QCOMPARE(plan[0].relPath, QString("A/A0001.png"));
        QCOMPARE(plan[0].firstFrame, 0);
        QCOMPARE(plan[0].length, 2);
        QCOMPARE(plan[1].relPath, QString("A/A0002.png"));
        QCOMPARE(plan[1].firstFrame, 2);
        QCOMPARE(plan[2].relPath, QString("A/A0003.png"));
        QCOMPARE(plan[2].firstFrame, 5);

        o.naming = io::CelNaming::ByExposure; // One per hold, by start frame
        plan = io::planCels(doc.scene(), o);
        QStringList names;
        for (const auto &c : plan)
            names << c.relPath;
        QCOMPARE(names, QStringList({ "A/A0001.png", "A/A0003.png", "A/A0005.png", "A/A0006.png" }));

        o.naming = io::CelNaming::ByDrawing;
        o.layout = io::CelLayout::Flat;
        o.format = io::CelFileFormat::Tga;
        QCOMPARE(io::planCels(doc.scene(), o)[0].relPath, QString("A0001.tga"));
        o.layout = io::CelLayout::PaintMan;
        o.format = io::CelFileFormat::Tiff;
        QCOMPARE(io::planCels(doc.scene(), o)[1].relPath, QString("A/0002.tif"));

        // Range limits the cels; draft and hidden layers are left out by default.
        o.from = 2;
        o.to = 3;
        o.layout = io::CelLayout::Flat;
        o.format = io::CelFileFormat::Png;
        QCOMPARE(io::planCels(doc.scene(), o).size(), 1);
        io::CelExportOptions all;
        Layer *d = addCelLayer(doc, "D", { "1" });
        doc.modifyLayer(d->uid, "t", [](Layer &l) { l.draft = true; });
        Layer *h = addCelLayer(doc, "H", { "1" });
        doc.modifyLayer(h->uid, "t", [](Layer &l) { l.visible = false; });
        QSet<QString> layers;
        for (const auto &c : io::planCels(doc.scene(), all))
            layers.insert(c.layerName);
        QCOMPARE(layers, QSet<QString>({ "A" }));
    }

    void celExportCameraAndBounds()
    {
        Document doc;
        resetDoc(doc);
        Layer *a = addCelLayer(doc, "A", { "1", "1", "2" }, qRgb(255, 0, 0), 40);
        QTemporaryDir dir;
        io::CelExportOptions o;
        o.layers = { a->uid };
        io::CelExportResult res;
        QString err;
        QVERIFY2(io::exportCels(doc.scene(), o, dir.path(), {}, &res, &err), qPrintable(err));
        QCOMPARE(res.files, QStringList({ "A/A0001.png", "A/A0002.png", "timing.csv" }));
        QImage cam(dir.filePath("A/A0001.png"));
        QCOMPARE(cam.size(), QSize(100, 60));
        QCOMPARE(pixel(cam, 50, 30), qRgb(255, 0, 0));
        QCOMPARE(qAlpha(pixel(cam, 5, 5)), 0);
        QCOMPARE(qAlpha(pixel(cam, 30, 10)), 255); // Square corner inside
        QCOMPARE(qAlpha(pixel(cam, 29, 9)), 0);

        QFile csv(dir.filePath("timing.csv"));
        QVERIFY(csv.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(csv.readAll()),
            QString("layer,drawing,frame,length,file\nA,1,1,2,A/A0001.png\nA,2,3,1,A/A0002.png\n"));

        // Drawing bounds: the square plus a 2 px margin, no camera.
        QTemporaryDir dir2;
        o.crop = io::CelCrop::DrawingBounds;
        QVERIFY2(io::exportCels(doc.scene(), o, dir2.path(), {}, nullptr, &err), qPrintable(err));
        const QImage tight(dir2.filePath("A/A0001.png"));
        QCOMPARE(tight.size(), QSize(44, 44));
        QCOMPARE(pixel(tight, 22, 22), qRgb(255, 0, 0));
        QCOMPARE(qAlpha(pixel(tight, 1, 1)), 0);
        QCOMPARE(qAlpha(pixel(tight, 2, 2)), 255);

        // No alpha: the scene background fills the rest.
        QTemporaryDir dir3;
        o.crop = io::CelCrop::Camera;
        o.alpha = false;
        doc.scene().backgroundColor = QColor(0, 0, 255);
        QVERIFY(io::exportCels(doc.scene(), o, dir3.path(), {}, nullptr, &err));
        const QImage opaque(dir3.filePath("A/A0001.png"));
        QCOMPARE(pixel(opaque, 5, 5), qRgb(0, 0, 255));
        QCOMPARE(pixel(opaque, 50, 30), qRgb(255, 0, 0));
    }

    void celExportTgaTiffAndPaintMan()
    {
        Document doc;
        resetDoc(doc);
        doc.scene().name = "cut 1";
        Layer *a = addCelLayer(doc, "A", { "1", "2" }, qRgb(0, 255, 0));
        QTemporaryDir dir;
        io::CelExportOptions o;
        o.layers = { a->uid };
        o.format = io::CelFileFormat::Tga;
        o.layout = io::CelLayout::PaintMan;
        o.tgaRle = true;
        QString err;
        io::CelExportResult res;
        QVERIFY2(io::exportCels(doc.scene(), o, dir.path(), {}, &res, &err), qPrintable(err));
        QVERIFY(QFileInfo::exists(dir.filePath("A/0001.tga")));
        QVERIFY(QFileInfo::exists(dir.filePath("A/0002.tga")));
        QVERIFY(QFileInfo::exists(dir.filePath("A/A.csv")));
        QVERIFY(QFileInfo::exists(dir.filePath("timing.csv")));
        QVERIFY(QFileInfo::exists(dir.filePath("cut_1.xdts")));
        QFile tga(dir.filePath("A/0001.tga"));
        QVERIFY(tga.open(QIODevice::ReadOnly));
        const QByteArray bytes = tga.readAll();
        QCOMPARE(int(uchar(bytes[2])), 10);
        QCOMPARE(pixel(io::decodeTga(bytes), 50, 30), qRgb(0, 255, 0));
        QFile x(dir.filePath("cut_1.xdts"));
        QVERIFY(x.open(QIODevice::ReadOnly));
        QVERIFY(x.readAll().startsWith("exchangeDigitalTimeSheet Save Data"));

        QTemporaryDir dir2;
        o.format = io::CelFileFormat::Tiff;
        o.layout = io::CelLayout::Flat;
        QVERIFY2(io::exportCels(doc.scene(), o, dir2.path(), {}, nullptr, &err), qPrintable(err));
        QFile tif(dir2.filePath("A0001.tif"));
        QVERIFY(tif.open(QIODevice::ReadOnly));
        const QByteArray head = tif.read(4);
        QCOMPARE(head, QByteArray("II\x2A\x00", 4));
    }

    void celExportViaExportScene()
    {
        Document doc;
        resetDoc(doc);
        addCelLayer(doc, "A", { "1", "2", "3", "3", "3", "3" });
        addCelLayer(doc, "B", { "1", "1", "1", "1", "1", "1" }, qRgb(0, 0, 255));
        QTemporaryDir dir;
        io::ExportSettings s;
        s.format = io::ExportFormat::CelSequence;
        s.from = 0;
        s.to = 1; // Only the first two frames
        s.transparent = true;
        s.path = dir.filePath("cels.png");
        QString err;
        int calls = 0;
        QVERIFY2(io::exportScene(doc.scene(), s, [&](int, int) { ++calls; return true; }, &err),
            qPrintable(err));
        QCOMPARE(filesIn(dir.filePath("cels/A")), QStringList({ "A0001.png", "A0002.png" }));
        QCOMPARE(filesIn(dir.filePath("cels/B")), QStringList({ "B0001.png" }));
        QCOMPARE(calls, 3);
        // Cancel.
        bool cancelled = false;
        QVERIFY(!io::exportScene(doc.scene(), s, [](int, int) { return false; }, &err, &cancelled));
        QVERIFY(cancelled);
        // An empty export is an error, not an empty success.
        Document empty;
        resetDoc(empty);
        QVERIFY(!io::exportScene(empty.scene(), s, {}, &err));
        QVERIFY(!err.isEmpty());
    }

    void exportDialogOffersNewFormats()
    {
        Document doc;
        resetDoc(doc);
        addCelLayer(doc, "A", { "1" });
        QStringList items;
        bool sawBackground = false;
        QTimer::singleShot(200, [&]() {
            for (QWidget *w : QApplication::topLevelWidgets()) {
                auto *dlg = qobject_cast<QDialog *>(w);
                if (!dlg || !dlg->isVisible())
                    continue;
                for (auto *combo : dlg->findChildren<QComboBox *>())
                    for (int i = 0; i < combo->count(); ++i)
                        items << combo->itemText(i);
                for (auto *cb : dlg->findChildren<QCheckBox *>())
                    if (cb->text().contains("background"))
                        sawBackground = cb->isChecked();
                dlg->reject();
            }
        });
        for (const CommandInfo &c : CommandRegistry::commands())
            if (c.id == "file.export") {
                AppContext ctx;
                ctx.doc = &doc;
                c.run(ctx);
            }
        QVERIFY(items.contains(io::exportFormatName(io::ExportFormat::TgaSequence)));
        QVERIFY(items.contains(io::exportFormatName(io::ExportFormat::CelSequence)));
        QVERIFY(items.contains(io::exportFormatName(io::ExportFormat::Apng)));
        QVERIFY(items.contains(io::exportFormatName(io::ExportFormat::AnimatedWebp)));
        QVERIFY(items.contains("Drawing (A0001)"));
        QVERIFY(sawBackground);
    }

    // ---- G188 background export ---------------------------------------------

    void atomicWrite()
    {
        QTemporaryDir dir;
        const QString target = dir.filePath("out.bin");
        QVERIFY(io::writeFileAtomic(target, [&](const QString &tmp) {
            QFile f(tmp);
            return f.open(QIODevice::WriteOnly) && f.write("abc") == 3;
        }));
        QCOMPARE(filesIn(dir.path()), QStringList({ "out.bin" }));
        // A failing writer leaves the old file and no .part.
        QVERIFY(!io::writeFileAtomic(target, [&](const QString &tmp) {
            QFile f(tmp);
            f.open(QIODevice::WriteOnly);
            f.write("partial");
            return false;
        }));
        QCOMPARE(filesIn(dir.path()), QStringList({ "out.bin" }));
        QFile f(target);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray("abc"));
    }

    void backgroundSequenceChunks()
    {
        Document doc;
        resetDoc(doc, 40, 30, 6);
        addCelLayer(doc, "A", { "1", "2", "3", "4", "5", "6" }, qRgb(200, 50, 50), 20);
        QTemporaryDir dir;
        io::ExportSettings s;
        s.format = io::ExportFormat::PngSequence;
        s.to = 5;
        s.path = dir.filePath("bg.png");
        std::atomic<bool> cancel { false };
        QVector<int> doneSeen;
        const io::ExportOutcome out = io::runChunkedExport(doc.scene(), s, 2, cancel,
            [&](int d, int t) {
                QCOMPARE(t, 6);
                doneSeen << d;
            });
        QVERIFY2(out.ok, qPrintable(out.error));
        QCOMPARE(out.framesRendered, 6);
        QCOMPARE(out.framesSkipped, 0);
        QCOMPARE(doneSeen.last(), 6);
        for (int i = 1; i < doneSeen.size(); ++i)
            QVERIFY(doneSeen[i] >= doneSeen[i - 1]);
        QCOMPARE(filesIn(dir.path()).size(), 6); // No sidecar, no .part
        QCOMPARE(pixel(QImage(dir.filePath("bg_0003.png")), 20, 15), qRgb(200, 50, 50));
    }

    void backgroundCancelThenResume()
    {
        Document doc;
        resetDoc(doc, 40, 30, 6);
        addCelLayer(doc, "A", { "1", "2", "3", "4", "5", "6" }, qRgb(200, 50, 50), 20);
        QTemporaryDir dir;
        io::ExportSettings s;
        s.format = io::ExportFormat::PngSequence;
        s.to = 5;
        s.path = dir.filePath("bg.png");
        s.contentKey = "v1";
        std::atomic<bool> cancel { false };
        io::ExportOutcome out = io::runChunkedExport(doc.scene(), s, 2, cancel, [&](int d, int) {
            if (d == 3)
                cancel = true;
        });
        QVERIFY(out.cancelled);
        QVERIFY(!out.ok);
        // Only complete files: three frames and the sidecar, nothing partial.
        QCOMPARE(filesIn(dir.path(), "*.png"),
            QStringList({ "bg_0001.png", "bg_0002.png", "bg_0003.png" }));
        QCOMPARE(filesIn(dir.path(), "*.part*").size(), 0);
        QVERIFY(QFileInfo::exists(io::exportSidecarPath(s)));
        const io::ResumeStatus rs = io::exportResumeStatus(doc.scene(), s);
        QVERIFY(rs.available);
        QCOMPARE(rs.done, 3);
        QCOMPARE(rs.total, 6);

        // Replace frame 1 by a marker image: a resumed run must keep it (skipped, not redone).
        QVERIFY(QFile::remove(dir.filePath("bg_0001.png")));
        QVERIFY(filled(1, 1, qRgb(1, 2, 3)).save(dir.filePath("bg_0001.png"), "PNG"));
        // A stale partial file of the same output is cleaned up.
        QFile stale(dir.filePath("bg_0004.png.part"));
        QVERIFY(stale.open(QIODevice::WriteOnly));
        stale.write("junk");
        stale.close();

        cancel = false;
        out = io::runChunkedExport(doc.scene(), s, 2, cancel, {});
        QVERIFY2(out.ok, qPrintable(out.error));
        QCOMPARE(out.framesSkipped, 3);
        QCOMPARE(out.framesRendered, 3);
        QCOMPARE(QImage(dir.filePath("bg_0001.png")).size(), QSize(1, 1));
        QCOMPARE(QImage(dir.filePath("bg_0006.png")).size(), QSize(40, 30));
        QCOMPARE(filesIn(dir.path()).size(), 6); // Sidecar and .part gone
        QVERIFY(!io::exportResumeStatus(doc.scene(), s).available);

        // A different setting or scene content does not resume.
        cancel = false;
        io::runChunkedExport(doc.scene(), s, 2, cancel, [&](int d, int) {
            if (d == 2)
                cancel = true;
        }, false);
        QVERIFY(io::exportResumeStatus(doc.scene(), s).available);
        io::ExportSettings other = s;
        other.contentKey = "v2";
        QVERIFY(!io::exportResumeStatus(doc.scene(), other).available);
        other = s;
        other.scale = 0.5;
        QVERIFY(!io::exportResumeStatus(doc.scene(), other).available);
        io::clearExportResumeData(s);
        QVERIFY(!io::exportResumeStatus(doc.scene(), s).available);
    }

    void backgroundJobUsesSnapshot()
    {
        Document doc;
        resetDoc(doc, 40, 30, 4);
        Layer *a = addCelLayer(doc, "A", { "1", "1", "1", "1" }, qRgb(200, 50, 50), 20);
        QTemporaryDir dir;
        io::ExportSettings s;
        s.format = io::ExportFormat::PngSequence;
        s.to = 3;
        s.path = dir.filePath("job.png");
        io::ExportJob job(doc.scene(), s);
        job.setChunkSize(1);
        // Edit the live document right after the job was created: the export must not see it.
        Drawing d = *a->findDrawing("1");
        d.layer(ArtLayer::Colour).bitmap.setImage(filled(20, 20, qRgb(0, 0, 255)));
        doc.setDrawing(a->uid, d, "recolour");
        // Also scribble over the live image in place: a snapshot sharing pixel data would see it.
        const_cast<Drawing *>(a->findDrawing("1"))->layer(ArtLayer::Colour).bitmap.edit().fill(qRgb(0, 255, 0));
        QSignalSpy progress(&job, &io::ExportJob::progress);
        QSignalSpy finished(&job, &io::ExportJob::finished);
        job.start();
        QVERIFY(finished.wait(30000));
        QCOMPARE(finished.first().at(0).toBool(), true);
        QVERIFY(!job.isRunning());
        QVERIFY(progress.size() >= 1);
        QCOMPARE(filesIn(dir.path()).size(), 4);
        QCOMPARE(pixel(QImage(dir.filePath("job_0002.png")), 20, 15), qRgb(200, 50, 50));
        QCOMPARE(pixel(Renderer::renderFrame(doc.scene(), 1), 20, 15), qRgb(0, 255, 0)); // live edits stay live
    }

    void backgroundJobCancel()
    {
        Document doc;
        resetDoc(doc, 200, 120, 40);
        addCelLayer(doc, "A", QStringList(40, "1"), qRgb(200, 50, 50), 100);
        QTemporaryDir dir;
        io::ExportSettings s;
        s.format = io::ExportFormat::PngSequence;
        s.to = 39;
        s.path = dir.filePath("c.png");
        io::ExportJob job(doc.scene(), s);
        job.setChunkSize(2);
        QSignalSpy finished(&job, &io::ExportJob::finished);
        QObject::connect(&job, &io::ExportJob::progress, &job, [&](int d, int) {
            if (d >= 2)
                job.cancel();
        });
        job.start();
        QVERIFY(finished.wait(30000));
        QVERIFY(finished.first().at(1).toBool()); // Cancelled
        QVERIFY(filesIn(dir.path(), "*.png").size() < 40);
        QCOMPARE(filesIn(dir.path(), "*.part*").size(), 0);
        QVERIFY(io::exportResumeStatus(doc.scene(), s).available);
    }

    void backgroundOtherFormats()
    {
        Document doc;
        resetDoc(doc, 40, 30, 3);
        addCelLayer(doc, "A", { "1", "2", "3" }, qRgb(200, 50, 50), 20);
        QTemporaryDir dir;
        io::ExportSettings s;
        std::atomic<bool> cancel { false };
        s.format = io::ExportFormat::Gif;
        s.to = 2;
        s.path = dir.filePath("a.gif");
        QVERIFY(io::runChunkedExport(doc.scene(), s, 2, cancel, {}).ok);
        QVERIFY(QFileInfo(s.path).size() > 0);
        s.format = io::ExportFormat::CelSequence;
        s.path = dir.filePath("cels.png");
        QVERIFY(io::runChunkedExport(doc.scene(), s, 2, cancel, {}).ok);
        QVERIFY(QFileInfo::exists(dir.filePath("cels/A/A0001.png")));
        s.format = io::ExportFormat::TgaSequence;
        s.path = dir.filePath("t.tga");
        QVERIFY(io::runChunkedExport(doc.scene(), s, 2, cancel, {}).ok);
        QVERIFY(QFileInfo::exists(dir.filePath("t_0003.tga")));
        // Bad path: reported, nothing thrown.
        s.path.clear();
        QVERIFY(!io::runChunkedExport(doc.scene(), s, 2, cancel, {}).ok);
    }

    void backgroundVideoResume()
    {
        if (io::findFfmpeg().isEmpty())
            QSKIP("ffmpeg not found");
        Document doc;
        resetDoc(doc, 40, 30, 6);
        addCelLayer(doc, "A", { "1", "2", "3", "4", "5", "6" }, qRgb(200, 50, 50), 20);
        QTemporaryDir dir;
        io::ExportSettings s;
        s.format = io::ExportFormat::VideoMp4;
        s.to = 5;
        s.path = dir.filePath("v.mp4");
        std::atomic<bool> cancel { false };
        io::ExportOutcome out = io::runChunkedExport(doc.scene(), s, 2, cancel, [&](int d, int t) {
            QCOMPARE(t, 12); // Render pass + encode pass
            if (d == 3)
                cancel = true;
        });
        QVERIFY(out.cancelled);
        QVERIFY(!QFileInfo::exists(s.path)); // No half-made video
        QCOMPARE(filesIn(dir.path(), "*.part*").size(), 0);
        QVERIFY(QFileInfo(io::exportFrameCachePath(s)).isDir());
        QVERIFY(io::exportResumeStatus(doc.scene(), s).available);

        cancel = false;
        out = io::runChunkedExport(doc.scene(), s, 2, cancel, {});
        QVERIFY2(out.ok, qPrintable(out.error));
        QCOMPARE(out.framesSkipped, 3);
        QCOMPARE(out.framesRendered, 3);
        QVERIFY(QFileInfo::exists(s.path));
        QVERIFY(!QFileInfo::exists(io::exportFrameCachePath(s)));
        QVERIFY(!QFileInfo::exists(io::exportSidecarPath(s)));
        QCOMPARE(filesIn(dir.path()), QStringList({ "v.mp4" }));
        const io::VideoInfo info = io::probeVideo(s.path);
        QVERIFY2(info.ok, qPrintable(info.error));
        QCOMPARE(info.size, QSize(40, 30));
        QCOMPARE(info.frameCount, 6);
    }

    // ---- G67 video import -------------------------------------------------------

    void ffmpegInfoParsing()
    {
        const io::VideoInfo a = io::parseFfmpegInfo(
            "Input #0, matroska,webm, from 'clip.mkv':\n  Duration: 00:00:01.50, start: 0.000000, "
            "bitrate: 10 kb/s\n  Stream #0:0: Video: h264 (High), yuv420p(progressive), 64x48 "
            "[SAR 1:1 DAR 4:3], 10 fps, 10 tbr, 1k tbn\n");
        QVERIFY(a.ok);
        QCOMPARE(a.size, QSize(64, 48));
        QCOMPARE(a.fps, 10.0);
        QCOMPARE(a.duration, 1.5);
        QCOMPARE(a.frameCount, 15);
        const io::VideoInfo b = io::parseFfmpegInfo(
            "  Duration: 01:02:03.25, start: 0.0\n  Stream #0:0(und): Video: h264 (avc1 / "
            "0x31637661), yuv420p, 1920x1080 [SAR 1:1 DAR 16:9], 3000 kb/s, 23.98 fps, 24 tbr\n");
        QVERIFY(b.ok);
        QCOMPARE(b.size, QSize(1920, 1080));
        QCOMPARE(b.fps, 23.98);
        QCOMPARE(b.duration, 3723.25);
        QVERIFY(!io::parseFfmpegInfo("Stream #0:0: Audio: aac, 44100 Hz\n").ok);
        QVERIFY(!io::parseFfmpegInfo("").ok);
    }

    void videoImportBasics()
    {
        QTemporaryDir dir;
        const QString video = makeVideo(dir.path());
        if (video.isEmpty())
            QSKIP("ffmpeg not available");
        const io::VideoInfo info = io::probeVideo(video);
        QVERIFY2(info.ok, qPrintable(info.error));
        QCOMPARE(info.size, QSize(64, 48));
        QCOMPARE(info.frameCount, 10);

        Document doc;
        resetDoc(doc, 100, 60, 24, 10.0);
        const int before = doc.undoStack()->count();
        QString err;
        Layer *l = io::importVideoAsLayer(&doc, video, {}, {}, &err);
        QVERIFY2(l, qPrintable(err));
        QCOMPARE(doc.undoStack()->count() - before, 1); // One undo step
        QCOMPARE(l->name, QString("clip"));
        QVERIFY(l->reference);
        QVERIFY(l->draft);
        QCOMPARE(l->drawings.size(), size_t(10));
        QCOMPARE(l->artMode[size_t(int(ArtLayer::Colour))], ArtMode::Bitmap);
        // Fitted to the 100x60 camera: 64x48 scales by 1.25 to 80x60.
        const BitmapCanvas &bc = l->findDrawing("1")->layer(ArtLayer::Colour).bitmap;
        QCOMPARE(bc.size(), QSize(80, 60));
        QCOMPARE(bc.origin, QPointF(-40, -30));
        // Frames 0-4 red, 5-9 blue; later frames empty.
        QCOMPARE(l->drawingNameAt(0), QString("1"));
        QCOMPARE(l->drawingNameAt(9), QString("10"));
        QCOMPARE(l->drawingNameAt(10), QString());
        auto colourOf = [&](int frame) {
            return pixel(l->drawingAt(frame)->layer(ArtLayer::Colour).bitmap.image(), 40, 30);
        };
        QVERIFY2(nearRgb(colourOf(0), qRgb(255, 0, 0), 12), "frame 0 red");
        QVERIFY2(nearRgb(colourOf(4), qRgb(255, 0, 0), 12), "frame 4 red");
        QVERIFY2(nearRgb(colourOf(5), qRgb(0, 0, 255), 12), "frame 5 blue");
        QVERIFY2(nearRgb(colourOf(9), qRgb(0, 0, 255), 12), "frame 9 blue");
        // Draft: not in the render.
        QCOMPARE(pixel(Renderer::renderFrame(doc.scene(), 0), 50, 30), qRgb(255, 255, 255));
        doc.modifyLayer(l->uid, "t", [](Layer &x) { x.draft = false; });
        QVERIFY(nearRgb(pixel(Renderer::renderFrame(doc.scene(), 0), 50, 30), qRgb(255, 0, 0), 12));
        // Undo reverts the draft toggle made above, then the import itself (one step).
        doc.undoStack()->undo();
        QVERIFY(doc.scene().findLayer(l->uid));
        doc.undoStack()->undo();
        QVERIFY(!doc.scene().findLayer(l->uid));
    }

    void videoImportFrameRateStepAndRange()
    {
        QTemporaryDir dir;
        const QString video = makeVideo(dir.path());
        if (video.isEmpty())
            QSKIP("ffmpeg not available");
        // 10 fps video into a 20 fps scene: every frame twice (nearest frame).
        {
            Document doc;
            resetDoc(doc, 100, 60, 40, 20.0);
            Layer *l = io::importVideoAsLayer(&doc, video, {});
            QVERIFY(l);
            QCOMPARE(l->drawings.size(), size_t(20));
            auto red = [&](int f) {
                return nearRgb(pixel(l->drawingAt(f)->layer(ArtLayer::Colour).bitmap.image(), 40, 30),
                    qRgb(255, 0, 0), 12);
            };
            QVERIFY(red(0));
            QVERIFY(red(7));
            QVERIFY(!red(13));
            QVERIFY(!red(19));
            QCOMPARE(l->drawingNameAt(20), QString());
        }
        // Every 2nd frame, held for 2 (drawing on twos).
        {
            Document doc;
            resetDoc(doc, 100, 60, 24, 10.0);
            io::VideoImportOptions o;
            o.step = 2;
            Layer *l = io::importVideoAsLayer(&doc, video, o);
            QVERIFY(l);
            QCOMPARE(l->drawings.size(), size_t(5));
            QCOMPARE(l->drawingNameAt(0), QString("1"));
            QCOMPARE(l->drawingNameAt(1), QString("1"));
            QCOMPARE(l->drawingNameAt(2), QString("2"));
            QCOMPARE(l->drawingNameAt(9), QString("5"));
            QCOMPARE(l->drawingNameAt(10), QString());
        }
        // A range: only the blue half, placed at frame 3.
        {
            Document doc;
            resetDoc(doc, 100, 60, 24, 10.0);
            io::VideoImportOptions o;
            o.startSeconds = 0.5;
            o.placeAtFrame = 3;
            Layer *l = io::importVideoAsLayer(&doc, video, o);
            QVERIFY(l);
            QCOMPARE(l->drawings.size(), size_t(5));
            QCOMPARE(l->drawingNameAt(2), QString());
            QCOMPARE(l->drawingNameAt(3), QString("1"));
            QVERIFY(nearRgb(pixel(l->drawingAt(3)->layer(ArtLayer::Colour).bitmap.image(), 40, 30),
                qRgb(0, 0, 255), 12));
        }
        // The scene does not grow unless asked.
        {
            Document doc;
            resetDoc(doc, 100, 60, 4, 10.0);
            Layer *l = io::importVideoAsLayer(&doc, video, {});
            QVERIFY(l);
            QCOMPARE(doc.scene().frameCount, 4);
            QCOMPARE(l->drawings.size(), size_t(4));
            Document doc2;
            resetDoc(doc2, 100, 60, 4, 10.0);
            io::VideoImportOptions o;
            o.extendScene = true;
            l = io::importVideoAsLayer(&doc2, video, o);
            QVERIFY(l);
            QCOMPARE(doc2.scene().frameCount, 10);
            QCOMPARE(l->drawings.size(), size_t(10));
            QCOMPARE(l->exposure.size(), 10);
        }
    }

    void videoImportNewSceneAndFailures()
    {
        QTemporaryDir dir;
        const QString video = makeVideo(dir.path());
        if (video.isEmpty())
            QSKIP("ffmpeg not available");
        Document doc;
        resetDoc(doc, 100, 60, 4, 24.0);
        io::VideoImportOptions o;
        o.newScene = true;
        QString err;
        Layer *l = io::importVideoAsLayer(&doc, video, o, {}, &err);
        QVERIFY2(l, qPrintable(err));
        QCOMPARE(doc.scene().width, 64);
        QCOMPARE(doc.scene().height, 48);
        QCOMPARE(doc.scene().fps, 10.0);
        QCOMPARE(doc.scene().frameCount, 10);
        QCOMPARE(l->drawings.size(), size_t(10));
        QCOMPARE(l->findDrawing("1")->layer(ArtLayer::Colour).bitmap.size(), QSize(64, 48));

        // Failures leave the document alone.
        Document keep;
        resetDoc(keep);
        const int count = keep.undoStack()->count();
        QVERIFY(!io::importVideoAsLayer(&keep, dir.filePath("missing.mp4"), {}, {}, &err));
        QVERIFY(!err.isEmpty());
        QFile bogus(dir.filePath("bogus.mp4"));
        QVERIFY(bogus.open(QIODevice::WriteOnly));
        bogus.write("not a video");
        bogus.close();
        err.clear();
        QVERIFY(!io::importVideoAsLayer(&keep, bogus.fileName(), {}, {}, &err));
        QVERIFY(!err.isEmpty());
        // Cancel from the progress callback.
        err.clear();
        QVERIFY(!io::importVideoAsLayer(&keep, video, {}, [](int) { return false; }, &err));
        QCOMPARE(keep.undoStack()->count(), count);
        QVERIFY(keep.scene().drawingLayers().isEmpty());
        // Too many frames for the memory/frame cap is refused up front.
        io::VideoImportOptions big;
        big.newScene = true;
        big.maxFrames = 3;
        QVERIFY(!io::importVideoAsLayer(&keep, video, big, {}, &err));
        QVERIFY(err.contains("too long"));
    }

    void videoImportJobRunsOnWorker()
    {
        QTemporaryDir dir;
        const QString video = makeVideo(dir.path());
        if (video.isEmpty())
            QSKIP("ffmpeg not available");
        Document doc;
        resetDoc(doc, 100, 60, 24, 10.0);
        io::VideoImportOptions o;
        o.target = QSize(100, 60);
        o.sceneFps = 10;
        o.sceneFrameLimit = 24;
        io::VideoImportJob job(video, o, doc.editSerial());
        QSignalSpy finished(&job, &io::VideoImportJob::finished);
        job.start();
        QVERIFY(finished.wait(30000));
        QVERIFY2(job.result().ok(), qPrintable(job.result().error));
        QCOMPARE(job.result().frames.size(), 10);
        QCOMPARE(job.serial(), doc.editSerial());
        QString err;
        QVERIFY(io::applyVideoImport(&doc, video, job.result(), o, &err));
        // Cancelled job.
        io::VideoImportJob job2(video, o, 0);
        QSignalSpy finished2(&job2, &io::VideoImportJob::finished);
        job2.cancel();
        job2.start();
        QVERIFY(finished2.wait(30000));
        QVERIFY(job2.result().cancelled);
        QVERIFY(job2.result().frames.isEmpty());
    }

    // ---- review fixes -----------------------------------------------------------------

    void ffmpegInfoRotatedVideoSwapsSize()
    {
        const io::VideoInfo a = io::parseFfmpegInfo(
            "  Duration: 00:00:01.00, start: 0.0\n  Stream #0:0: Video: h264, yuv420p, 64x48, 10 fps, "
            "10 tbr\n    Side data:\n      displaymatrix: rotation of 90.00 degrees\n");
        QVERIFY(a.ok);
        QCOMPARE(a.size, QSize(48, 64));
        const io::VideoInfo b = io::parseFfmpegInfo(
            "  Duration: 00:00:01.00, start: 0.0\n  Stream #0:0: Video: h264, yuv420p, 64x48, 10 fps, "
            "10 tbr\n    Side data:\n      displaymatrix: rotation of -180.00 degrees\n");
        QCOMPARE(b.size, QSize(64, 48));
    }

    void tgaLargeRoundTrip()
    {
        QImage img(20000, 2, QImage::Format_ARGB32);
        img.fill(qRgba(10, 20, 30, 255));
        img.setPixel(19999, 1, qRgba(200, 100, 50, 255));
        QString err;
        const QImage back = io::decodeTga(io::encodeTga(img, true), &err);
        QVERIFY2(!back.isNull(), qPrintable(err));
        QCOMPARE(back.size(), img.size());
        QCOMPARE(pixel(back, 19999, 1), qRgb(200, 100, 50));
    }

    void celCsvKeepsReExposures()
    {
        Document doc;
        resetDoc(doc, 40, 30, 6);
        addCelLayer(doc, "A", { "1", "1", "2", "2", "1", "1" });
        QTemporaryDir dir;
        io::CelExportOptions o; // ByDrawing, CSV on, XDTS off
        QString err;
        QVERIFY2(io::exportCels(doc.scene(), o, dir.path(), {}, nullptr, &err), qPrintable(err));
        QFile f(dir.filePath("timing.csv"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QStringList lines = QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts);
        QCOMPARE(lines.size(), 4); // header + 3 exposures
        QVERIFY(lines[1].startsWith("A,1,1,2,"));
        QVERIFY(lines[2].startsWith("A,2,3,2,"));
        QVERIFY(lines[3].startsWith("A,1,5,2,"));
        // The re-exposure points at the single file written for drawing 1.
        QCOMPARE(lines[3].section(',', 4), lines[1].section(',', 4));
    }

    void reviewGeneratedRetakesDoNotOverMark()
    {
        Document doc;
        resetDoc(doc, 40, 30, 6);
        Layer *a = addCelLayer(doc, "A", { "1", "1", "2", "2", "3", "3" });
        Layer *b = addCelLayer(doc, "B", { "1", "1", "1", "1", "1", "1" });
        doc.setDrawingRetake(a->uid, "2", true, 1);
        QTemporaryDir dir;
        io::ReviewOptions o;
        o.path = dir.filePath("pkg");
        o.lineTest = io::LineTestKind::None;
        QVERIFY(io::writeReviewPackage(doc.scene(), o, {}, nullptr));
        const io::ReviewFile rf = io::loadReviewFile(dir.filePath("pkg/review.json"));
        QVERIFY(rf.ok);
        io::applyReview(&doc, rf);
        QVERIFY(a->findDrawing("2")->retake);
        QVERIFY(!a->findDrawing("1")->retake);
        QVERIFY(!a->findDrawing("3")->retake);
        QVERIFY(!b->findDrawing("1")->retake);
    }

    void reviewRegenerateKeepsReturnedReview()
    {
        Document doc;
        resetDoc(doc, 40, 30, 4);
        addCelLayer(doc, "A", { "1", "2", "2", "3" });
        QTemporaryDir dir;
        io::ReviewOptions o;
        o.path = dir.filePath("pkg");
        o.lineTest = io::LineTestKind::None;
        QVERIFY(io::writeReviewPackage(doc.scene(), o, {}, nullptr));
        QFile f(dir.filePath("pkg/review.json"));
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write("{\"reviewer\":\"precious\"}");
        f.close();
        QVERIFY(io::writeReviewPackage(doc.scene(), o, {}, nullptr));
        QFile kept(dir.filePath("pkg/review.previous-1.json"));
        QVERIFY(kept.open(QIODevice::ReadOnly));
        QVERIFY(kept.readAll().contains("precious"));
        QVERIFY(io::loadReviewFile(dir.filePath("pkg/review.json")).ok);
    }

    void specPaletteAllowsAntiAliasBlend()
    {
        Document doc;
        resetDoc(doc, 40, 30, 2);
        const auto &sw = doc.scene().palettes.palettes[0].swatches;
        QVERIFY(sw.size() >= 2);
        const QColor c0 = sw[0].color, c1 = sw[1].color;
        Layer *l = addCelLayer(doc, "L", { "1" }, c0.rgb(), 10);
        Drawing d = *l->findDrawing("1");
        QImage &im = d.layer(ArtLayer::Colour).bitmap.edit();
        im = im.convertToFormat(QImage::Format_ARGB32);
        const QRgb mid = qRgb((c0.red() + c1.red()) / 2, (c0.green() + c1.green()) / 2,
            (c0.blue() + c1.blue()) / 2);
        for (int x = 0; x < 6; ++x)
            for (int y = 0; y < 6; ++y)
                im.setPixel(x, y, mid);
        doc.setDrawing(l->uid, d, "t");
        io::SpecPreset p;
        p.name = "t";
        p.paletteOnly = true;
        QVERIFY(io::checkSpec(doc.scene(), p).isEmpty());
        // A colour that is far from every swatch pair is still reported.
        for (int x = 0; x < 6; ++x)
            for (int y = 0; y < 6; ++y)
                im.setPixel(x, y, qRgb(1, 2, 3));
        doc.setDrawing(l->uid, d, "t2");
        QCOMPARE(io::checkSpec(doc.scene(), p).size(), 1);
    }

    // ---- G184 review package --------------------------------------------------------

    void reviewPackageFolder()
    {
        Document doc;
        resetDoc(doc, 40, 30, 4);
        doc.scene().name = "Cut 68";
        doc.scene().cut.cut = "068";
        doc.scene().cut.title = "Show";
        doc.scene().cut.memo = "watch the hair";
        Layer *a = addCelLayer(doc, "A", { "1", "2", "2", "3" });
        doc.setDrawingRetake(a->uid, "2", true, 2);
        doc.modifyLayer(a->uid, "t", [](Layer &l) { l.cellNotes[1] = "mouth open"; });
        doc.modifyTimesheet("t", [](Timesheet &t) { t.memos[2] = "hold longer"; });
        QTemporaryDir dir;
        io::ReviewOptions o;
        o.path = dir.filePath("pkg");
        o.lineTest = io::LineTestKind::ImageSequence;
        o.lineTestScale = 1.0;
        io::ReviewResult res;
        QVERIFY2(io::writeReviewPackage(doc.scene(), o, {}, &res), qPrintable(res.error));
        QVERIFY(!res.lineTestIsVideo);
        QCOMPARE(res.files,
            QStringList({ "linetest/linetest_0001.png", "linetest/linetest_0002.png",
                "linetest/linetest_0003.png", "linetest/linetest_0004.png", "notes.md",
                "review.json", "timesheet.pdf", "timesheet.xdts" }));
        QVERIFY(QFileInfo(dir.filePath("pkg/timesheet.pdf")).size() > 500);
        QFile pdf(dir.filePath("pkg/timesheet.pdf"));
        QVERIFY(pdf.open(QIODevice::ReadOnly));
        QVERIFY(pdf.read(5).startsWith("%PDF"));

        QFile notes(dir.filePath("pkg/notes.md"));
        QVERIFY(notes.open(QIODevice::ReadOnly));
        const QString md = QString::fromUtf8(notes.readAll());
        QVERIFY(md.contains("- Cut: 068"));
        QVERIFY(md.contains("- Title: Show"));
        QVERIFY(md.contains("- A / 2 (frame 2, round 2)"));
        QVERIFY(md.contains("- A, frame 2: mouth open"));
        QVERIFY(md.contains("- Memo, frame 3: hold longer"));

        const io::ReviewFile rf = io::loadReviewFile(dir.filePath("pkg"));
        QVERIFY2(rf.ok, qPrintable(rf.error));
        QCOMPARE(rf.cuts.size(), 1);
        QCOMPARE(rf.cuts[0].id, QString("068"));
        QCOMPARE(rf.cuts[0].status, QString("pending"));
        QCOMPARE(rf.cuts[0].retakes.size(), 1);
        QCOMPARE(rf.cuts[0].retakes[0].layer, QString("A"));
        QCOMPARE(rf.cuts[0].retakes[0].drawing, QString("2"));
        QCOMPARE(rf.cuts[0].retakes[0].frame, 1);

        // Nothing is stuck mid-way: no .part files.
        QDirIterator it(dir.path(), { "*.part" }, QDir::Files, QDirIterator::Subdirectories);
        QVERIFY(!it.hasNext());
    }

    void reviewPackageZipAndMp4()
    {
        Document doc;
        resetDoc(doc, 40, 30, 4);
        addCelLayer(doc, "A", { "1", "2", "2", "3" });
        QTemporaryDir dir;
        io::ReviewOptions o;
        o.path = dir.filePath("pkg.zip");
        o.lineTest = io::LineTestKind::Mp4;
        io::ReviewResult res;
        QVERIFY2(io::writeReviewPackage(doc.scene(), o, {}, &res), qPrintable(res.error));
        QVERIFY(res.files.contains("review.json"));
        QCOMPARE(res.lineTestIsVideo, !io::findFfmpeg().isEmpty());
        QFile zf(o.path);
        QVERIFY(zf.open(QIODevice::ReadOnly));
        io::ZipReader zr;
        QVERIFY(zr.open(&zf));
        QVERIFY(zr.contains("review.json"));
        QVERIFY(zr.contains("notes.md"));
        QCOMPARE(zr.contains("linetest.mp4"), res.lineTestIsVideo);
        QCOMPARE(zr.contains("linetest/linetest_0001.png"), !res.lineTestIsVideo);
        QVERIFY(io::loadReviewFile(o.path).ok);
        if (res.lineTestIsVideo) {
            QByteArray mp4;
            QVERIFY(zr.read("linetest.mp4", &mp4));
            QCOMPARE(mp4.mid(4, 4), QByteArray("ftyp"));
        }
        // No line test, no PDF.
        o.path = dir.filePath("bare");
        o.lineTest = io::LineTestKind::None;
        o.timesheetPdf = false;
        o.xdts = false;
        QVERIFY(io::writeReviewPackage(doc.scene(), o, {}, &res));
        QCOMPARE(res.files, QStringList({ "notes.md", "review.json" }));
        // Cancel stops the line test and reports it.
        o.path = dir.filePath("cancelled");
        o.lineTest = io::LineTestKind::ImageSequence;
        QVERIFY(!io::writeReviewPackage(doc.scene(), o, [](int, int) { return false; }, &res));
        QVERIFY(res.cancelled);
    }

    void reviewReadBackMarksRetakes()
    {
        Document doc;
        resetDoc(doc, 40, 30, 6);
        doc.scene().cut.cut = "012";
        Layer *a = addCelLayer(doc, "A", { "1", "1", "2", "2", "3", "3" });
        Layer *b = addCelLayer(doc, "B", { "1", "1", "1", "1", "2", "2" });
        QTemporaryDir dir;
        io::ReviewOptions o;
        o.path = dir.filePath("pkg");
        o.lineTest = io::LineTestKind::None;
        QVERIFY(io::writeReviewPackage(doc.scene(), o, {}, nullptr));

        // The reviewer edits review.json.
        QFile f(dir.filePath("pkg/review.json"));
        QVERIFY(f.open(QIODevice::ReadWrite));
        QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
        QJsonArray cuts = root["cuts"].toArray();
        QJsonObject cut = cuts[0].toObject();
        cut["status"] = "retake";
        cut["comment"] = "timing is off";
        cut["retakes"] = QJsonArray {
            QJsonObject { { "layer", "A" }, { "drawing", "2" } },
            QJsonObject { { "frame", 5 }, { "note", "pop" } }, // 1-based: frame index 4
            QJsonObject { { "layer", "Zed" }, { "drawing", "9" } },
        };
        cuts[0] = cut;
        root["cuts"] = cuts;
        f.resize(0);
        f.write(QJsonDocument(root).toJson());
        f.close();

        const io::ReviewFile rf = io::loadReviewFile(dir.filePath("pkg/review.json"));
        QVERIFY(rf.ok);
        QCOMPARE(rf.cuts[0].status, QString("retake"));
        QCOMPARE(rf.cuts[0].retakes.size(), 3);

        const int before = doc.undoStack()->count();
        const io::ReviewApplyResult r = io::applyReview(&doc, rf);
        QCOMPARE(r.drawingsMarked, 3); // A/2, and A/3 + B/2 exposed at frame 5
        QVERIFY(r.memoChanged);
        QCOMPARE(r.unmatched, QStringList({ "Zed/9" }));
        QCOMPARE(doc.undoStack()->count() - before, 1);
        QVERIFY(a->findDrawing("2")->retake);
        QVERIFY(a->findDrawing("3")->retake);
        QVERIFY(!a->findDrawing("1")->retake);
        QVERIFY(b->findDrawing("2")->retake);
        QVERIFY(!b->findDrawing("1")->retake);
        QCOMPARE(doc.scene().cut.memo, QString("RETAKE: timing is off"));
        // Applying again changes nothing and pushes nothing.
        const int after = doc.undoStack()->count();
        QVERIFY(!io::applyReview(&doc, rf).changed());
        QCOMPARE(doc.undoStack()->count(), after);
        // One undo reverts everything.
        doc.undoStack()->undo();
        QVERIFY(!a->findDrawing("2")->retake);
        QVERIFY(!b->findDrawing("2")->retake);
        QVERIFY(doc.scene().cut.memo.isEmpty());

        // Approved or pending cuts mark nothing.
        io::ReviewFile approved = rf;
        approved.cuts[0].status = "approved";
        QVERIFY(!io::applyReview(&doc, approved).changed());
        // A review of another cut does not apply to this one.
        io::ReviewFile other = rf;
        other.cuts.push_back(other.cuts[0]);
        other.cuts[0].id = "999";
        other.cuts[1].id = "998";
        QVERIFY(!io::applyReview(&doc, other).changed());
    }

    void reviewParserIsStrict()
    {
        QVERIFY(!io::parseReview("not json").ok);
        QVERIFY(!io::parseReview("{\"format\":\"other\"}").ok);
        QVERIFY(!io::parseReview(QByteArray(5 << 20, ' ')).ok);
        // Unknown status becomes pending; entries without a target are dropped; counts capped.
        QJsonArray many;
        for (int i = 0; i < 20000; ++i)
            many.append(QJsonObject { { "layer", "A" }, { "drawing", "1" } });
        many.append(QJsonObject { { "note", "no target" } });
        const QJsonObject cut { { "id", "x" }, { "status", "bogus" }, { "retakes", many } };
        const QJsonObject root { { "format", "widerpro-review" }, { "cuts", QJsonArray { cut } } };
        const io::ReviewFile rf = io::parseReview(QJsonDocument(root).toJson());
        QVERIFY(rf.ok);
        QCOMPARE(rf.cuts[0].status, QString("pending"));
        QCOMPARE(rf.cuts[0].retakes.size(), 5000);
        QVERIFY(!io::loadReviewFile("/nonexistent/review.json").ok);
    }

    void reviewPackageWithSpecCheck()
    {
        Document doc;
        resetDoc(doc, 100, 60, 4);
        addCelLayer(doc, "A", { "1", "1", "1", "1" });
        QTemporaryDir dir;
        io::ReviewOptions o;
        o.path = dir.filePath("pkg");
        o.lineTest = io::LineTestKind::None;
        o.runSpecCheck = true;
        o.spec = io::builtinSpecPresets()[0]; // TV: 1920x1080 24fps
        io::ReviewResult res;
        QVERIFY2(io::writeReviewPackage(doc.scene(), o, {}, &res), qPrintable(res.error));
        QVERIFY(!res.violations.isEmpty());
        QVERIFY(res.files.contains("spec-report.txt"));
        QFile f(dir.filePath("pkg/review.json"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonObject spec = QJsonDocument::fromJson(f.readAll()).object()["specCheck"].toObject();
        QCOMPARE(spec["preset"].toString(), QString("TV 1920x1080 24fps"));
        QVERIFY(spec["errors"].toInt() >= 3);

        // Stop on errors: nothing is written.
        o.path = dir.filePath("blocked");
        o.abortOnSpecErrors = true;
        QVERIFY(!io::writeReviewPackage(doc.scene(), o, {}, &res));
        QVERIFY(res.error.contains("TV 1920x1080 24fps"));
        QVERIFY(!QFileInfo::exists(o.path));
    }

    // ---- G183 spec checker ----------------------------------------------------------

    void specPresetsAreEditableJson()
    {
        const auto builtin = io::builtinSpecPresets();
        QCOMPARE(builtin.size(), 2);
        QCOMPARE(builtin[0].name, QString("TV 1920x1080 24fps"));
        QCOMPARE(builtin[0].width, 1920);
        QCOMPARE(builtin[0].height, 1080);
        QCOMPARE(builtin[0].fps, 24.0);
        QCOMPARE(builtin[1].name, QString("Web 1280x720"));
        QCOMPARE(builtin[1].width, 1280);
        QCOMPARE(builtin[1].height, 720);

        QTemporaryDir dir;
        const QString specs = dir.filePath("specs");
        QVector<io::SpecPreset> loaded = io::loadSpecPresets(specs);
        QCOMPARE(loaded.size(), 2); // Shipped presets are written on first use
        QCOMPARE(filesIn(specs, "*.json").size(), 2);
        QVERIFY(QFileInfo::exists(specs + "/web-1280x720.json"));
        QVERIFY(QFileInfo::exists(specs + "/tv-1920x1080-24fps.json"));

        // Round trip and editing a file on disk.
        const io::SpecPreset p = io::SpecPreset::fromJson(builtin[0].toJson());
        QCOMPARE(p.toJson(), builtin[0].toJson());
        QFile f(specs + "/web-1280x720.json");
        QVERIFY(f.open(QIODevice::ReadWrite));
        QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        o["width"] = 1000;
        o["layerNamePattern"] = "^(";  // Invalid regex: dropped, not fatal
        o["requiredCutFields"] = QJsonArray { "cut", "bogus", "cut" };
        f.resize(0);
        f.write(QJsonDocument(o).toJson());
        f.close();
        loaded = io::loadSpecPresets(specs);
        QCOMPARE(loaded.size(), 2);
        io::SpecPreset web;
        for (const auto &x : loaded)
            if (x.name == "Web 1280x720")
                web = x;
        QCOMPARE(web.width, 1000);
        QVERIFY(web.layerNamePattern.isEmpty());
        QCOMPARE(web.requiredCutFields, QStringList({ "cut" }));

        // A user preset and a nameless one.
        io::SpecPreset mine;
        mine.name = "Mine 4K";
        mine.width = 3840;
        QVERIFY(io::saveSpecPreset(mine, specs));
        QCOMPARE(io::loadSpecPresets(specs).size(), 3);
        QString err;
        QVERIFY(io::SpecPreset::fromJson(QJsonObject(), &err).name.isEmpty());
        QVERIFY(!err.isEmpty());
        QCOMPARE(io::specPresetFileName(mine), QString("mine-4k.json"));
    }

    void specCanvasFpsFramesAndCutFields()
    {
        Document doc;
        resetDoc(doc, 100, 60, 10, 24.0);
        io::SpecPreset p;
        p.name = "t";
        p.width = 1920;
        p.height = 1080;
        p.fps = 25;
        p.minFrames = 12;
        p.maxFrames = 100;
        p.requiredCutFields = { "title", "cut" };
        QStringList rules;
        for (const auto &v : io::checkSpec(doc.scene(), p))
            rules << v.rule;
        rules.sort();
        QCOMPARE(rules, QStringList({ "canvas", "cutField", "cutField", "fps", "frames" }));
        // Fixed: all clean.
        doc.setSceneSettings(1920, 1080, 25.0, 50, Qt::white);
        CutInfo c;
        c.title = "T";
        c.cut = "1";
        doc.setCutInfo(c);
        QVERIFY(io::checkSpec(doc.scene(), p).isEmpty());
        doc.setSceneSettings(1920, 1080, 25.0, 101, Qt::white);
        const auto v = io::checkSpec(doc.scene(), p);
        QCOMPARE(v.size(), 1);
        QCOMPARE(v[0].rule, QString("frames"));
        QVERIFY(v[0].message.contains("at most 100"));
        QCOMPARE(v[0].severity, io::SpecSeverity::Error);
        // A preset with nothing switched on accepts anything.
        QVERIFY(io::checkSpec(doc.scene(), io::SpecPreset()).isEmpty());
    }

    void specLayerNamesEmptyCelsHiddenAndDraft()
    {
        Document doc;
        resetDoc(doc, 100, 60, 8);
        Layer *a = addCelLayer(doc, "A", { "1", "1", "", "", "2", "2", "3", "3" });
        a->exposure[5] = "x"; // No such drawing; "3" below is an empty drawing.
        doc.setDrawing(a->uid, [&]() { Drawing d; d.name = "3"; return d; }(), "t");
        Layer *bad = addCelLayer(doc, "bad name", { "1", "1", "1", "1", "1", "1", "1", "1" });
        Layer *hidden = addCelLayer(doc, "H", { "1", "1", "1", "1", "1", "1", "1", "1" });
        doc.modifyLayer(hidden->uid, "t", [](Layer &l) { l.visible = false; });
        Layer *draft = addCelLayer(doc, "Dr", { "1" });
        doc.modifyLayer(draft->uid, "t", [](Layer &l) { l.draft = true; l.visible = false; });

        io::SpecPreset p;
        p.name = "t";
        p.layerNamePattern = "^[A-Z][A-Za-z0-9]*$";
        p.noEmptyCels = true;
        p.noHiddenLayers = true;
        p.noDraftLayers = true;
        const auto v = io::checkSpec(doc.scene(), p);
        auto find = [&](const QString &rule, Uid layer) {
            QVector<io::SpecViolation> out;
            for (const auto &x : v)
                if (x.rule == rule && x.layer == layer)
                    out << x;
            return out;
        };
        QCOMPARE(find("layerName", bad->uid).size(), 1);
        QVERIFY(find("layerName", bad->uid)[0].message.contains("bad name"));
        QCOMPARE(find("layerName", a->uid).size(), 0);
        QCOMPARE(find("layerName", draft->uid).size(), 0); // Drafts are not delivered

        const auto cels = find("emptyCel", a->uid);
        QCOMPARE(cels.size(), 3);
        QCOMPARE(cels[0].frame, 2); // Blank cells 3-4
        QVERIFY(cels[0].message.contains("frames 3-4"));
        QCOMPARE(cels[1].frame, 5); // Missing drawing "x"
        QCOMPARE(cels[1].drawing, QString("x"));
        QVERIFY(cels[1].message.contains("missing"));
        QCOMPARE(cels[2].drawing, QString("3")); // Empty drawing
        QVERIFY(cels[2].message.contains("empty"));
        QCOMPARE(find("emptyCel", bad->uid).size(), 0);

        QCOMPARE(find("hiddenLayer", hidden->uid).size(), 1);
        QCOMPARE(find("hiddenLayer", hidden->uid)[0].severity, io::SpecSeverity::Warning);
        QCOMPARE(find("hiddenLayer", draft->uid).size(), 0); // Hidden but flagged draft
        QCOMPARE(find("draftLayer", draft->uid).size(), 1);
    }

    void specPaletteRule()
    {
        Document doc;
        resetDoc(doc, 100, 60, 4);
        const QColor ink = doc.scene().palettes.palettes[0].swatches[0].color;
        Layer *ok = addCelLayer(doc, "Ok", { "1" }, ink.rgb(), 10);
        Layer *off = addCelLayer(doc, "Off", { "1" }, qRgb(1, 2, 3), 10);
        // Make sure (1,2,3) is not a palette colour in the default palette.
        for (const Swatch &s : doc.scene().palettes.palettes[0].swatches)
            QVERIFY(!(std::abs(s.color.red() - 1) <= 2 && std::abs(s.color.green() - 2) <= 2
                && std::abs(s.color.blue() - 3) <= 2));
        // Vector paint with an unknown colour id.
        Layer *vec = doc.addLayer(LayerType::Drawing, "Vec");
        Drawing d;
        d.name = "1";
        VectorStroke s;
        s.points = { { QPointF(0, 0) }, { QPointF(5, 5) } };
        s.color = 987654321;
        d.layer(ArtLayer::Colour).strokes.push_back(s);
        FillRegion fr;
        fr.color = 987654322;
        d.layer(ArtLayer::Colour).fills.push_back(fr);
        doc.setDrawing(vec->uid, d, "t");
        doc.setExposure(vec->uid, { "1", "", "", "" }, "t");

        io::SpecPreset p;
        p.name = "t";
        p.paletteOnly = true;
        const auto v = io::checkSpec(doc.scene(), p);
        int onOk = 0, onOff = 0, onVec = 0;
        for (const auto &x : v) {
            QCOMPARE(x.rule, QString("palette"));
            onOk += x.layer == ok->uid;
            onOff += x.layer == off->uid;
            onVec += x.layer == vec->uid;
            if (x.layer == off->uid) {
                QVERIFY(x.message.contains("100 pixels"));
                QVERIFY(x.message.contains("#010203"));
            }
            if (x.layer == vec->uid)
                QVERIFY(x.message.contains("2 colours"));
        }
        QCOMPARE(onOk, 0);
        QCOMPARE(onOff, 1);
        QCOMPARE(onVec, 1);
    }

    void lineGapDetection()
    {
        auto lines = [](int gap) {
            QImage m(120, 40, QImage::Format_Alpha8);
            m.fill(0);
            QPainter p(&m);
            p.setPen(QPen(QColor(255, 255, 255, 255), 3, Qt::SolidLine, Qt::FlatCap));
            p.drawLine(5, 20, 50, 20);
            p.drawLine(50 + gap, 20, 115, 20);
            return m;
        };
        // A 20 px gap: found once from each side, about 20 px wide.
        auto gaps = io::findLineGaps(lines(20), 10);
        QCOMPARE(gaps.size(), 2);
        for (const auto &g : gaps) {
            QVERIFY2(g.width >= 17 && g.width <= 22, qPrintable(QString::number(g.width)));
            QVERIFY(std::abs(g.end.y() - 20) <= 1 && std::abs(g.other.y() - 20) <= 1);
        }
        // A 6 px gap is within the limit of 10 (the fill closes it), but not within 3.
        QCOMPARE(io::findLineGaps(lines(6), 10).size(), 0);
        QCOMPARE(io::findLineGaps(lines(6), 3).size(), 2);
        // Far apart: not a gap, just two lines.
        QCOMPARE(io::findLineGaps(lines(70), 10).size(), 0);
        // A closed rectangle has no open ends.
        QImage box(60, 40, QImage::Format_Alpha8);
        box.fill(0);
        {
            QPainter p(&box);
            p.setPen(QPen(QColor(255, 255, 255, 255), 3));
            p.drawRect(10, 8, 40, 24);
        }
        QCOMPARE(io::findLineGaps(box, 5).size(), 0);
        // Open rectangle (one corner missing) near its own end: the end is not "other line".
        QVERIFY(io::findLineGaps(QImage(), 5).isEmpty());
    }

    void specLineGapRuleOnDrawings()
    {
        Document doc;
        resetDoc(doc, 200, 100, 4);
        Layer *l = doc.addLayer(LayerType::Drawing, "A");
        Drawing d;
        d.name = "1";
        BitmapCanvas &bc = d.layer(ArtLayer::Line).bitmap;
        bc.setImage(QImage(120, 40, QImage::Format_ARGB32_Premultiplied));
        bc.edit().fill(Qt::transparent);
        {
            QPainter p(&bc.edit());
            p.setPen(QPen(QColor(0, 0, 0), 3, Qt::SolidLine, Qt::FlatCap));
            p.drawLine(5, 20, 50, 20);
            p.drawLine(70, 20, 115, 20); // 20 px gap
        }
        bc.origin = QPointF(-60, -20);
        bc.scale = 1.0;
        doc.setDrawing(l->uid, d, "t");
        doc.setExposure(l->uid, { "1", "1", "1", "1" }, "t");
        io::SpecPreset p;
        p.name = "t";
        p.maxGapPx = 10;
        auto v = io::checkSpec(doc.scene(), p);
        QCOMPARE(v.size(), 2);
        QCOMPARE(v[0].rule, QString("lineGap"));
        QCOMPARE(v[0].severity, io::SpecSeverity::Warning);
        QCOMPARE(v[0].layer, l->uid);
        QCOMPARE(v[0].frame, 0);
        p.maxGapPx = 30; // Large gaps allowed
        QVERIFY(io::checkSpec(doc.scene(), p).isEmpty());
        // Reference layers are not checked.
        p.maxGapPx = 10;
        doc.modifyLayer(l->uid, "t", [](Layer &x) { x.reference = true; });
        QVERIFY(io::checkSpec(doc.scene(), p).isEmpty());
    }

    void specDialogGoToAndGate()
    {
        Document doc;
        resetDoc(doc, 100, 60, 10);
        Layer *a = addCelLayer(doc, "A", { "1", "", "", "", "1", "1", "1", "1", "1", "1" });
        addCelLayer(doc, "B", { "1" });
        doc.setCurrentLayer(doc.scene().drawingLayers().last()->uid);
        doc.setCurrentFrame(0);
        io::SpecPreset p;
        p.name = "Holes";
        p.noEmptyCels = true;
        QTemporaryDir dir;
        // The dialog reads the user's preset folder (test mode: a private location).
        QDir(io::specPresetDirectory()).removeRecursively();
        io::saveSpecPreset(p, io::specPresetDirectory());
        Preferences *prefs = Preferences::instance();
        prefs->setValue("spec/preset", "Holes");

        // Off: always allowed.
        prefs->setValue("spec/checkBeforeExport", false);
        QVERIFY(specGateAllows(&doc, nullptr));
        // On with a violation: the dialog lists it and "Go to" selects the layer and frame.
        prefs->setValue("spec/checkBeforeExport", true);
        int rows = 0;
        bool goEnabled = false;
        QTimer::singleShot(300, [&]() {
            for (QWidget *w : QApplication::topLevelWidgets()) {
                auto *dlg = qobject_cast<QDialog *>(w);
                if (!dlg || !dlg->isVisible())
                    continue;
                auto *tree = dlg->findChild<QTreeWidget *>();
                rows = tree ? tree->topLevelItemCount() : 0;
                for (auto *b : dlg->findChildren<QPushButton *>())
                    if (b->text() == "Go to") {
                        goEnabled = b->isEnabled();
                        b->click();
                    }
                dlg->reject();
            }
        });
        QVERIFY(!specGateAllows(&doc, nullptr)); // Cancelled
        QCOMPARE(rows, 1);
        QVERIFY(goEnabled);
        QCOMPARE(doc.currentLayerUid(), a->uid);
        QCOMPARE(doc.currentFrame(), 1);
        // Clean scene: no dialog, allowed.
        doc.setExposure(a->uid, { "1", "1", "1", "1", "1", "1", "1", "1", "1", "1" }, "t");
        QVERIFY(specGateAllows(&doc, nullptr));
        prefs->setValue("spec/checkBeforeExport", false);
        QDir(io::specPresetDirectory()).removeRecursively();
    }
};

QTEST_MAIN(TestExportCsp)
#include "tst_export_csp.moc"
