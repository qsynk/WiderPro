// The built-in brush set and Photoshop .abr import.

#include "core/BrushLibrary.h"
#include "io/brushes/AbrReader.h"
#include "render/brush/BrushPreview.h"

#include <QFile>
#include <QJsonDocument>
#include <QPainter>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <cstring>

using namespace wp;

namespace {

struct Bytes {
    QByteArray b;
    Bytes &u8(int v) { b.append(char(v)); return *this; }
    Bytes &u16(int v) { b.append(char(v >> 8)); b.append(char(v)); return *this; }
    Bytes &u32(quint32 v)
    {
        for (int s = 24; s >= 0; s -= 8)
            b.append(char(v >> s));
        return *this;
    }
    Bytes &raw(const QByteArray &d) { b.append(d); return *this; }
    Bytes &unicode(const QString &s)
    {
        u32(quint32(s.size() + 1));
        for (QChar c : s)
            u16(c.unicode());
        return u16(0);
    }
    Bytes &f64(double d)
    {
        quint64 v;
        std::memcpy(&v, &d, 8);
        for (int s = 56; s >= 0; s -= 8)
            b.append(char(v >> s));
        return *this;
    }
    Bytes &id(const char *s) // 4-character id
    {
        u32(0);
        return raw(QByteArray(s, 4));
    }
};

QByteArray gradientPixels(int w, int h)
{
    QByteArray d;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            d.append(char((x + y * w) * 255 / (w * h - 1)));
    return d;
}

// PackBits of a row of one repeated value then literals.
QByteArray packRow(const QByteArray &row)
{
    Bytes p;
    // All-equal rows as one run, otherwise literals.
    bool same = true;
    for (char c : row)
        same &= c == row[0];
    if (same && row.size() <= 128) {
        p.u8(1 - row.size()).u8(uchar(row[0]));
    } else {
        for (int i = 0; i < row.size(); i += 128) {
            const int n = qMin(128, int(row.size()) - i);
            p.u8(n - 1).raw(row.mid(i, n));
        }
    }
    return p.b;
}

QByteArray v2Brush(const QString &name, int w, int h, int compression, int spacing = 25)
{
    Bytes body;
    body.u32(0).u16(spacing).unicode(name).u8(1);
    body.u16(0).u16(0).u16(h).u16(w);
    body.u32(0).u32(0).u32(h).u32(w);
    body.u16(8).u8(compression);
    const QByteArray pix = gradientPixels(w, h);
    if (compression == 0) {
        body.raw(pix);
    } else {
        QByteArray rows;
        Bytes lens;
        for (int y = 0; y < h; ++y) {
            const QByteArray packed = packRow(pix.mid(y * w, w));
            lens.u16(packed.size());
            rows.append(packed);
        }
        body.raw(lens.b).raw(rows);
    }
    Bytes out;
    out.u16(2).u32(body.b.size()).raw(body.b);
    return out.b;
}

QByteArray v2File(const QVector<QByteArray> &brushes, int count = -1)
{
    Bytes f;
    f.u16(2).u16(count < 0 ? brushes.size() : count);
    for (const auto &b : brushes)
        f.raw(b);
    return f.b;
}

QByteArray v6Item(const QString &key, int w, int h, int compression)
{
    Bytes item;
    item.u8(key.size()).raw(key.toLatin1());
    item.raw(QByteArray(10, '\0')); // sub-version 1 padding
    item.u32(0).u32(0).u32(h).u32(w).u16(8).u8(compression);
    const QByteArray pix = gradientPixels(w, h);
    if (compression == 0) {
        item.raw(pix);
    } else {
        QByteArray rows;
        Bytes lens;
        for (int y = 0; y < h; ++y) {
            const QByteArray packed = packRow(pix.mid(y * w, w));
            lens.u16(packed.size());
            rows.append(packed);
        }
        item.raw(lens.b).raw(rows);
    }
    Bytes out;
    out.u32(item.b.size()).raw(item.b);
    while (out.b.size() % 4)
        out.u8(0);
    return out.b;
}

QByteArray block(const char *key, const QByteArray &data)
{
    Bytes b;
    b.raw("8BIM").raw(key).u32(data.size()).raw(data);
    while (b.b.size() % 4)
        b.u8(0);
    return b.b;
}

QByteArray v6Desc(const QString &name, double spacingPercent, const QString &sampleId)
{
    Bytes d;
    d.u32(16).unicode(QString()).id("null").u32(1);
    d.id("Brsh").raw("VlLs").u32(1);
    d.raw("Objc").unicode(QString()).id("Brsh").u32(3);
    d.id("Nm  ").raw("TEXT").unicode(name);
    d.id("Spcn").raw("UntF").raw("#Prc").f64(spacingPercent);
    d.u32(11).raw("sampledData").raw("TEXT").unicode(sampleId);
    return d.b;
}

// A real Photoshop preset: the list item carries the name, a nested "Brsh" sampledBrush
// descriptor carries spacing and the sample id; other OSTypes sit in between.
QByteArray v6DescNested(const QString &name, double spacingPercent, const QString &sampleId)
{
    Bytes d;
    d.u32(16).unicode(QString()).id("null").u32(1);
    d.id("Brsh").raw("VlLs").u32(1);
    d.raw("Objc").unicode(QString()).id("Brsh").u32(5);
    d.id("Nm  ").raw("TEXT").unicode(name);
    d.id("junk").raw("comp").u32(0).u32(7);
    d.id("alis").raw("alis").u32(3).raw(QByteArray("abc"));
    // Object array with one unit-float item of two values
    d.id("arry").raw("ObAr").u32(0).unicode(QString()).id("null").u32(1);
    d.id("Mtrx").raw("UnFl").raw("#Pxl").u32(2).f64(1).f64(2);
    d.id("Brsh").raw("Objc").unicode(QString()).id("samB").u32(2);
    d.id("Spcn").raw("UntF").raw("#Prc").f64(spacingPercent);
    d.u32(11).raw("sampledData").raw("TEXT").unicode(sampleId);
    return d.b;
}

// Like v6DescNested, then a dual-brush and a texture descriptor that carry their own nested
// "Brsh" (other sampledData and Spcn) and "Nm  " text: they must not override the main tip.
QByteArray v6DescWithDualAndTexture(const QString &name, double spacingPercent, const QString &sampleId)
{
    Bytes d;
    d.u32(16).unicode(QString()).id("null").u32(1);
    d.id("Brsh").raw("VlLs").u32(1);
    d.raw("Objc").unicode(QString()).id("Brsh").u32(4);
    d.id("Nm  ").raw("TEXT").unicode(name);
    d.id("Brsh").raw("Objc").unicode(QString()).id("samB").u32(2);
    d.id("Spcn").raw("UntF").raw("#Prc").f64(spacingPercent);
    d.u32(11).raw("sampledData").raw("TEXT").unicode(sampleId);
    d.id("dualBrush").raw("Objc").unicode(QString()).id("dual").u32(1);
    d.id("Brsh").raw("Objc").unicode(QString()).id("samB").u32(2);
    d.id("Spcn").raw("UntF").raw("#Prc").f64(250);
    d.u32(11).raw("sampledData").raw("TEXT").unicode(QStringLiteral("other-tip"));
    d.id("Txtr").raw("Objc").unicode(QString()).id("Txtr").u32(1);
    d.id("Nm  ").raw("TEXT").unicode(QStringLiteral("Pattern name"));
    return d.b;
}

// One 4096 x 4096 tip, PackBits-compressed (constant rows stay small).
QByteArray v6BigItem(const QString &key)
{
    const int w = 4096, h = 4096;
    Bytes item;
    item.u8(key.size()).raw(key.toLatin1());
    item.raw(QByteArray(10, '\0'));
    item.u32(0).u32(0).u32(h).u32(w).u16(8).u8(1);
    Bytes row;
    for (int i = 0; i < w / 128; ++i)
        row.u8(1 - 128).u8(200);
    Bytes lens;
    for (int y = 0; y < h; ++y)
        lens.u16(row.b.size());
    item.raw(lens.b);
    for (int y = 0; y < h; ++y)
        item.raw(row.b);
    Bytes out;
    out.u32(item.b.size()).raw(item.b);
    while (out.b.size() % 4)
        out.u8(0);
    return out.b;
}

} // namespace

class TestBrushLibrary : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void builtinsRoundTripThroughJson()
    {
        const auto presets = builtinBrushPresets();
        QVERIFY(presets.size() >= 42);
        for (const BrushPreset &p : presets) {
            QVERIFY2(p.builtin, qPrintable(p.id));
            QString error;
            const auto back = BrushPreset::fromJson(
                QJsonDocument::fromJson(QJsonDocument(p.toJson()).toJson()).object(), &error);
            QVERIFY2(back.has_value(), qPrintable(p.id + ": " + error));
            QCOMPARE(back->id, p.id);
            QCOMPARE(back->name, p.name);
            QCOMPARE(back->group, p.group);
            QCOMPARE(back->size, p.size);
            QCOMPARE(back->spacing, p.spacing);
            QCOMPARE(back->blend, p.blend);
            QCOMPARE(back->texture.isNull(), p.texture.isNull());
            QCOMPARE(back->tip.shape, p.tip.shape);
            QCOMPARE(back->tip.image.isNull(), p.tip.image.isNull());
            QVERIFY(back->sizeDynamic == p.sizeDynamic);
        }
    }

    void idsAreUniqueAndGroupsValid()
    {
        const auto presets = builtinBrushPresets();
        const auto groups = builtinBrushGroups();
        QSet<QString> groupIds, ids;
        for (const auto &g : groups) {
            QVERIFY(!groupIds.contains(g.id));
            QVERIFY(!g.name.isEmpty() && !g.icon.isEmpty());
            groupIds.insert(g.id);
        }
        QSet<QString> used;
        for (const auto &p : presets) {
            QVERIFY2(!ids.contains(p.id), qPrintable(p.id));
            ids.insert(p.id);
            QVERIFY(p.id.startsWith(QLatin1String("builtin.")));
            QVERIFY2(groupIds.contains(p.group), qPrintable(p.id));
            QVERIFY(!p.name.isEmpty());
            QVERIFY(p.size > 0 && p.spacing > 0);
            if (p.tip.shape == BrushTip::Shape::Image)
                QVERIFY2(p.tip.image.format() == QImage::Format_Grayscale8, qPrintable(p.id));
            if (!p.texture.isNull())
                QCOMPARE(p.texture.image.format(), QImage::Format_Grayscale8);
            used.insert(p.group);
        }
        QCOMPARE(used, groupIds); // No empty group
        for (const char *id : { "g-pen", "pencil", "marker", "airbrush", "spray", "blend", "blur",
                 "eraser-hard", "eraser-soft", "turnip-pen", "mapping-pen", "round-pen",
                 "milli-pen", "felt-pen", "calligraphy", "dot-pen", "mechanical-pencil",
                 "colored-pencil", "charcoal", "crayon", "pastel", "chalk", "brush-pen", "sumi",
                 "oil", "gouache", "thick-paint", "watercolor-round", "watercolor-flat",
                 "wet-wash", "dry-brush", "finger-tip", "smudge", "textured-blender",
                 "eraser-kneaded", "eraser-rough", "stars", "sparkles", "snow", "leaves", "grass",
                 "dots" })
            QVERIFY2(ids.contains(QLatin1String("builtin.") + QLatin1String(id)), id);
    }

    void generationIsDeterministic()
    {
        const auto a = builtinBrushPresets();
        const auto b = builtinBrushPresets();
        QCOMPARE(a.size(), b.size());
        for (int i = 0; i < a.size(); ++i) {
            QCOMPARE(a[i].tip.image, b[i].tip.image);
            QCOMPARE(a[i].texture.image, b[i].texture.image);
        }
    }

    void everyPresetRendersAPreview()
    {
        const auto presets = builtinBrushPresets();
        const int cols = 4, cellW = 260, cellH = 64;
        QImage sheet(cols * cellW, ((presets.size() + cols - 1) / cols) * cellH,
            QImage::Format_ARGB32_Premultiplied);
        sheet.fill(QColor(250, 248, 240));
        QPainter painter(&sheet);
        for (int i = 0; i < presets.size(); ++i) {
            const QColor ink = presets[i].blend == BrushBlend::Normal ? QColor(30, 30, 60)
                                                                      : QColor(200, 60, 60);
            const QImage img = renderBrushPreview(presets[i], QSize(cellW, cellH), ink);
            QVERIFY2(!img.isNull(), qPrintable(presets[i].id));
            painter.drawImage((i % cols) * cellW, (i / cols) * cellH, img);
            painter.setPen(Qt::gray);
            painter.drawText((i % cols) * cellW + 4, (i / cols) * cellH + 12, presets[i].name);
        }
        painter.end();
        const QByteArray out = qgetenv("WP_BRUSH_SHEET");
        if (!out.isEmpty())
            sheet.save(QString::fromLocal8Bit(out));
    }

    void abrV2Sampled()
    {
        const QByteArray file = v2File({ v2Brush(QStringLiteral("Soft tip"), 7, 5, 0, 40),
            v2Brush(QStringLiteral("Packed"), 9, 6, 1, 10) });
        const AbrFile abr = readAbr(file);
        QVERIFY2(abr.error.isEmpty(), qPrintable(abr.error));
        QCOMPARE(abr.version, 2);
        QCOMPARE(abr.tips.size(), 2);
        QCOMPARE(abr.tips[0].name, QStringLiteral("Soft tip"));
        QCOMPARE(abr.tips[0].image.size(), QSize(7, 5));
        QCOMPARE(abr.tips[0].image.format(), QImage::Format_Grayscale8);
        QCOMPARE(abr.tips[0].spacing, 0.4);
        QCOMPARE(abr.tips[1].image.size(), QSize(9, 6));
        const QByteArray expect = gradientPixels(9, 6);
        for (int y = 0; y < 6; ++y)
            for (int x = 0; x < 9; ++x)
                QCOMPARE(int(abr.tips[1].image.constScanLine(y)[x]), int(uchar(expect[y * 9 + x])));
    }

    void abrV2SkipsComputedBrushes()
    {
        Bytes computed;
        computed.u16(1).u32(10).raw(QByteArray(10, '\1'));
        const AbrFile abr = readAbr(v2File({ computed.b, v2Brush(QStringLiteral("A"), 4, 4, 0) }));
        QCOMPARE(abr.tips.size(), 1);
        QCOMPARE(abr.skippedBrushes, 1);
    }

    void abrV6SampAndDesc()
    {
        Bytes f;
        f.u16(6).u16(1);
        const QString id1 = QStringLiteral("11111111-2222-3333-4444-555555555555");
        const QString id2 = QStringLiteral("aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee");
        f.raw(block("samp", v6Item(id1, 8, 8, 0) + v6Item(id2, 5, 3, 1)));
        f.raw(block("desc", v6Desc(QStringLiteral("Grass"), 30, id1)));
        const AbrFile abr = readAbr(f.b);
        QVERIFY2(abr.error.isEmpty(), qPrintable(abr.error));
        QCOMPARE(abr.version, 6);
        QCOMPARE(abr.tips.size(), 2);
        QCOMPARE(abr.tips[0].name, QStringLiteral("Grass"));
        QCOMPARE(abr.tips[0].spacing, 0.3);
        QCOMPARE(abr.tips[0].image.size(), QSize(8, 8));
        QCOMPARE(abr.tips[1].image.size(), QSize(5, 3));
        QVERIFY(abr.tips[1].name.isEmpty());
    }

    void abrV6WithoutDescStillLoads()
    {
        Bytes f;
        f.u16(6).u16(1).raw(block("samp", v6Item(QStringLiteral("k"), 6, 6, 0)));
        const AbrFile abr = readAbr(f.b);
        QCOMPARE(abr.tips.size(), 1);
    }

    void abrV6NestedBrshKeepsNameAndTrailingNulKey()
    {
        // Pascal UUID keys are 37 bytes: 36 characters + NUL.
        const QString id = QStringLiteral("11111111-2222-3333-4444-555555555555");
        const QString keyWithNul = id + QChar(0);
        Bytes f;
        f.u16(6).u16(1);
        f.raw(block("samp", v6Item(keyWithNul, 8, 8, 0)));
        f.raw(block("desc", v6DescNested(QStringLiteral("Nested name"), 40, id)));
        const AbrFile abr = readAbr(f.b);
        QVERIFY2(abr.error.isEmpty(), qPrintable(abr.error));
        QCOMPARE(abr.tips.size(), 1);
        QCOMPARE(abr.tips[0].name, QStringLiteral("Nested name"));
        QCOMPARE(abr.tips[0].spacing, 0.4);
    }

    void abrV6DualBrushAndTextureDoNotOverrideMainTip()
    {
        const QString id = QStringLiteral("11111111-2222-3333-4444-555555555555");
        Bytes f;
        f.u16(6).u16(1);
        f.raw(block("samp", v6Item(id + QChar(0), 8, 8, 0)));
        f.raw(block("desc", v6DescWithDualAndTexture(QStringLiteral("Main"), 40, id)));
        const AbrFile abr = readAbr(f.b);
        QVERIFY2(abr.error.isEmpty(), qPrintable(abr.error));
        QCOMPARE(abr.tips.size(), 1);
        QCOMPARE(abr.tips[0].name, QStringLiteral("Main"));
        QCOMPARE(abr.tips[0].spacing, 0.4);
    }

    void abrV6PixelBudgetIsSharedAcrossSampBlocks()
    {
        Bytes f;
        f.u16(6).u16(1);
        for (int i = 0; i < 9; ++i)
            f.raw(block("samp", v6BigItem(QStringLiteral("big%1").arg(i))));
        const AbrFile abr = readAbr(f.b);
        // 8 tips of 16.7 M pixels fill the 128 M budget; the ninth must be refused.
        QCOMPARE(abr.tips.size(), 8);
        QVERIFY(abr.skippedBrushes >= 1);
    }

    void abrFileReaderRejectsNonRegularFiles()
    {
        QVERIFY(!readAbrFile(QStringLiteral("/nonexistent/dir/x.abr")).error.isEmpty());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(!readAbrFile(dir.path()).error.isEmpty()); // A directory
    }

    void abrRejectsBadInput()
    {
        QVERIFY(!readAbr(QByteArray()).error.isEmpty());
        QVERIFY(!readAbr(QByteArray("\x00", 1)).error.isEmpty());
        QVERIFY(!readAbr(QByteArray("this is not a brush file at all")).error.isEmpty());
        QVERIFY(!readAbr(Bytes().u16(2).u16(5).b).error.isEmpty()); // Count with no brushes

        // Truncated at every length: never crashes, never claims more than it has.
        const QByteArray good = v2File({ v2Brush(QStringLiteral("X"), 9, 6, 1) });
        for (int n = 0; n < good.size(); ++n) {
            const AbrFile abr = readAbr(good.left(n));
            QVERIFY(abr.tips.size() <= 1);
        }
        Bytes v6;
        v6.u16(6).u16(2).raw(block("samp", v6Item(QStringLiteral("k"), 9, 6, 1)))
            .raw(block("desc", v6Desc(QStringLiteral("n"), 25, QStringLiteral("k"))));
        for (int n = 0; n < v6.b.size(); ++n)
            readAbr(v6.b.left(n));

        // Byte garbage after valid headers.
        for (int seed = 0; seed < 200; ++seed) {
            QByteArray junk = good;
            for (int k = 0; k < 6; ++k)
                junk[(seed * 7 + k * 13) % junk.size()] = char(seed * 31 + k * 17);
            readAbr(junk);
            QByteArray junk6 = v6.b;
            for (int k = 0; k < 6; ++k)
                junk6[(seed * 11 + k * 5) % junk6.size()] = char(seed * 29 + k * 3);
            readAbr(junk6);
        }
    }

    void abrRejectsHugeDimensions()
    {
        Bytes body;
        body.u32(0).u16(25).unicode(QStringLiteral("Huge")).u8(1);
        body.u16(0).u16(0).u16(0).u16(0);
        body.u32(0).u32(0).u32(100000).u32(100000);
        body.u16(8).u8(0);
        body.raw(QByteArray(100, 'x'));
        Bytes brush;
        brush.u16(2).u32(body.b.size()).raw(body.b);
        const AbrFile abr = readAbr(v2File({ brush.b }));
        QVERIFY(abr.tips.isEmpty());
        QVERIFY(!abr.error.isEmpty());
        QCOMPARE(abr.skippedBrushes, 1);

        // Plausible dimensions but no data behind them.
        Bytes body2;
        body2.u32(0).u16(25).unicode(QString()).u8(1).u16(0).u16(0).u16(0).u16(0);
        body2.u32(0).u32(0).u32(4000).u32(4000).u16(8).u8(1).raw(QByteArray(10, '\0'));
        Bytes brush2;
        brush2.u16(2).u32(body2.b.size()).raw(body2.b);
        QVERIFY(readAbr(v2File({ brush2.b })).tips.isEmpty());
    }

    void abrRleOverrunIsRejected()
    {
        // A run that would write past the row.
        Bytes body;
        body.u32(0).u16(25).unicode(QString()).u8(1).u16(0).u16(0).u16(2).u16(4);
        body.u32(0).u32(0).u32(2).u32(4).u16(8).u8(1);
        body.u16(2).u16(2).u8(uchar(-99)).u8(7).u8(uchar(-99)).u8(7);
        Bytes brush;
        brush.u16(2).u32(body.b.size()).raw(body.b);
        QVERIFY(readAbr(v2File({ brush.b })).tips.isEmpty());
    }

    void importFileMakesGroupOfPresets()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        BrushLibrary *lib = BrushLibrary::instance();
        lib->setUserFolder(dir.path() + QStringLiteral("/brushes"));

        const QString path = dir.path() + QStringLiteral("/My Set.abr");
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(v2File({ v2Brush(QStringLiteral("One"), 8, 8, 0),
            v2Brush(QStringLiteral("Two"), 12, 6, 1) }));
        f.close();

        QString error;
        const QStringList ids = lib->importFile(path, &error);
        QVERIFY2(!ids.isEmpty(), qPrintable(error));
        QCOMPARE(ids.size(), 2);
        const BrushPreset *p = lib->preset(ids[0]);
        QVERIFY(p);
        QCOMPARE(p->group, QStringLiteral("My Set"));
        QCOMPARE(p->name, QStringLiteral("One"));
        QCOMPARE(int(p->tip.shape), int(BrushTip::Shape::Image));
        QCOMPARE(lib->presets(QStringLiteral("My Set")).size(), 2);
        QVERIFY(BrushLibrary::importFilters().join(QLatin1Char(' ')).contains(QLatin1String("*.abr")));

        // A broken file gives an error and no presets.
        const QString bad = dir.path() + QStringLiteral("/bad.abr");
        QFile b(bad);
        QVERIFY(b.open(QIODevice::WriteOnly));
        b.write("garbage");
        b.close();
        error.clear();
        QVERIFY(lib->importFile(bad, &error).isEmpty());
        QVERIFY(!error.isEmpty());
    }
};

QTEST_MAIN(TestBrushLibrary)
#include "tst_brush_library.moc"
