#include "app/Preferences.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "io/export/ExportWriters.h"
#include "io/export/GifEncoder.h"
#include "io/import/ImageImport.h"
#include "panels/library/LibraryOps.h"
#include "panels/reference/ReferenceOps.h"

#include <QBuffer>
#include <QImageReader>
#include <QJsonArray>
#include <QTemporaryDir>
#include <QTest>

using namespace wp;

namespace {
QImage solid(int w, int h, const QColor &c)
{
    QImage img(w, h, QImage::Format_ARGB32);
    img.fill(c);
    return img;
}
} // namespace

class TestIo : public QObject {
    Q_OBJECT

private slots:
    void gifRoundTrip()
    {
        QBuffer buf;
        buf.open(QIODevice::WriteOnly);
        io::GifEncoder::Options o;
        o.dither = false;
        o.globalPalette = true;
        io::GifEncoder enc(&buf, QSize(24, 16), 12.0, o);
        const QColor colors[] = { QColor(220, 30, 30), QColor(30, 200, 40), QColor(40, 60, 230) };
        for (const QColor &c : colors)
            QVERIFY(enc.addFrame(solid(24, 16, c)));
        QVERIFY(enc.finish());
        QCOMPARE(enc.frameCount(), 3);
        buf.close();
        buf.open(QIODevice::ReadOnly);
        QImageReader r(&buf, "gif");
        QVERIFY(r.canRead());
        QCOMPARE(r.imageCount(), 3);
        for (int i = 0; i < 3; ++i) {
            const QImage img = r.read().convertToFormat(QImage::Format_ARGB32);
            QCOMPARE(img.size(), QSize(24, 16));
            const QColor px = img.pixelColor(5, 5);
            QVERIFY(qAbs(px.red() - colors[i].red()) < 24);
            QVERIFY(qAbs(px.green() - colors[i].green()) < 24);
            QVERIFY(qAbs(px.blue() - colors[i].blue()) < 24);
        }
    }

    void gifTransparent()
    {
        QBuffer buf;
        buf.open(QIODevice::WriteOnly);
        io::GifEncoder::Options o;
        o.transparent = true;
        io::GifEncoder enc(&buf, QSize(8, 8), 24.0, o);
        QImage img = solid(8, 8, Qt::transparent);
        for (int x = 0; x < 4; ++x)
            for (int y = 0; y < 8; ++y)
                img.setPixelColor(x, y, QColor(255, 0, 0));
        QVERIFY(enc.addFrame(img));
        QVERIFY(enc.finish());
        buf.close();
        buf.open(QIODevice::ReadOnly);
        QImageReader r(&buf, "gif");
        const QImage out = r.read().convertToFormat(QImage::Format_ARGB32);
        QVERIFY(qAlpha(out.pixel(1, 1)) > 200);
        QVERIFY(qAlpha(out.pixel(6, 6)) < 50);
    }

    void spriteSheetJson()
    {
        QVector<QImage> frames;
        QStringList names;
        for (int i = 0; i < 5; ++i) {
            frames << solid(10, 8, QColor(i * 40, 0, 0));
            names << QStringLiteral("f%1").arg(i);
        }
        io::SpriteSheetOptions so;
        so.columns = 3;
        so.padding = 2;
        const io::SpriteSheet sheet = io::buildSpriteSheet(frames, names, 24.0, so, QStringLiteral("a.png"));
        QVERIFY(sheet.isValid());
        QVERIFY(sheet.image.width() >= 3 * 10);
        QVERIFY(sheet.image.height() >= 2 * 8);
        const QJsonValue fr = sheet.json.value(QStringLiteral("frames"));
        const int count = fr.isArray() ? fr.toArray().size() : fr.toObject().size();
        QCOMPARE(count, 5);
        QVERIFY(sheet.json.contains(QStringLiteral("meta")));
    }

    void sequenceNames()
    {
        QCOMPARE(io::sequenceFileName(QStringLiteral("/x/name.png"), 3, QStringLiteral("png")),
            QStringLiteral("/x/name_0004.png"));
        QCOMPARE(io::stripExtension(QStringLiteral("/x/name.png")), QStringLiteral("/x/name"));
    }

    void pngSequenceExport()
    {
        QTemporaryDir dir;
        Document doc;
        io::ExportSettings s;
        s.format = io::ExportFormat::PngSequence;
        s.from = 0;
        s.to = 2;
        s.scale = 0.1;
        s.path = dir.filePath(QStringLiteral("anim.png"));
        QString err;
        QVERIFY2(io::exportScene(doc.scene(), s, {}, &err), qPrintable(err));
        for (const char *n : { "anim_0001.png", "anim_0002.png", "anim_0003.png" })
            QVERIFY(QFile::exists(dir.filePath(QString::fromLatin1(n))));
        QVERIFY(!QFile::exists(dir.filePath(QStringLiteral("anim_0004.png"))));
    }

    // New drawing layers and sub-layers are raster by default; projects that
    // were saved before that default changed still open with their modes.
    void newLayersDefaultToBitmap()
    {
        Document doc;
        Layer *l = doc.addLayer(LayerType::Drawing);
        QVERIFY(l);
        for (int i = 0; i < kArtLayerCount; ++i)
            QCOMPARE(l->artMode[size_t(i)], ArtMode::Bitmap);
        const Uid sub = doc.addSubLayer(
            l->uid, QStringLiteral("Clean"), SubLayerDef::Role::Normal, ArtLayer::Line, ArtMode::Bitmap);
        QCOMPARE(l->subLayer(sub)->mode, ArtMode::Bitmap);
        QCOMPARE(SubLayerDef().mode, ArtMode::Bitmap);

        // Saved modes round-trip unchanged, vector included.
        l->artMode[size_t(ArtLayer::Line)] = ArtMode::Vector;
        const std::unique_ptr<Layer> back = io::layerFromJson(io::layerToJson(*l));
        QCOMPARE(back->artMode[size_t(ArtLayer::Line)], ArtMode::Vector);
        QCOMPARE(back->artMode[size_t(ArtLayer::Colour)], ArtMode::Bitmap);
        QCOMPARE(back->subLayer(sub)->mode, ArtMode::Bitmap);
    }

    void legacyFilesWithoutArtModesLoadAsVector()
    {
        Document doc;
        Layer *l = doc.addLayer(LayerType::Drawing);
        doc.addSubLayer(
            l->uid, QStringLiteral("Old"), SubLayerDef::Role::Normal, ArtLayer::Line, ArtMode::Bitmap);
        QJsonObject o = io::layerToJson(*l);
        // Files from before art modes were stored, or with a short array.
        o.remove(QStringLiteral("artMode"));
        QJsonArray subs = o.value(QStringLiteral("subLayers")).toArray();
        QJsonObject so = subs.at(0).toObject();
        so.remove(QStringLiteral("mode"));
        subs[0] = so;
        o[QStringLiteral("subLayers")] = subs;
        std::unique_ptr<Layer> back = io::layerFromJson(o);
        for (int i = 0; i < kArtLayerCount; ++i)
            QCOMPARE(back->artMode[size_t(i)], ArtMode::Vector);
        QCOMPARE(back->subLayers.at(0).mode, ArtMode::Vector);

        o[QStringLiteral("artMode")] = QJsonArray { int(ArtMode::Bitmap) };
        back = io::layerFromJson(o);
        QCOMPARE(back->artMode[0], ArtMode::Bitmap);
        QCOMPARE(back->artMode[1], ArtMode::Vector);
    }

    void importImageLayer()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("hero.png"));
        QVERIFY(solid(40, 30, Qt::red).save(path));
        Document doc;
        const int before = doc.rootLayer()->children.size();
        io::ImageImportOptions opt;
        Layer *l = io::importImageAsLayer(&doc, path, opt);
        QVERIFY(l);
        QCOMPARE(l->name, QStringLiteral("hero"));
        QCOMPARE(doc.rootLayer()->children.size(), before + 1);
        const Drawing *d = l->drawingAt(0);
        QVERIFY(d);
        QVERIFY(!d->art[int(opt.artLayer)].bitmap.isNull());
        doc.undoStack()->undo();
        QCOMPARE(doc.rootLayer()->children.size(), before);
        doc.undoStack()->redo();
        QCOMPARE(doc.rootLayer()->children.size(), before + 1);
    }

    void importSequence()
    {
        QTemporaryDir dir;
        QStringList files;
        for (int i = 1; i <= 12; ++i) {
            const QString p = dir.filePath(QStringLiteral("img%1.png").arg(i));
            QVERIFY(solid(8, 8, QColor(i * 10, 0, 0)).save(p));
            files << p;
        }
        const QStringList sorted = io::naturalSorted(files);
        QVERIFY(sorted.first().endsWith(QStringLiteral("img1.png")));
        QVERIFY(sorted.at(1).endsWith(QStringLiteral("img2.png")));
        QVERIFY(sorted.last().endsWith(QStringLiteral("img12.png")));
        Document doc;
        Layer *l = io::importImageSequence(&doc, sorted, {}, true);
        QVERIFY(l);
        QVERIFY(doc.scene().frameCount >= 12);
        QVERIFY(!l->drawingNameAt(0).isEmpty());
        QVERIFY(l->drawingNameAt(0) != l->drawingNameAt(1));
        QVERIFY(!l->drawingNameAt(11).isEmpty());
    }

    void templateInsertMerges()
    {
        QTemporaryDir dir;
        Document src;
        Layer *l = src.currentLayer();
        QVERIFY(l);
        const QString file = library::saveLayerToLibrary(&src, *l, dir.path(), QStringLiteral("thing"));
        QVERIFY(!file.isEmpty());

        Document dst; // Different default palette uid
        const int pals = dst.scene().palettes.palettes.size();
        Layer *ins = library::insertTemplate(&dst, file);
        QVERIFY(ins);
        QVERIFY(ins->uid != l->uid);
        QVERIFY(dst.scene().palettes.palettes.size() >= pals);
        // Inserting twice gives distinct layers.
        Layer *ins2 = library::insertTemplate(&dst, file);
        QVERIFY(ins2 && ins2->uid != ins->uid);
        const int n = dst.rootLayer()->children.size();
        dst.undoStack()->undo();
        QCOMPARE(dst.rootLayer()->children.size(), n - 1);
    }

    void referencePickColor()
    {
        Document doc;
        const ColorId a = reference::pickColor(&doc, QColor(1, 2, 3));
        QVERIFY(a);
        QCOMPARE(doc.currentColor(), a);
        QCOMPARE(reference::pickColor(&doc, QColor(1, 2, 3)), a); // Reused
        doc.undoStack()->undo();
        QVERIFY(!doc.scene().palettes.findColor(QColor(1, 2, 3)));
    }
};

QTEST_MAIN(TestIo)
#include "tst_io.moc"
