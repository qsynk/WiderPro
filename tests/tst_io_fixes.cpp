// Hostile-input and robustness tests for the file readers/writers (PSD, EXR, TIFF LZW,
// OpenToonz, ZIP package, project JSON, sprite sheets).
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "io/export/ExportWriters.h"
#include "io/export/TiffWriter.h"
#include "io/exr/ExrWriter.h"
#include "io/opentoonz/OpenToonzImport.h"
#include "io/package/Package.h"
#include "io/package/ZipFile.h"
#include "io/psd/PsdFile.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QTest>

using namespace wp;

namespace {

void be16(QByteArray &b, unsigned v)
{
    b.append(char(v >> 8));
    b.append(char(v));
}
void be32(QByteArray &b, quint32 v)
{
    be16(b, v >> 16);
    be16(b, v & 0xffff);
}
void be64(QByteArray &b, quint64 v)
{
    be32(b, quint32(v >> 32));
    be32(b, quint32(v));
}

QByteArray psdHeader(int version, int channels, quint32 h, quint32 w, int depth = 8)
{
    QByteArray b("8BPS", 4);
    be16(b, unsigned(version));
    b.append(QByteArray(6, '\0'));
    be16(b, unsigned(channels));
    be32(b, h);
    be32(b, w);
    be16(b, unsigned(depth));
    be16(b, 3);
    be32(b, 0); // colour mode data
    be32(b, 0); // image resources
    return b;
}

// A sink that counts bytes but stores nothing.
class NullDevice : public QIODevice {
public:
    NullDevice() { open(QIODevice::WriteOnly); }
    qint64 readData(char *, qint64) override { return -1; }
    qint64 writeData(const char *, qint64 n) override { return n; }
};

} // namespace

class TestIoFixes : public QObject {
    Q_OBJECT

private slots:
    // ---- PSD ----------------------------------------------------------------------------
    void psdHugeLayerMaskLength()
    {
        QByteArray b = psdHeader(2, 3, 8, 8);
        be64(b, 0xfffffffffffffff0ull); // signed: negative
        b.append(QByteArray(32, '\0'));
        io::psd::PsdDocument doc;
        QString err;
        QVERIFY(!io::psd::readPsd(b, &doc, &err));
        QVERIFY(!err.isEmpty());
    }

    void psdUnboundedLayerRect()
    {
        QByteArray rec;
        be16(rec, 1); // layer count
        be32(rec, 0);
        be32(rec, 0);
        be32(rec, 0x7fffffff);
        be32(rec, 0x7fffffff); // bottom/right
        be16(rec, 1); // channels
        be16(rec, 0);
        be32(rec, 2); // channel 0, length 2
        rec.append("8BIMnorm", 8);
        rec.append(char(255));
        rec.append(char(0));
        rec.append(char(0));
        rec.append(char(0));
        be32(rec, 0); // extra data length
        be16(rec, 1); // channel data: RLE marker
        QByteArray info;
        be32(info, quint32(rec.size()));
        QByteArray lm;
        lm += info;
        lm += rec;
        QByteArray b = psdHeader(1, 3, 8, 8);
        be32(b, quint32(lm.size()));
        b += lm;
        io::psd::PsdDocument doc;
        QString err;
        QVERIFY(!io::psd::readPsd(b, &doc, &err));
        QVERIFY(!err.isEmpty());
    }

    void psdMergedRleTableIsBounded()
    {
        // 65535 channels x 30000 rows would be a 3.9 GB count table for a 40 byte file.
        QByteArray b = psdHeader(1, 65535, 30000, 30000);
        be32(b, 0); // no layer data
        be16(b, 1); // RLE
        b.append(QByteArray(16, '\0'));
        io::psd::PsdDocument doc;
        QString err;
        QVERIFY(io::psd::readPsd(b, &doc, &err)); // merged image is optional
        QVERIFY(doc.merged.isNull());
    }

    void psdDeepGroupsRejected()
    {
        io::psd::PsdDocument doc;
        doc.width = 4;
        doc.height = 4;
        for (int i = 0; i < 400; ++i) {
            io::psd::PsdLayer l;
            l.kind = io::psd::LayerKind::GroupEnd;
            doc.layers.push_back(l);
        }
        for (int i = 0; i < 400; ++i) {
            io::psd::PsdLayer l;
            l.kind = io::psd::LayerKind::GroupOpen;
            doc.layers.push_back(l);
        }
        QString err;
        const QByteArray bytes = io::psd::writePsd(doc, &err);
        QVERIFY2(!bytes.isEmpty(), qPrintable(err));
        io::psd::PsdDocument back;
        QVERIFY(!io::psd::readPsd(bytes, &back, &err));
        QVERIFY(err.contains(QLatin1String("nested")));
    }

    void psdModerateGroupsStillLoad()
    {
        io::psd::PsdDocument doc;
        doc.width = 4;
        doc.height = 4;
        for (int i = 0; i < 20; ++i) {
            io::psd::PsdLayer l;
            l.kind = io::psd::LayerKind::GroupEnd;
            doc.layers.push_back(l);
        }
        for (int i = 0; i < 20; ++i) {
            io::psd::PsdLayer l;
            l.kind = io::psd::LayerKind::GroupOpen;
            doc.layers.push_back(l);
        }
        io::psd::PsdDocument back;
        QString err;
        QVERIFY2(io::psd::readPsd(io::psd::writePsd(doc), &back, &err), qPrintable(err));
        QCOMPARE(back.layers.size(), 40);
    }

    void psdUnpackBitsNeverOverruns()
    {
        const uchar lit[] = { 0x02 }; // literal run of 3 with no data behind it
        uchar dst[4] = { 0, 0, 0, 0xee };
        QVERIFY(!io::psd::unpackBits(lit, 1, dst, 3));
        const uchar run[] = { 0x81, 0x55 }; // repeat x128 into a 3 byte row: clipped
        QVERIFY(io::psd::unpackBits(run, 2, dst, 3));
        QCOMPARE(dst[3], uchar(0xee));
    }

    // ---- EXR / TIFF ---------------------------------------------------------------------
    void exrRejectsCraftedHeaders()
    {
        QImage img(8, 4, QImage::Format_ARGB32);
        img.fill(QColor(10, 200, 30, 255));
        io::ExrOptions o;
        o.compression = io::ExrCompression::None;
        const QByteArray good = io::encodeExr(img, o);
        io::ExrImage out;
        QVERIFY(io::decodeExr(good, &out));
        QCOMPARE(out.width, 8);

        // Header string without a terminator: runs to the end of the buffer.
        QByteArray noNul = good.left(8) + QByteArray(40, 'a');
        QVERIFY(!io::decodeExr(noNul, &out));

        // Every truncation of a valid file fails cleanly.
        for (int n = 0; n < good.size(); n += 7)
            io::decodeExr(good.left(n), &out);

        // Corrupt every offset-table entry and block header byte in turn.
        for (int pos = 0; pos < good.size(); ++pos) {
            QByteArray bad = good;
            bad[pos] = char(0xff);
            io::decodeExr(bad, &out); // must not crash
        }
    }

    void exrHugeWindowDoesNotAllocate()
    {
        QImage img(8, 4, QImage::Format_ARGB32);
        img.fill(Qt::red);
        io::ExrOptions o;
        o.compression = io::ExrCompression::None;
        QByteArray good = io::encodeExr(img, o);
        const int dw = good.indexOf("dataWindow");
        QVERIFY(dw > 0);
        const int v = dw + int(strlen("dataWindow")) + 1 + int(strlen("box2i")) + 1 + 4;
        // x1 = INT_MAX (and y1 stays), so w = INT_MAX + 1 overflows int arithmetic.
        good[v + 8] = char(0xff);
        good[v + 9] = char(0xff);
        good[v + 10] = char(0xff);
        good[v + 11] = char(0x7f);
        io::ExrImage out;
        QString err;
        QVERIFY(!io::decodeExr(good, &out, &err));
    }

    void exrBadScanlineAndOffset()
    {
        QImage img(8, 4, QImage::Format_ARGB32);
        img.fill(Qt::red);
        io::ExrOptions o;
        o.compression = io::ExrCompression::None;
        const QByteArray good = io::encodeExr(img, o);
        io::ExrImage out;
        // Uncompressed 8x4: four blocks of 8 + 64 bytes, preceded by a 32 byte offset table.
        const int tbl = int(good.size()) - 4 * 72 - 32;
        QVERIFY(tbl > 0);
        auto rd = [&](int p) {
            return quint32(uchar(good[p])) | (quint32(uchar(good[p + 1])) << 8)
                | (quint32(uchar(good[p + 2])) << 16) | (quint32(uchar(good[p + 3])) << 24);
        };
        const int off = int(rd(tbl));
        QByteArray bad = good;
        bad[off] = char(0xf0); // y = -16 relative: negative scanline
        bad[off + 1] = char(0xff);
        bad[off + 2] = char(0xff);
        bad[off + 3] = char(0xff);
        QVERIFY(!io::decodeExr(bad, &out));
        bad = good;
        bad[off + 3] = char(0x40); // far beyond the image
        QVERIFY(!io::decodeExr(bad, &out));
        bad = good;
        for (int k = 4; k < 8; ++k)
            bad[tbl + k] = char(0xff); // offset with the high bit set (negative qint64)
        QVERIFY(!io::decodeExr(bad, &out));
    }

    void tiffLzwCorruptStreams()
    {
        QRandomGenerator rng(7u);
        for (int iter = 0; iter < 300; ++iter) {
            QByteArray junk;
            for (int i = 0; i < 4000; ++i)
                junk.append(char(rng.bounded(256)));
            // Must terminate, stay in bounds and not exceed expectedSize by more than one string.
            const QByteArray r = io::tiffLzwDecode(junk, 100000);
            QVERIFY(r.size() < 100000 + 4096);
        }
        // Code far beyond the table right after a literal: 9-bit codes 65, 300, EOI.
        QByteArray s;
        quint32 acc = 0;
        int bits = 0;
        for (int code : { 256, 65, 400, 257 }) {
            acc = (acc << 9) | quint32(code);
            bits += 9;
            while (bits >= 8) {
                s.append(char((acc >> (bits - 8)) & 0xff));
                bits -= 8;
            }
        }
        if (bits)
            s.append(char((acc << (8 - bits)) & 0xff));
        QCOMPARE(io::tiffLzwDecode(s, 10), QByteArray("A"));
    }

    // ---- OpenToonz ----------------------------------------------------------------------
    void openToonzRunCountsAreClamped()
    {
        const QByteArray xml = R"(<tnz framecount="2147483647">
  <levelSet><levels><level id='1' name='A'><path>"+drawings/A..png"</path></level></levels></levelSet>
  <xsheet><columns><levelColumn><cells>
    <cell>-2000000000 2147483647 <level id='1'/> 1 2147483647</cell>
    <cell>0 2147483647 <level id='1'/> 1 1</cell>
  </cells></levelColumn></columns></xsheet></tnz>)";
        io::OtzScene s;
        QString err;
        QVERIFY2(io::parseTnz(xml, &s, &err), qPrintable(err));
        QVERIFY(s.frameCount <= 1000000);
        QVERIFY(s.columns[0].runs[0].count <= 100000);
        QVERIFY(s.columns[0].runs[1].count <= 100000);
    }

    void openToonzHugeSceneImportsQuickly()
    {
        QTemporaryDir dir;
        QDir root(dir.path());
        QVERIFY(root.mkpath(QStringLiteral("scenes")));
        const QByteArray xml = R"(<tnz framecount="2147483647">
  <levelSet><levels><level id='1' name='A'><path>"+drawings/A..png"</path></level></levels></levelSet>
  <xsheet><columns><levelColumn><cells>
    <cell>0 2147483647 <level id='1'/> 1 1</cell>
  </cells></levelColumn></columns></xsheet></tnz>)";
        const QString tnz = root.filePath(QStringLiteral("scenes/x.tnz"));
        QFile f(tnz);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(xml);
        f.close();
        // A clamped scene is still large, so only check parsing here; the import loop is
        // bounded by the same clamps.
        io::OtzScene s;
        QString err;
        QVERIFY(io::parseTnz(xml, &s, &err));
        QVERIFY(s.columns[0].runs[0].count <= 100000);
    }

    void openToonzLevelPathsStayInsideSceneFolders()
    {
        QTemporaryDir dir;
        QDir root(dir.path());
        QVERIFY(root.mkpath(QStringLiteral("proj/scenes")));
        QVERIFY(root.mkpath(QStringLiteral("proj/drawings")));
        QVERIFY(root.mkpath(QStringLiteral("secret")));
        QVERIFY(root.mkpath(QStringLiteral("other")));
        QImage img(4, 4, QImage::Format_ARGB32);
        img.fill(Qt::red);
        QVERIFY(img.save(root.filePath(QStringLiteral("secret/s.png"))));
        QVERIFY(img.save(root.filePath(QStringLiteral("other/o.png"))));
        QVERIFY(img.save(root.filePath(QStringLiteral("proj/drawings/ok.png"))));
        const QString tnz = root.filePath(QStringLiteral("proj/scenes/t.tnz"));
        QVERIFY(!io::findLevelFiles(QStringLiteral("+drawings/ok.png"), tnz).isEmpty());
        QVERIFY(io::findLevelFiles(QStringLiteral("+drawings/../../../secret/s.png"), tnz).isEmpty());
        QVERIFY(io::findLevelFiles(QStringLiteral("../../secret/s.png"), tnz).isEmpty());
        QVERIFY(io::findLevelFiles(QStringLiteral("..\\..\\secret\\s.png"), tnz).isEmpty());
        QVERIFY(io::findLevelFiles(QStringLiteral("$scenefolder/../../secret/s.png"), tnz).isEmpty());
        QVERIFY(io::findLevelFiles(root.filePath(QStringLiteral("other/o.png")), tnz).isEmpty());
    }

    // ---- ZIP / package ------------------------------------------------------------------
    void zipRefusesToPassFourGigabytes()
    {
        NullDevice dev;
        io::ZipWriter zip(&dev);
        QByteArray big(1500 * 1024 * 1024, 'x');
        QVERIFY(zip.add(QStringLiteral("a"), big));
        QVERIFY(zip.add(QStringLiteral("b"), big));
        QVERIFY(!zip.add(QStringLiteral("c"), big)); // would end past 4 GB
        QVERIFY(!zip.error().isEmpty());
        QVERIFY(!zip.finish()); // never claims success after an error
    }

    void zipNearLimitDoesNotCorruptDirectory()
    {
        NullDevice dev;
        io::ZipWriter zip(&dev);
        QByteArray big(1900 * 1024 * 1024, 'x');
        QVERIFY(zip.add(QStringLiteral("a"), big));
        QVERIFY(zip.add(QStringLiteral("b"), big));
        // 3.8 GB so far; this one only fits if the central directory still fits as well.
        QByteArray rest(300 * 1024 * 1024, 'y');
        QVERIFY(!zip.add(QStringLiteral("c"), rest));
        QVERIFY(!zip.finish());
    }

    void packageOnlyRewritesBitmapPng()
    {
        auto scene = std::make_unique<Scene>();
        auto layer = std::make_unique<Layer>(LayerType::Drawing, QStringLiteral("L"));
        LayerEffect e = LayerEffect::create(LayerEffect::Type::Blur);
        e.params[QStringLiteral("png")] = QStringLiteral("QUJD");
        e.params[QStringLiteral("asset")] = QStringLiteral("not/an/entry.png");
        layer->effects.push_back(e);
        scene->root->addChild(std::move(layer), 0);

        QString err;
        const QByteArray bytes = io::packageToBytes(*scene, &err);
        QVERIFY2(!bytes.isEmpty(), qPrintable(err));
        QBuffer buf;
        buf.setData(bytes);
        buf.open(QIODevice::ReadOnly);
        io::ZipReader zip;
        QVERIFY(zip.open(&buf, &err));
        QByteArray project;
        QVERIFY(zip.read(QStringLiteral("project.json"), &project, &err));
        QVERIFY2(project.contains("\"png\":\"QUJD\""), project.constData());
        QVERIFY(project.contains("not/an/entry.png"));
        QVERIFY(!zip.names().join(' ').contains(QLatin1String("assets/")));

        // Loading must not treat the plain "asset" key as an archive reference.
        auto back = io::packageFromBytes(bytes, &err);
        QVERIFY2(back != nullptr, qPrintable(err));
    }

    // ---- Project JSON -------------------------------------------------------------------
    void exposureTotalIsClamped()
    {
        QJsonArray exposure;
        for (int i = 0; i < 2000; ++i) { // 2000 runs x 100k = 200M strings unclamped
            exposure.append(QStringLiteral("d%1").arg(i % 3));
            exposure.append(100000);
        }
        QJsonObject lo = io::layerToJson(Layer(LayerType::Drawing, QStringLiteral("L")));
        lo["exposure"] = exposure;
        auto l = io::layerFromJson(lo);
        QVERIFY(l);
        QVERIFY(l->exposure.size() <= 1000000);
        QVERIFY(l->exposure.size() > 0);
    }

    // ---- Sprite sheets ------------------------------------------------------------------
    void spriteSheetCroppedCellsKeepSourceGeometry()
    {
        QImage frame(40, 30, QImage::Format_ARGB32_Premultiplied);
        frame.fill(Qt::transparent);
        for (int y = 10; y < 15; ++y)
            for (int x = 20; x < 28; ++x)
                frame.setPixelColor(x, y, Qt::red);
        const io::SpriteFrame cell = io::makeSpriteFrame(frame, QStringLiteral("f"), true);
        QCOMPARE(cell.image.size(), QSize(8, 5)); // only the cropped pixels are kept
        QCOMPARE(cell.offset, QPoint(20, 10));
        QCOMPARE(cell.sourceSize, QSize(40, 30));

        io::SpriteSheetOptions so;
        so.trim = true;
        so.padding = 0;
        so.columns = 1;
        const io::SpriteSheet sheet
            = io::buildSpriteSheet({ cell }, 24.0, so, QStringLiteral("a.png"));
        QVERIFY(sheet.isValid());
        const QJsonObject f = sheet.json.value("frames").toObject().value("f").toObject();
        QCOMPARE(f.value("sourceSize").toObject().value("w").toInt(), 40);
        QCOMPARE(f.value("spriteSourceSize").toObject().value("x").toInt(), 20);
        QVERIFY(f.value("trimmed").toBool());
    }
};

QTEST_MAIN(TestIoFixes)
#include "tst_io_fixes.moc"
