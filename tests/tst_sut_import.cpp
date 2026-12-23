#include "app/CommandRegistry.h"
#include "core/BrushLibrary.h"
#include "core/Drawing.h"
#include "io/brushes/SutReader.h"
#include "render/brush/RasterBrushStroke.h"

#include <QBuffer>
#include <QFile>
#include <QImage>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QUuid>
#include <QtTest>

#include <cmath>
#include <cstring>

using namespace wp;

namespace {

void put32(QByteArray &b, quint32 v)
{
    b.append(char(v >> 24)).append(char(v >> 16)).append(char(v >> 8)).append(char(v));
}

void put64(QByteArray &b, quint64 v)
{
    put32(b, quint32(v >> 32));
    put32(b, quint32(v));
}

void putDouble(QByteArray &b, double d)
{
    quint64 bits = 0;
    std::memcpy(&bits, &d, sizeof(double));
    put64(b, bits);
}

QByteArray u16be(const QString &s)
{
    QByteArray out;
    for (QChar ch : s) {
        const ushort u = ch.unicode();
        out.append(char(u >> 8)).append(char(u & 0xff));
    }
    return out;
}

QByteArray makePathBlob(const QString &path)
{
    QByteArray b;
    put32(b, quint32(path.size()));
    b += u16be(path);
    return b;
}

QByteArray makeEffector(quint32 flags, double pressureMin, double tiltMin = 0.0,
    double velMin = 0.0, double randMin = 0.0, const QVector<QPointF> &curve = {})
{
    QByteArray b;
    put32(b, 4); // version
    put32(b, flags);
    putDouble(b, pressureMin);
    putDouble(b, tiltMin);
    putDouble(b, velMin);
    putDouble(b, randMin);
    put32(b, quint32(curve.size()));
    for (const QPointF &pt : curve) {
        putDouble(b, pt.x());
        putDouble(b, pt.y());
    }
    return b;
}

QByteArray pngBytes(const QImage &img)
{
    QByteArray out;
    QBuffer buf(&out);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "PNG");
    return out;
}

QByteArray chunk(const char *tag, const QByteArray &data)
{
    QByteArray b(tag, 8);
    put64(b, quint64(data.size()));
    return b + data;
}

// Builds a mini CSFCHUNK (.layer) file containing a single grayscale 8-bit tile.
QByteArray makeMiniCsfLayer(int w, int h, uchar alphaFill)
{
    QByteArray raw(65536, char(alphaFill));
    QByteArray blocks;
    put32(blocks, 19);
    blocks += u16be(QStringLiteral("BlockDataBeginChunk"));
    put32(blocks, 0); // tile index 0
    put32(blocks, quint32(raw.size()));
    put32(blocks, 256);
    put32(blocks, 256);
    put32(blocks, 1);
    const QByteArray z = qCompress(raw).mid(4);
    put32(blocks, quint32(z.size() + 4));
    const quint32 le = quint32(z.size());
    blocks.append(char(le)).append(char(le >> 8)).append(char(le >> 16)).append(char(le >> 24));
    blocks += z;
    put32(blocks, 17);
    blocks += u16be(QStringLiteral("BlockDataEndChunk"));

    const QByteArray extId = "extrnlid" + QByteArray(32, 't');
    QByteArray extData;
    put64(extData, quint64(extId.size()));
    extData += extId;
    put64(extData, quint64(blocks.size()));
    extData += blocks;

    // Embedded SQLite DB for the mini .clip/.layer
    QTemporaryFile f;
    f.open();
    const QString path = f.fileName();
    f.close();
    const QString conn = QStringLiteral("mk_layer_") + QUuid::createUuid().toString(QUuid::Id128);
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
        db.setDatabaseName(path);
        db.open();
        QSqlQuery q(db);
        q.exec("CREATE TABLE Canvas (MainId INTEGER PRIMARY KEY, CanvasWidth INT, CanvasHeight INT, "
               "CanvasResolution REAL, CanvasRootFolder INT)");
        q.exec(QString("INSERT INTO Canvas VALUES (1,%1,%2,72.0,1)").arg(w).arg(h));
        q.exec("CREATE TABLE Layer (MainId INTEGER PRIMARY KEY, CanvasId INT, LayerName TEXT, "
               "LayerFolder INT, LayerFirstChildIndex INT, LayerNextIndex INT, LayerOpacity INT, "
               "LayerComposite INT, LayerVisibility INT, LayerClip INT, LayerLock INT, "
               "LayerRenderMipmap INT)");
        q.exec("INSERT INTO Layer VALUES (1,1,'Root',1,2,0,256,0,1,0,0,0)");
        q.exec("INSERT INTO Layer VALUES (2,1,'Tip',0,0,0,256,0,1,0,0,10)");
        q.exec("CREATE TABLE Mipmap (MainId INTEGER PRIMARY KEY, BaseMipmapInfo INT)");
        q.exec("CREATE TABLE MipmapInfo (MainId INTEGER PRIMARY KEY, Offscreen INT)");
        q.exec("CREATE TABLE Offscreen (MainId INTEGER PRIMARY KEY, BlockData BLOB, Attribute BLOB)");
        q.exec("INSERT INTO Mipmap VALUES (10,10)");
        q.exec("INSERT INTO MipmapInfo VALUES (10,10)");
        QSqlQuery ins(db);
        ins.prepare("INSERT INTO Offscreen VALUES (10,?,NULL)");
        ins.addBindValue(extId);
        ins.exec();
        db.close();
    }
    QSqlDatabase::removeDatabase(conn);

    QFile r(path);
    r.open(QIODevice::ReadOnly);
    const QByteArray dbBytes = r.readAll();

    QByteArray body = chunk("CHNKHead", QByteArray(40, '\0'));
    body += chunk("CHNKExta", extData);
    body += chunk("CHNKSQLi", dbBytes);
    body += chunk("CHNKFoot", {});
    QByteArray file("CSFCHUNK", 8);
    put64(file, quint64(body.size() + 24));
    put64(file, 24);
    return file + body;
}

QByteArray buildSqliteDb(const std::function<void(QSqlDatabase &)> &populate)
{
    QTemporaryFile f;
    f.open();
    const QString path = f.fileName();
    f.close();
    const QString conn = QStringLiteral("mk_sut_") + QUuid::createUuid().toString(QUuid::Id128);
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
        db.setDatabaseName(path);
        db.open();
        populate(db);
        db.close();
    }
    QSqlDatabase::removeDatabase(conn);
    QFile r(path);
    r.open(QIODevice::ReadOnly);
    return r.readAll();
}

} // namespace

class TstSutImport : public QObject {
    Q_OBJECT

private slots:
    void singleBrushFullParams()
    {
        // Create an alpha-channel PNG tip (circle) and an opaque paper grain PNG.
        QImage tipImg(32, 32, QImage::Format_ARGB32);
        tipImg.fill(Qt::transparent);
        for (int y = 8; y < 24; ++y)
            for (int x = 8; x < 24; ++x)
                tipImg.setPixel(x, y, qRgba(0, 0, 0, 220));

        QImage texImg(16, 16, QImage::Format_ARGB32);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x)
                texImg.setPixel(x, y, ((x + y) & 1) ? qRgb(240, 240, 240) : qRgb(80, 80, 80));

        const QByteArray db = buildSqliteDb([&](QSqlDatabase &d) {
            QSqlQuery q(d);
            q.exec("CREATE TABLE Node (_PW_ID INTEGER PRIMARY KEY, NodeName TEXT, "
                   "NodeVariantID INT, NodeInitVariantID INT, NodeFirstChildIndex INT, "
                   "NodeNextIndex INT)");
            q.exec("INSERT INTO Node VALUES (1, 'G-Pen Custom', 0, 0, 2, 0)");
            q.exec("INSERT INTO Node VALUES (2, 'G-Pen Custom', 100, 101, 0, 0)");

            q.exec("CREATE TABLE Variant (VariantID INTEGER PRIMARY KEY, BrushSize REAL, "
                   "BrushSizeEffector BLOB, Opacity INT, OpacityEffector BLOB, BrushDensity INT, "
                   "BrushHardness INT, BrushThickness INT, BrushDirection REAL, "
                   "BrushDirectionType INT, BrushIntervalType INT, BrushInterval REAL, "
                   "BrushUseSpray INT, BrushSprayDeviation REAL, BrushUseColorJitter INT, "
                   "BrushJitterHue REAL, BrushJitterSaturation REAL, BrushJitterValue REAL, "
                   "AntiAlias INT, Correction REAL, PostCorrection REAL, BrushStartTaper REAL, "
                   "BrushEndTaper REAL, BrushUsePatternImage INT, BrushPatternImageArray BLOB, "
                   "BrushUseTexture INT, BrushTextureImage BLOB, BrushTextureDensity REAL, "
                   "BrushTextureScale REAL, BrushTextureInvert INT)");

            // Init variant supplies BrushEndTaper so we test fallback to NodeInitVariantID.
            q.exec("INSERT INTO Variant (VariantID, BrushEndTaper) VALUES (101, 18.0)");

            QSqlQuery ins(d);
            ins.prepare(
                "INSERT INTO Variant VALUES (100, 24.5, ?, 85, ?, 70, 60, 50, 30.0, 1, 3, 18.0, "
                "1, 35.0, 1, 72.0, 40.0, 25.0, 0, 45.0, 50.0, 12.0, NULL, 1, ?, 1, ?, 65.0, "
                "200.0, 1)");
            ins.addBindValue(makeEffector(0x01, 20.0, 0.0, 0.0, 0.0,
                { { 0.0, 0.0 }, { 0.5, 0.7 }, { 1.0, 1.0 } }));
            ins.addBindValue(makeEffector(0x04, 0.0, 0.0, 30.0, 0.0));
            ins.addBindValue(makePathBlob(QStringLiteral(".:10:20:tip_square.png")));
            ins.addBindValue(makePathBlob(QStringLiteral(".:10:21:paper_grain.png")));
            QVERIFY(ins.exec());

            q.exec("CREATE TABLE MaterialFile (_PW_ID INTEGER PRIMARY KEY, OriginalPath TEXT, "
                   "CatalogPath TEXT, MaterialUuid TEXT, FileData BLOB)");
            QSqlQuery m1(d);
            m1.prepare("INSERT INTO MaterialFile VALUES (1, '.:10:20:tip_square.png', '', 'u1', ?)");
            m1.addBindValue(pngBytes(tipImg));
            QVERIFY(m1.exec());
            QSqlQuery m2(d);
            m2.prepare("INSERT INTO MaterialFile VALUES (2, '.:10:21:paper_grain.png', '', 'u2', ?)");
            m2.addBindValue(pngBytes(texImg));
            QVERIFY(m2.exec());
        });

        const SutFile res = readSut(db, QStringLiteral("fallback"));
        QVERIFY2(res.error.isEmpty(), qPrintable(res.error));
        QCOMPARE(res.brushes.size(), 1);
        const BrushPreset &p = res.brushes.first().preset;
        QCOMPARE(p.name, QStringLiteral("G-Pen Custom"));
        QVERIFY(std::abs(p.size - 24.5) < 1e-4);
        QCOMPARE(p.sizeDynamic.input, PenInput::Pressure);
        QVERIFY(std::abs(p.sizeDynamic.minimum - 0.2) < 1e-4);
        QVERIFY(!p.sizeDynamic.curve.isLinear());
        QVERIFY(std::abs(p.opacity - 0.85) < 1e-4);
        QCOMPARE(p.opacityDynamic.input, PenInput::Velocity);
        QVERIFY(std::abs(p.opacityDynamic.minimum - 0.3) < 1e-4);
        QVERIFY(std::abs(p.flow - 0.70) < 1e-4);
        QVERIFY(std::abs(p.tip.hardness - 0.60) < 1e-4);
        QVERIFY(std::abs(p.tip.roundness - 0.50) < 1e-4);
        QVERIFY(std::abs(p.tip.angle - 30.0) < 1e-4);
        QCOMPARE(p.tip.angleInput, PenInput::StrokeDirection);
        QVERIFY(std::abs(p.spacing - 0.18) < 1e-4);
        QVERIFY(std::abs(p.scatter - 0.35) < 1e-4);
        QVERIFY(std::abs(p.hueJitter - 0.36) < 1e-4);
        QVERIFY(std::abs(p.saturationJitter - 0.40) < 1e-4);
        QVERIFY(std::abs(p.valueJitter - 0.25) < 1e-4);
        QCOMPARE(p.antialias, false);
        QVERIFY(std::abs(p.stabilizerAmount - 0.45) < 1e-4);
        QVERIFY(std::abs(p.smoothing - 0.50) < 1e-4);
        QVERIFY(std::abs(p.taperStart - 12.0) < 1e-4);
        QVERIFY(std::abs(p.taperEnd - 18.0) < 1e-4);

        QCOMPARE(p.tip.shape, BrushTip::Shape::Image);
        QCOMPARE(p.tip.image.format(), QImage::Format_Grayscale8);
        QCOMPARE(p.tip.image.size(), QSize(32, 32));
        QCOMPARE(qGray(p.tip.image.pixel(16, 16)), 220);
        QCOMPARE(qGray(p.tip.image.pixel(0, 0)), 0);

        QVERIFY(!p.texture.isNull());
        QCOMPARE(p.texture.image.format(), QImage::Format_Grayscale8);
        QCOMPARE(p.texture.image.size(), QSize(16, 16));
        QVERIFY(std::abs(p.texture.strength - 0.65) < 1e-4);
        QVERIFY(std::abs(p.texture.scale - 0.5) < 1e-4);
        QCOMPARE(p.texture.invert, true);
    }

    void multiBrushGroupHierarchyAndUuidLinks()
    {
        const QByteArray db = buildSqliteDb([&](QSqlDatabase &d) {
            QSqlQuery q(d);
            q.exec("CREATE TABLE Node (_PW_ID INTEGER PRIMARY KEY, NodeUuid TEXT, NodeName TEXT, "
                   "NodeVariantID INT, NodeFirstChildUuid TEXT, NodeNextUuid TEXT)");
            q.exec("INSERT INTO Node VALUES (1, 'root', 'Studio Pack', 0, 'grp1', '')");
            q.exec("INSERT INTO Node VALUES (2, 'grp1', 'Inking', 0, 'b1', 'grp2')");
            q.exec("INSERT INTO Node VALUES (3, 'b1', 'Fine Pen', 10, '', 'b2')");
            q.exec("INSERT INTO Node VALUES (4, 'b2', 'Kneaded Eraser', 20, '', '')");
            q.exec("INSERT INTO Node VALUES (5, 'grp2', 'Painting', 0, 'b3', '')");
            q.exec("INSERT INTO Node VALUES (6, 'b3', 'Wet Blender', 30, '', '')");

            q.exec("CREATE TABLE Variant (VariantID INTEGER PRIMARY KEY, BrushSize REAL, "
                   "Opacity INT, Erase INT, BrushUseMixColor INT, BrushMixColorMode INT, "
                   "BrushMixColorAmount REAL, BrushMixColorStretch REAL)");
            q.exec("INSERT INTO Variant VALUES (10, 6.0, 100, 0, 0, 0, 0, 0)");
            q.exec("INSERT INTO Variant VALUES (20, 40.0, 100, 1, 0, 0, 0, 0)");
            q.exec("INSERT INTO Variant VALUES (30, 55.0, 90, 0, 1, 2, 0.0, 80.0)");
        });

        const SutFile res = readSut(db, QStringLiteral("pack"));
        QVERIFY2(res.error.isEmpty(), qPrintable(res.error));
        QCOMPARE(res.brushes.size(), 3);
        QCOMPARE(res.brushes[0].preset.name, QStringLiteral("Fine Pen"));
        QCOMPARE(res.brushes[0].folder, QStringLiteral("Inking"));
        QCOMPARE(res.brushes[0].preset.group, QStringLiteral("Inking"));

        QCOMPARE(res.brushes[1].preset.name, QStringLiteral("Kneaded Eraser"));
        QCOMPARE(res.brushes[1].preset.blend, BrushBlend::Erase);
        QCOMPARE(res.brushes[1].folder, QStringLiteral("Inking"));

        QCOMPARE(res.brushes[2].preset.name, QStringLiteral("Wet Blender"));
        QCOMPARE(res.brushes[2].preset.blend, BrushBlend::Blur);
        QVERIFY(res.brushes[2].preset.mixing >= 0.79);
        QCOMPARE(res.brushes[2].folder, QStringLiteral("Painting"));
    }

    void embeddedCsfLayerAndC2fMaterialsAndWrappedContainer()
    {
        // Build a mini CSFCHUNK .layer tip (alpha 180) and a C2F-wrapped opaque PNG texture.
        const QByteArray csfTip = makeMiniCsfLayer(48, 48, 180);

        QImage opaqueTex(16, 16, QImage::Format_RGB32);
        opaqueTex.fill(QColor(150, 150, 150));
        QByteArray c2fTex = QByteArray("\x89" "C2F\x00\x00\x00\x01HEAD", 12) + pngBytes(opaqueTex);

        const QByteArray db = buildSqliteDb([&](QSqlDatabase &d) {
            QSqlQuery q(d);
            q.exec("CREATE TABLE Node (_PW_ID INTEGER PRIMARY KEY, NodeName TEXT, "
                   "NodeVariantID INT, NodeFirstChildIndex INT, NodeNextIndex INT)");
            q.exec("INSERT INTO Node VALUES (1, 'Charcoal', 1, 0, 0)");

            q.exec("CREATE TABLE Variant (VariantID INTEGER PRIMARY KEY, BrushSize REAL, "
                   "BrushUsePatternImage INT, BrushPatternImageArray BLOB, "
                   "BrushUseTexture INT, BrushTextureImage BLOB, BrushTextureDensity REAL)");
            QSqlQuery ins(d);
            ins.prepare("INSERT INTO Variant VALUES (1, 32.0, 1, ?, 1, ?, 80.0)");
            ins.addBindValue(QByteArray("tip_material.layer"));
            ins.addBindValue(QByteArray("paper_c2f.c2f"));
            QVERIFY(ins.exec());

            q.exec("CREATE TABLE MaterialFile (_PW_ID INTEGER PRIMARY KEY, OriginalPath TEXT, "
                   "FileData BLOB)");
            QSqlQuery m1(d);
            m1.prepare("INSERT INTO MaterialFile VALUES (1, '.:1:2:tip_material.layer', ?)");
            m1.addBindValue(csfTip);
            QVERIFY(m1.exec());
            QSqlQuery m2(d);
            m2.prepare("INSERT INTO MaterialFile VALUES (2, '.:1:3:paper_c2f.c2f', ?)");
            m2.addBindValue(c2fTex);
            QVERIFY(m2.exec());
        });

        // Wrap the SQLite DB inside a CSFCHUNK container (CHNKSQLi).
        QByteArray body = chunk("CHNKHead", QByteArray(16, '\0'))
            + chunk("CHNKSQLi", db) + chunk("CHNKFoot", {});
        QByteArray wrapped("CSFCHUNK", 8);
        put64(wrapped, quint64(body.size() + 24));
        put64(wrapped, 24);
        wrapped += body;

        const SutFile res = readSut(wrapped);
        QVERIFY2(res.error.isEmpty(), qPrintable(res.error));
        QCOMPARE(res.brushes.size(), 1);
        const BrushPreset &p = res.brushes.first().preset;
        QCOMPARE(p.tip.shape, BrushTip::Shape::Image);
        QCOMPARE(p.tip.image.size(), QSize(48, 48));
        QCOMPARE(qGray(p.tip.image.pixel(24, 24)), 180);

        QVERIFY(!p.texture.isNull());
        QCOMPARE(p.texture.image.size(), QSize(16, 16));
        QCOMPARE(qGray(p.texture.image.pixel(8, 8)), 150);
    }

    void importToLibraryAndRenderStroke()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString prevFolder = BrushLibrary::instance()->userFolder();
        BrushLibrary::instance()->setUserFolder(dir.path() + QStringLiteral("/brushes"));

        // Opaque black square on white background -> inverted to white paint mask.
        QImage tip(24, 24, QImage::Format_RGB32);
        tip.fill(Qt::white);
        for (int y = 4; y < 20; ++y)
            for (int x = 4; x < 20; ++x)
                tip.setPixel(x, y, qRgb(0, 0, 0));

        const QByteArray db = buildSqliteDb([&](QSqlDatabase &d) {
            QSqlQuery q(d);
            q.exec("CREATE TABLE Node (_PW_ID INTEGER PRIMARY KEY, NodeName TEXT, "
                   "NodeVariantID INT, NodeFirstChildIndex INT, NodeNextIndex INT)");
            q.exec("INSERT INTO Node VALUES (1, 'Stamp Brush', 5, 0, 0)");
            q.exec("CREATE TABLE Variant (VariantID INTEGER PRIMARY KEY, BrushSize REAL, "
                   "Opacity INT, BrushUsePatternImage INT, BrushPatternImageArray TEXT)");
            q.exec("INSERT INTO Variant VALUES (5, 20.0, 100, 1, 'stamp.png')");
            q.exec("CREATE TABLE MaterialFile (_PW_ID INTEGER PRIMARY KEY, OriginalPath TEXT, "
                   "FileData BLOB)");
            QSqlQuery ins(d);
            ins.prepare("INSERT INTO MaterialFile VALUES (1, 'stamp.png', ?)");
            ins.addBindValue(pngBytes(tip));
            QVERIFY(ins.exec());
        });

        const QString sutPath = dir.path() + QStringLiteral("/stamp.sut");
        QFile f(sutPath);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(db);
        f.close();

        QStringList warnings;
        QString err;
        const QStringList ids = importSutFile(sutPath, BrushLibrary::instance(), &warnings, &err);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        QCOMPARE(ids.size(), 1);
        const BrushPreset *imported = BrushLibrary::instance()->preset(ids.first());
        QVERIFY(imported != nullptr);
        QCOMPARE(imported->name, QStringLiteral("Stamp Brush"));
        QCOMPARE(imported->tip.shape, BrushTip::Shape::Image);

        // Paint an actual stroke with the imported preset and check pixels were laid down.
        BitmapCanvas canvas;
        canvas.origin = QPointF(-50, -50);
        canvas.image = QImage(100, 100, QImage::Format_ARGB32_Premultiplied);
        canvas.image.fill(Qt::transparent);

        RasterBrushStroke stroke(*imported, QColor(200, 20, 40), 1.0);
        stroke.setRandomSeed(1);
        stroke.begin(canvas, { QPointF(-20, 0), 1.0 });
        stroke.add({ QPointF(20, 0), 1.0 });
        stroke.end();

        int painted = 0;
        for (int y = 0; y < canvas.image.height(); ++y)
            for (int x = 0; x < canvas.image.width(); ++x)
                if (qAlpha(canvas.image.pixel(x, y)) > 128)
                    ++painted;
        QVERIFY2(painted > 200, "Imported .sut brush did not paint expected pixels");

        QCOMPARE(BrushLibrary::instance()->importFile(sutPath, &err).size(), 1);
        QVERIFY(BrushLibrary::importFilters().first().contains("*.sutg"));
        BrushLibrary::instance()->setUserFolder(prevFolder);
    }

    void sharedMaterialIsChargedOnce()
    {
        // 40 brushes on one 4 megapixel paper would exceed the budget if each paid.
        QImage paper(2048, 2048, QImage::Format_RGB32);
        paper.fill(QColor(150, 150, 150));
        const QByteArray png = pngBytes(paper);
        const QByteArray db = buildSqliteDb([&](QSqlDatabase &d) {
            QSqlQuery q(d);
            q.exec("CREATE TABLE Variant (VariantID INTEGER PRIMARY KEY, BrushUseTexture INT, "
                   "BrushTextureImage BLOB)");
            for (int i = 1; i <= 40; ++i) {
                QSqlQuery v(d);
                v.prepare("INSERT INTO Variant VALUES (?, 1, ?)");
                v.addBindValue(i);
                v.addBindValue(QByteArray("paper.png"));
                QVERIFY(v.exec());
            }
            q.exec("CREATE TABLE MaterialFile (_PW_ID INTEGER PRIMARY KEY, OriginalPath TEXT, "
                   "FileData BLOB)");
            QSqlQuery m(d);
            m.prepare("INSERT INTO MaterialFile VALUES (1, 'paper.png', ?)");
            m.addBindValue(png);
            QVERIFY(m.exec());
        });
        const SutFile res = readSut(db);
        QCOMPARE(res.brushes.size(), 40);
        for (const SutBrush &b : res.brushes)
            QVERIFY(!b.preset.texture.isNull());
        QVERIFY2(!res.warnings.join(QLatin1Char('\n')).contains("budget"),
            qPrintable(res.warnings.join(QLatin1Char('\n'))));
    }

    void importSignalsOnceAndReportsUnsaved()
    {
        QTemporaryDir dir;
        BrushLibrary *lib = BrushLibrary::instance();
        const QString previous = lib->userFolder();
        const QByteArray db = buildSqliteDb([&](QSqlDatabase &d) {
            QSqlQuery q(d);
            q.exec("CREATE TABLE Variant (VariantID INTEGER PRIMARY KEY, BrushSize REAL)");
            q.exec("INSERT INTO Variant VALUES (1, 5.0)");
            q.exec("INSERT INTO Variant VALUES (2, 9.0)");
        });
        QFile file(dir.filePath("pair.sutg"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(db);
        file.close();
        // A file where the brush folder should be, so that nothing can be written.
        QFile blocker(dir.filePath("blocked"));
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        blocker.close();
        lib->setUserFolder(blocker.fileName());
        QSignalSpy spy(lib, &BrushLibrary::presetsChanged);
        QStringList warnings;
        int unsaved = 0;
        const QStringList ids
            = importSutFile(file.fileName(), lib, &warnings, nullptr, &unsaved);
        QCOMPARE(ids.size(), 2);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(unsaved, 2);
        QVERIFY(!warnings.isEmpty());
        lib->setUserFolder(previous);
    }

    void hostileAndMalformedInputs()
    {
        // Empty and garbage buffers.
        QVERIFY(!readSut({}).error.isEmpty());
        QVERIFY(!readSut("not a sqlite database at all").error.isEmpty());
        QVERIFY(!readSut(QByteArray("SQLite format 3\0corrupt", 23)).error.isEmpty());
        QVERIFY(!readSutFile(QStringLiteral("/nonexistent/path/missing.sut")).error.isEmpty());

        // Missing Node / Variant tables.
        const QByteArray emptyDb = buildSqliteDb([](QSqlDatabase &d) {
            QSqlQuery q(d);
            q.exec("CREATE TABLE Unrelated (Id INTEGER PRIMARY KEY)");
        });
        QVERIFY(!readSut(emptyDb).error.isEmpty());

        // Cyclic Node links and non-finite / out-of-range numeric values must never loop or crash.
        const QByteArray hostileDb = buildSqliteDb([](QSqlDatabase &d) {
            QSqlQuery q(d);
            q.exec("CREATE TABLE Node (_PW_ID INTEGER PRIMARY KEY, NodeName TEXT, "
                   "NodeVariantID INT, NodeFirstChildIndex INT, NodeNextIndex INT)");
            // Cycle between folder 1 and 2, plus brush 3 with extreme/NaN values.
            q.exec("INSERT INTO Node VALUES (1, 'LoopA', 0, 2, 0)");
            q.exec("INSERT INTO Node VALUES (2, 'LoopB', 0, 1, 3)");
            q.exec("INSERT INTO Node VALUES (3, 'Weird', 9, 0, 3)");
            q.exec("CREATE TABLE Variant (VariantID INTEGER PRIMARY KEY, BrushSize REAL, "
                   "Opacity REAL, BrushHardness REAL, BrushThickness REAL, BrushInterval REAL)");
            q.exec("INSERT INTO Variant VALUES (9, 1e308, -999, 99999, -50, 0)");
        });
        const SutFile res = readSut(hostileDb);
        QVERIFY(res.error.isEmpty());
        QCOMPARE(res.brushes.size(), 1);
        const BrushPreset &p = res.brushes.first().preset;
        QVERIFY(std::isfinite(p.size) && p.size <= 2000.0 && p.size >= 0.5);
        QVERIFY(std::isfinite(p.opacity) && p.opacity >= 0.01 && p.opacity <= 1.0);
        QVERIFY(std::isfinite(p.tip.hardness) && p.tip.hardness >= 0.0 && p.tip.hardness <= 1.0);
        QVERIFY(std::isfinite(p.tip.roundness) && p.tip.roundness >= 0.05 && p.tip.roundness <= 1.0);
    }

    void commandRegistered()
    {
        bool found = false;
        for (const CommandInfo &cmd : CommandRegistry::commands()) {
            if (cmd.id == QLatin1String("file.importSut")) {
                found = true;
                QCOMPARE(cmd.menu, QStringLiteral("File/Import"));
                QCOMPARE(cmd.order, 337);
                QVERIFY(bool(cmd.run));
            }
        }
        QVERIFY(found);
    }
};

QTEST_MAIN(TstSutImport)
#include "tst_sut_import.moc"
