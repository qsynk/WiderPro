// Brush files of several kinds, made here byte by byte: what is read out of
// them, and that damaged, cut or locked files only give a message.

#include "core/BrushLibrary.h"
#include "io/brushes/BrushImport.h"
#include "io/brushes/Plist.h"
#include "io/package/ZipFile.h"

#include <QBuffer>
#include <QImage>
#include <QTemporaryDir>
#include <QTest>

#include <cstring>

using namespace wp;

namespace {

void be(QByteArray &to, quint64 v, int bytes)
{
    for (int i = bytes - 1; i >= 0; --i)
        to.append(char((v >> (8 * i)) & 0xff));
}

// A binary property list writer: maps, lists, strings, numbers, references.
struct Plists {
    QVector<QByteArray> objects;

    static QByteArray head(int type, quint64 n)
    {
        QByteArray b;
        if (n < 15) {
            b.append(char((type << 4) | n));
        } else {
            b.append(char((type << 4) | 15));
            b.append(char(0x12));
            be(b, n, 4);
        }
        return b;
    }
    int add(const QVariant &v)
    {
        const int at = int(objects.size());
        objects.push_back({});
        QByteArray b;
        if (v.metaType() == QMetaType::fromType<PlistRef>()) {
            b.append(char(0x83));
            be(b, v.value<PlistRef>().index, 4);
        } else if (v.typeId() == QMetaType::Bool) {
            b.append(char(v.toBool() ? 9 : 8));
        } else if (v.typeId() == QMetaType::LongLong || v.typeId() == QMetaType::Int) {
            b.append(char(0x13));
            be(b, quint64(v.toLongLong()), 8);
        } else if (v.typeId() == QMetaType::Double) {
            b.append(char(0x23));
            const double d = v.toDouble();
            quint64 bits;
            std::memcpy(&bits, &d, 8);
            be(b, bits, 8);
        } else if (v.typeId() == QMetaType::QVariantList) {
            const QVariantList list = v.toList();
            b = head(0xA, quint64(list.size()));
            for (const QVariant &x : list)
                be(b, quint64(add(x)), 4);
        } else if (v.typeId() == QMetaType::QVariantMap) {
            const QVariantMap map = v.toMap();
            b = head(0xD, quint64(map.size()));
            for (auto it = map.begin(); it != map.end(); ++it)
                be(b, quint64(add(it.key())), 4);
            for (auto it = map.begin(); it != map.end(); ++it)
                be(b, quint64(add(it.value())), 4);
        } else {
            const QByteArray s = v.toString().toUtf8();
            b = head(0x5, quint64(s.size())) + s;
        }
        objects[at] = b;
        return at;
    }
    static QByteArray write(const QVariant &root)
    {
        Plists w;
        w.add(root);
        QByteArray out("bplist00");
        QVector<quint64> offsets;
        for (const QByteArray &o : std::as_const(w.objects)) {
            offsets << quint64(out.size());
            out += o;
        }
        const quint64 table = quint64(out.size());
        for (quint64 o : std::as_const(offsets))
            be(out, o, 4);
        out += QByteArray(6, '\0');
        out.append(char(4));
        out.append(char(4));
        be(out, quint64(w.objects.size()), 8);
        be(out, 0, 8);
        be(out, table, 8);
        return out;
    }
};

// A keyed archive holding one object with these settings.
QByteArray archive(QVariantMap settings, const QString &name)
{
    settings.insert("name", QVariant::fromValue(PlistRef { 2 }));
    settings.insert("$class", QVariant::fromValue(PlistRef { 3 }));
    return Plists::write(QVariantMap { { "$archiver", "NSKeyedArchiver" },
        { "$top", QVariantMap { { "root", QVariant::fromValue(PlistRef { 1 }) } } },
        { "$objects",
            QVariantList { "$null", settings, name, QVariantMap { { "$classname", "Brush" } } } } });
}

QByteArray png(int w, int h, int grey, const QString &key = {}, const QString &text = {})
{
    QImage img(w, h, QImage::Format_Grayscale8);
    img.fill(QColor(grey, grey, grey));
    if (!key.isEmpty())
        img.setText(key, text);
    QByteArray out;
    QBuffer buffer(&out);
    buffer.open(QIODevice::WriteOnly);
    img.save(&buffer, "PNG");
    return out;
}

QByteArray zip(const QVector<std::pair<QString, QByteArray>> &files)
{
    QByteArray out;
    QBuffer buffer(&out);
    buffer.open(QIODevice::WriteOnly);
    io::ZipWriter writer(&buffer);
    for (const auto &[name, data] : files)
        writer.add(name, data);
    writer.finish();
    return out;
}

QByteArray gbr(int w, int h, const QString &name, int spacing, char value)
{
    const QByteArray n = name.toUtf8() + '\0';
    QByteArray out;
    be(out, quint64(28 + n.size()), 4);
    be(out, 2, 4);
    be(out, quint64(w), 4);
    be(out, quint64(h), 4);
    be(out, 1, 4);
    out += "GIMP";
    be(out, quint64(spacing), 4);
    return out + n + QByteArray(w * h, value);
}

QByteArray gih()
{
    return "Pipe\n3 ncells:3 rank0:3 sel0:incremental\n" + gbr(8, 8, "a", 40, char(255))
        + gbr(8, 8, "b", 40, char(128)) + gbr(8, 8, "c", 40, char(64));
}

const char *kPreset
    = "<Preset name=\"Soft_Blob\" paintopid=\"paintbrush\"><param name=\"OpacityValue\">0.5</param>"
      "<param name=\"brush_definition\"><![CDATA[<Brush type=\"auto_brush\" spacing=\"0.3\">"
      "<MaskGenerator diameter=\"64\" ratio=\"0.5\" hfade=\"0.25\"/></Brush>]]></param></Preset>";

QByteArray oneArchive(const QString &name)
{
    return zip({ { "Brush.archive",
                     archive({ { "plotSpacing", 0.4 }, { "maxSize", 0.5 }, { "shapeScatter", 0.5 },
                                 { "shapeRotation", 1.0 }, { "shapeCount", qlonglong(3) },
                                 { "dynamicsPressureSize", 0.8 }, { "dynamicsPressureOpacity", 0.5 },
                                 { "grainDepth", 0.7 }, { "maxOpacity", 0.75 }, { "wetEdges", 0.5 } },
                         name) },
        { "Shape.png", png(32, 32, 255) }, { "Grain.png", png(16, 16, 128) } });
}

} // namespace

class TestBrushImport : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

private slots:
    void initTestCase() { BrushLibrary::instance()->setUserFolder(m_dir.path()); }

    void anArchivedBrushKeepsItsSettings()
    {
        const BrushImport got = readBrushData(oneArchive("Fern"), "Fern.brush");
        QCOMPARE(got.error, QString());
        QCOMPARE(got.brushes.size(), 1);
        const BrushPreset &p = got.brushes[0];
        QCOMPARE(p.name, "Fern");
        QCOMPARE(p.spacing, 0.4);
        QCOMPARE(p.size, 30.0);
        QCOMPARE(p.tip.angleJitter, 90.0);
        QCOMPARE(p.tip.angleInput, PenInput::StrokeDirection);
        QCOMPARE(p.count, 3);
        QCOMPARE(p.opacity, 0.75);
        QCOMPARE(p.sizeDynamic.input, PenInput::Pressure);
        QCOMPARE(p.sizeDynamic.minimum, 0.2);
        QCOMPARE(p.opacityDynamic.minimum, 0.5);
        QCOMPARE(p.tip.image.size(), QSize(32, 32));
        QCOMPARE(p.texture.image.size(), QSize(16, 16));
        QCOMPARE(p.texture.strength, 0.7);
        QVERIFY(got.notes.join(' ').contains("edges", Qt::CaseInsensitive)
            || got.notes.join(' ').contains("Wet"));
    }

    void aSetKeepsItsNameOrderAndFolders()
    {
        const QByteArray list = "<?xml version=\"1.0\"?><plist version=\"1.0\"><dict><key>name</key>"
                                "<string>Garden</string><key>brushes</key><array><string>B</string>"
                                "<string>A</string></array></dict></plist>";
        const QByteArray data = zip({ { "brushset.plist", list },
            { "A/Brush.archive", archive({}, "Second") }, { "B/Brush.archive", archive({}, "First") },
            { "B/Reset/Brush.archive", archive({}, "old") }, { "B/Sub01/Brush.archive", archive({}, "dual") } });
        const BrushImport got = readBrushData(data, "x.brushset");
        QCOMPARE(got.brushes.size(), 2);
        QCOMPARE(got.brushes[0].name, "First");
        QCOMPARE(got.brushes[1].name, "Second");
        QCOMPARE(got.brushes[0].group, "Garden");
        QVERIFY(got.notes.join(' ').contains("second brush"));
    }

    void tipFilesAndPipes()
    {
        BrushImport got = readBrushData(gbr(12, 6, "Dab", 35, char(200)), "d.gbr");
        QCOMPARE(got.brushes.size(), 1);
        QCOMPARE(got.brushes[0].name, "Dab");
        QCOMPARE(got.brushes[0].spacing, 0.35);
        QCOMPARE(got.brushes[0].tip.image.size(), QSize(12, 6));
        QCOMPARE(qGray(got.brushes[0].tip.image.pixel(3, 3)), 200);
        got = readBrushData(gih(), "p.gih");
        QCOMPARE(got.brushes.size(), 1);
        QCOMPARE(got.brushes[0].tip.imageCount(), 3);
        QCOMPARE(got.brushes[0].tip.pick, BrushTip::Pick::InOrder);
    }

    void presetsInPicturesAndBundles()
    {
        const QByteArray kpp = png(40, 40, 10, "preset", kPreset);
        BrushImport got = readBrushData(kpp, "blob.kpp");
        QCOMPARE(got.error, QString());
        QCOMPARE(got.brushes[0].name, "Soft Blob");
        QCOMPARE(got.brushes[0].size, 64.0);
        QCOMPARE(got.brushes[0].opacity, 0.5);
        QCOMPARE(got.brushes[0].spacing, 0.3);
        QCOMPARE(got.brushes[0].tip.roundness, 0.5);
        const QByteArray named = "<Preset name=\"Stamp\"><param name=\"brush_definition\">"
                                 "<![CDATA[<Brush type=\"gbr_brush\" filename=\"dab.gbr\"/>]]></param></Preset>";
        got = readBrushData(zip({ { "paintoppresets/s.kpp", png(8, 8, 0, "preset", named) },
                                { "brushes/dab.gbr", gbr(20, 20, "n", 10, char(255)) } }),
            "pack.bundle");
        QCOMPARE(got.brushes.size(), 1);
        QCOMPARE(got.brushes[0].tip.image.size(), QSize(20, 20));
        QCOMPARE(got.brushes[0].group, "pack");
    }

    void aZipOfBrushesAndPictures()
    {
        BrushImport got = readBrushData(
            zip({ { "a.gbr", gbr(8, 8, "A", 10, char(255)) }, { "sub/b.gih", gih() },
                { "cover.png", png(64, 64, 0) } }),
            "mine.zip");
        QCOMPARE(got.brushes.size(), 2); // The cover picture is not a brush beside brushes
        got = readBrushData(zip({ { "one.png", png(16, 16, 0) }, { "two.png", png(16, 16, 40) } }), "tips.zip");
        QCOMPARE(got.brushes.size(), 2);
    }

    void brushSetsOfOurOwnRoundTrip()
    {
        auto *lib = BrushLibrary::instance();
        const QString path = m_dir.filePath("share.wpbrushset");
        QVERIFY(lib->exportSet({ "builtin.g-pen", "builtin.oil" }, path, "Shared"));
        const QStringList ids = lib->importFile(path);
        QCOMPARE(ids.size(), 2);
        QCOMPARE(lib->preset(ids[0])->group, "Shared");
        QVERIFY(!lib->preset(ids[0])->builtin);
        QCOMPARE(lib->preset(ids[1])->tip.image, lib->preset("builtin.oil")->tip.image);
        for (const QString &id : ids)
            lib->removePreset(id);
    }

    void lockedFilesAreRefused()
    {
        QByteArray data = oneArchive("x");
        data[6] = 1; // The entry says it is encrypted
        const BrushImport got = readBrushData(data, "locked.brush");
        QVERIFY(got.brushes.isEmpty());
        QVERIFY(got.error.contains("password"));
    }

    void damagedFilesOnlyGiveAMessage()
    {
        const std::pair<QString, QByteArray> files[] = { { "a.brush", oneArchive("x") },
            { "a.gbr", gbr(16, 16, "n", 10, 1) }, { "a.gih", gih() },
            { "a.kpp", png(16, 16, 0, "preset", kPreset) },
            { "a.zip", zip({ { "x.gbr", gbr(8, 8, "A", 10, 1) } }) } };
        quint32 seed = 7;
        auto next = [&seed] { return seed = seed * 1664525u + 1013904223u; };
        for (const auto &[name, whole] : files) {
            // Cut short at many places.
            for (int cut = 0; cut < whole.size(); cut += std::max<int>(1, int(whole.size()) / 60))
                readBrushData(whole.left(cut), name);
            // Bytes changed.
            for (int i = 0; i < 300; ++i) {
                QByteArray broken = whole;
                for (int k = 0; k < 1 + i % 6; ++k)
                    broken[int((next() >> 8) % quint32(broken.size()))] = char(next() >> 24);
                const BrushImport got = readBrushData(broken, name);
                QVERIFY(!got.brushes.isEmpty() || !got.error.isEmpty());
            }
        }
        // A property list whose list holds itself, and one that shares lists
        // so often that it would never end.
        QByteArray loop("bplist00");
        loop += char(0xA1);
        loop += char(0);
        const quint64 table = quint64(loop.size());
        loop += char(8);
        loop += QByteArray(6, 0);
        loop += char(1);
        loop += char(1);
        be(loop, 1, 8);
        be(loop, 0, 8);
        be(loop, table, 8);
        QVERIFY(!readPlist(loop).isValid());
        QByteArray wide("bplist00");
        QByteArray offsets;
        for (int i = 0; i < 30; ++i) { // Each list holds the next one twice
            offsets += char(wide.size());
            wide += char(0xA2);
            wide += char(i + 1);
            wide += char(i + 1);
        }
        offsets += char(wide.size());
        wide += char(0x09);
        const quint64 at = quint64(wide.size());
        wide += offsets + QByteArray(6, 0);
        wide += char(1);
        wide += char(1);
        be(wide, 31, 8);
        be(wide, 0, 8);
        be(wide, at, 8);
        QVERIFY(!readPlist(wide).isValid());
    }
};

QTEST_MAIN(TestBrushImport)
#include "tst_brush_import.moc"
