#include "core/Document.h"
#include "io/clip/ClipFile.h"
#include "io/clip/ClipScene.h"

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QUndoStack>
#include <QtTest>

#include <map>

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
QByteArray u16(const char *s)
{
    QByteArray o;
    for (const char *c = s; *c; ++c)
        o.append('\0').append(*c);
    return o;
}
QByteArray chunk(const char *tag, const QByteArray &data)
{
    QByteArray b(tag, 8);
    put64(b, quint64(data.size()));
    return b + data;
}

struct Tile {
    int index;
    QByteArray raw; // Decompressed
};

QByteArray rgbaTile(int r, int g, int b, int a)
{
    QByteArray raw(65536 * 5, '\0');
    for (int i = 0; i < 65536; ++i) {
        raw[i] = char(a);
        raw[65536 + i * 4 + 0] = char(b);
        raw[65536 + i * 4 + 1] = char(g);
        raw[65536 + i * 4 + 2] = char(r);
    }
    return raw;
}

QByteArray externalChunk(const QByteArray &id, const std::vector<Tile> &tiles)
{
    QByteArray blocks;
    for (const Tile &t : tiles) {
        put32(blocks, 19);
        blocks += u16("BlockDataBeginChunk");
        put32(blocks, quint32(t.index));
        put32(blocks, quint32(t.raw.size()));
        put32(blocks, 256);
        put32(blocks, 256);
        put32(blocks, 1);
        const QByteArray z = qCompress(t.raw).mid(4);
        put32(blocks, quint32(z.size() + 4));
        const quint32 le = quint32(z.size());
        blocks.append(char(le)).append(char(le >> 8)).append(char(le >> 16)).append(char(le >> 24));
        blocks += z;
    }
    put32(blocks, 17);
    blocks += u16("BlockDataEndChunk");
    QByteArray d;
    put64(d, quint64(id.size()));
    d += id;
    put64(d, quint64(blocks.size()));
    d += blocks;
    return chunk("CHNKExta", d);
}

struct Spec {
    qint64 id;
    QString name;
    int folder = 0;
    int firstChild = 0;
    int next = 0;
    int opacity = 256;
    int composite = 0;
    int visible = 1;
    int clip = 0;
    int lock = 0;
    int mipmap = 0; // Layer.LayerRenderMipmap
    QString extra; // SQL column assignments, e.g. "TextLayerString='hi'"
};

QByteArray makeDb(int w, int h, const std::vector<Spec> &layers,
    const std::vector<std::pair<int, QByteArray>> &offscreens, bool timeline = false,
    const std::map<int, QByteArray> &attrs = {})
{
    QTemporaryFile f;
    f.open();
    const QString path = f.fileName();
    f.close();
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("mk"));
        db.setDatabaseName(path);
        db.open();
        QSqlQuery q(db);
        q.exec("CREATE TABLE Canvas (MainId INTEGER PRIMARY KEY, CanvasWidth INT, CanvasHeight INT, "
               "CanvasResolution REAL, CanvasRootFolder INT)");
        q.exec(QString("INSERT INTO Canvas VALUES (1,%1,%2,350.0,1)").arg(w).arg(h));
        q.exec("CREATE TABLE Layer (MainId INTEGER PRIMARY KEY, CanvasId INT, LayerName TEXT, "
               "LayerFolder INT, LayerFirstChildIndex INT, LayerNextIndex INT, LayerOpacity INT, "
               "LayerComposite INT, LayerVisibility INT, LayerClip INT, LayerLock INT, "
               "LayerRenderMipmap INT, TextLayerString TEXT, LayerDraft INT, ReferenceLayer INT, "
               "VectorNormalType INT, FilterLayerInfo BLOB, Layer3DInfo BLOB)");
        for (const Spec &s : layers) {
            QSqlQuery ins(db);
            ins.prepare("INSERT INTO Layer (MainId,CanvasId,LayerName,LayerFolder,LayerFirstChildIndex,"
                        "LayerNextIndex,LayerOpacity,LayerComposite,LayerVisibility,LayerClip,LayerLock,"
                        "LayerRenderMipmap) VALUES (?,1,?,?,?,?,?,?,?,?,?,?)");
            ins.addBindValue(s.id);
            ins.addBindValue(s.name);
            ins.addBindValue(s.folder);
            ins.addBindValue(s.firstChild);
            ins.addBindValue(s.next);
            ins.addBindValue(s.opacity);
            ins.addBindValue(s.composite);
            ins.addBindValue(s.visible);
            ins.addBindValue(s.clip);
            ins.addBindValue(s.lock);
            ins.addBindValue(s.mipmap);
            if (!ins.exec()) qWarning("insert layer failed");
            if (!s.extra.isEmpty() && !q.exec(QString("UPDATE Layer SET %1 WHERE MainId=%2").arg(s.extra).arg(s.id)))
                qWarning("update layer failed");
        }
        // Mipmap n -> MipmapInfo n -> Offscreen n
        q.exec("CREATE TABLE Mipmap (MainId INTEGER PRIMARY KEY, BaseMipmapInfo INT)");
        q.exec("CREATE TABLE MipmapInfo (MainId INTEGER PRIMARY KEY, Offscreen INT)");
        q.exec("CREATE TABLE Offscreen (MainId INTEGER PRIMARY KEY, BlockData BLOB, Attribute BLOB)");
        for (const auto &o : offscreens) {
            q.exec(QString("INSERT INTO Mipmap VALUES (%1,%1)").arg(o.first));
            q.exec(QString("INSERT INTO MipmapInfo VALUES (%1,%1)").arg(o.first));
            QSqlQuery ins(db);
            ins.prepare("INSERT INTO Offscreen VALUES (?,?,?)");
            ins.addBindValue(o.first);
            ins.addBindValue(o.second);
            const auto at = attrs.find(o.first);
            ins.addBindValue(at == attrs.end() ? QVariant() : QVariant(at->second));
            ins.exec();
        }
        if (timeline) {
            q.exec("CREATE TABLE TimeLine (MainId INTEGER PRIMARY KEY, StartFrame INT, EndFrame INT, "
                   "FrameRate REAL)");
            q.exec("INSERT INTO TimeLine VALUES (1,0,36,12.0)");
        }
        db.close();
    }
    QSqlDatabase::removeDatabase(QStringLiteral("mk"));
    QFile r(path);
    r.open(QIODevice::ReadOnly);
    return r.readAll();
}

QByteArray makeClip(const QByteArray &db, const QList<QByteArray> &extras)
{
    QByteArray body = chunk("CHNKHead", QByteArray(40, '\0'));
    for (const QByteArray &e : extras)
        body += e;
    body += chunk("CHNKSQLi", db);
    body += chunk("CHNKFoot", {});
    QByteArray file("CSFCHUNK", 8);
    put64(file, quint64(body.size() + 24));
    put64(file, 24);
    return file + body;
}

QByteArray id(char c)
{
    return "extrnlid" + QByteArray(32, c);
}

// Canvas 300x200 (2x1 tiles). Layer tree (top to bottom):
//   2 "Paint" (clipped, locked, multiply, 50 %), 3 "Folder" { 4 "Ink", 5 "Note" (text) }, 6 "BG"
QByteArray sample(bool timeline = false)
{
    std::vector<Spec> l;
    l.push_back({ 1, "Root", 1, 2, 0 });
    Spec paint { 2, "Paint", 0, 0, 3, 128, 2, 1, 1, 1, 10 };
    l.push_back(paint);
    l.push_back({ 3, "Folder", 1, 4, 6, 200, 0, 1 });
    l.push_back({ 4, "Ink", 0, 0, 5, 256, 0, 1, 0, 0, 11 });
    Spec note { 5, "Note", 0, 0, 0, 256, 0, 0 };
    note.extra = "TextLayerString='hello'";
    l.push_back(note);
    l.push_back({ 6, "BG", 0, 0, 0, 256, 0, 1, 0, 0, 12 });
    const auto db = makeDb(300, 200, l,
        { { 10, id('a') }, { 11, id('b') }, { 12, id('c') } }, timeline);
    // Paint: tile 0 solid red; Ink: tile 1 (x 256..299) solid green; BG: both tiles blue
    return makeClip(db,
        { externalChunk(id('a'), { { 0, rgbaTile(255, 0, 0, 255) } }),
            externalChunk(id('b'), { { 1, rgbaTile(0, 255, 0, 255) } }),
            externalChunk(id('c'), { { 0, rgbaTile(0, 0, 255, 255) }, { 1, rgbaTile(0, 0, 255, 255) } }) });
}

const io::clip::ClipLayer *child(const io::clip::ClipLayer &l, const QString &name)
{
    for (const auto &c : l.children)
        if (c.name == name)
            return &c;
    return nullptr;
}

} // namespace

class TstClipImport : public QObject {
    Q_OBJECT

private slots:
    void container_data()
    {
        QTest::addColumn<QByteArray>("data");
        const QByteArray ok = sample();
        QTest::newRow("empty") << QByteArray();
        QTest::newRow("magic only") << QByteArray("CSFCHUNK");
        QTest::newRow("bad magic") << (QByteArray("XXXXXXXX") + ok.mid(8));
        QTest::newRow("no sqlite") << makeClip(QByteArray(), {});
        QTest::newRow("garbage sqlite") << makeClip(QByteArray(500, 'x'), {});
        for (int cut : { 24, 30, 40, 63, 100, 400, int(ok.size()) / 2, int(ok.size()) - 20 })
            QTest::newRow(qPrintable(QString("truncated %1").arg(cut))) << ok.left(cut);
        QByteArray hugeChunk = ok;
        hugeChunk.replace(24 + 8, 8, QByteArray::fromHex("7fffffffffffffff"));
        QTest::newRow("huge chunk size") << hugeChunk;
    }
    void container()
    {
        QFETCH(QByteArray, data);
        io::clip::ClipDocument doc;
        QString err;
        QVERIFY(!io::clip::readClipData(data, &doc, &err));
        QVERIFY(!err.isEmpty());
    }

    void layerTree()
    {
        io::clip::ClipDocument doc;
        QString err;
        QVERIFY2(io::clip::readClipData(sample(), &doc, &err), qPrintable(err));
        QCOMPARE(doc.width, 300);
        QCOMPARE(doc.height, 200);
        QCOMPARE(doc.dpi, 350.0);
        QCOMPARE(doc.root.children.size(), size_t(3)); // Paint, Folder, BG (top to bottom)
        QCOMPARE(doc.root.children[0].name, QString("Paint"));
        QCOMPARE(doc.root.children[1].name, QString("Folder"));
        QCOMPARE(doc.root.children[2].name, QString("BG"));
        const auto &paint = doc.root.children[0];
        QVERIFY(paint.clipToBelow);
        QVERIFY(paint.locked);
        QCOMPARE(paint.opacity, 128);
        QCOMPARE(paint.composite, 2);
        const auto &folder = doc.root.children[1];
        QVERIFY(folder.folder);
        QCOMPARE(folder.opacity, 200);
        QCOMPARE(folder.children.size(), size_t(2));
        QVERIFY(child(folder, "Note")->placeholder);
        QVERIFY(!child(folder, "Note")->visible);
        QVERIFY(child(folder, "Note")->image.isNull());
        QVERIFY(doc.warnings.join('\n').contains("text layer"));
    }

    void pixels()
    {
        io::clip::ClipDocument doc;
        QString err;
        QVERIFY2(io::clip::readClipData(sample(), &doc, &err), qPrintable(err));
        const auto &paint = doc.root.children[0];
        // Tile 0 is 256x200 of the 300x200 canvas (cropped by the canvas height).
        QCOMPARE(paint.pos, QPoint(0, 0));
        QCOMPARE(paint.image.size(), QSize(256, 200));
        QCOMPARE(paint.image.pixel(0, 0), qRgba(255, 0, 0, 255));
        QCOMPARE(paint.image.pixel(255, 199), qRgba(255, 0, 0, 255));
        const auto *ink = child(doc.root.children[1], "Ink");
        QCOMPARE(ink->pos, QPoint(256, 0));
        QCOMPARE(ink->image.size(), QSize(44, 200));
        QCOMPARE(ink->image.pixel(43, 199), qRgba(0, 255, 0, 255));
        const auto &bg = doc.root.children[2];
        QCOMPARE(bg.image.size(), QSize(300, 200));
        QCOMPARE(bg.image.pixel(299, 0), qRgba(0, 0, 255, 255));
        QCOMPARE(bg.image.pixel(256, 100), qRgba(0, 0, 255, 255));
    }

    void semiTransparentAndGray()
    {
        // 50 % alpha is premultiplied after decoding; a one-channel tile is black ink.
        QByteArray gray(65536, '\0');
        gray[0] = char(255);
        gray[1] = char(128);
        std::vector<Spec> l { { 1, "Root", 1, 2, 0 }, { 2, "A", 0, 0, 3, 256, 0, 1, 0, 0, 10 },
            { 3, "B", 0, 0, 0, 256, 0, 1, 0, 0, 11 } };
        const auto db = makeDb(256, 256, l, { { 10, id('a') }, { 11, id('b') } });
        const QByteArray file = makeClip(db,
            { externalChunk(id('a'), { { 0, rgbaTile(200, 100, 50, 128) } }),
                externalChunk(id('b'), { { 0, gray } }) });
        io::clip::ClipDocument doc;
        QString err;
        QVERIFY2(io::clip::readClipData(file, &doc, &err), qPrintable(err));
        const QRgb a = doc.root.children[0].image.pixel(0, 0);
        QCOMPARE(qAlpha(a), 128);
        QVERIFY(qAbs(qRed(a) - 100) <= 1); // 200 * 128 / 255
        const auto &b = doc.root.children[1];
        QCOMPARE(b.image.size(), QSize(2, 1));
        QCOMPARE(b.image.pixel(0, 0), qRgba(0, 0, 0, 255));
        QCOMPARE(qAlpha(b.image.pixel(1, 0)), 128);
    }

    void cyclicTreeTerminates()
    {
        // Layer 3 points back at its parent chain and at itself.
        std::vector<Spec> l { { 1, "Root", 1, 2, 0 }, { 2, "F", 1, 3, 0 },
            { 3, "G", 1, 2, 3 } };
        const auto db = makeDb(64, 64, l, {});
        io::clip::ClipDocument doc;
        QString err;
        QVERIFY2(io::clip::readClipData(makeClip(db, {}), &doc, &err), qPrintable(err));
        QVERIFY(doc.root.children.size() <= 2);
    }

    void missingPixelData()
    {
        std::vector<Spec> l { { 1, "Root", 1, 2, 0 }, { 2, "A", 0, 0, 0, 256, 0, 1, 0, 0, 10 } };
        const auto db = makeDb(64, 64, l, { { 10, id('z') } });
        io::clip::ClipDocument doc;
        QString err;
        QVERIFY2(io::clip::readClipData(makeClip(db, {}), &doc, &err), qPrintable(err));
        QVERIFY(doc.root.children[0].image.isNull());
        QVERIFY(doc.warnings.join('\n').contains("missing"));
    }

    void corruptTileSkipped()
    {
        QByteArray ext = externalChunk(id('a'), { { 0, rgbaTile(1, 2, 3, 255) } });
        for (int i = ext.size() - 60; i < ext.size() - 40; ++i) // Damage the zlib stream
            ext[i] = char(0xAA);
        std::vector<Spec> l { { 1, "Root", 1, 2, 0 }, { 2, "A", 0, 0, 0, 256, 0, 1, 0, 0, 10 } };
        const auto db = makeDb(64, 64, l, { { 10, id('a') } });
        io::clip::ClipDocument doc;
        QString err;
        QVERIFY2(io::clip::readClipData(makeClip(db, { ext }), &doc, &err), qPrintable(err));
        QVERIFY(doc.root.children[0].image.isNull());
    }

    void absurdCanvasRejected()
    {
        std::vector<Spec> l { { 1, "Root", 1, 0, 0 } };
        io::clip::ClipDocument doc;
        QString err;
        QVERIFY(!io::clip::readClipData(makeClip(makeDb(100000, 100000, l, {}), {}), &doc, &err));
        QVERIFY(!io::clip::readClipData(makeClip(makeDb(0, 50, l, {}), {}), &doc, &err));
    }

    void blendModes()
    {
        bool exact = false;
        QCOMPARE(io::clip::blendModeFromClip(2, &exact), int(BlendMode::Multiply));
        QVERIFY(exact);
        QCOMPARE(io::clip::blendModeFromClip(8), int(BlendMode::Screen));
        QCOMPARE(io::clip::blendModeFromClip(14), int(BlendMode::Overlay));
        QCOMPARE(io::clip::blendModeFromClip(22, &exact), int(BlendMode::Hue));
        QVERIFY(exact);
        QCOMPARE(io::clip::blendModeFromClip(999, &exact), int(BlendMode::Normal));
        QVERIFY(!exact);
    }

    void importIntoDocument()
    {
        io::clip::ClipDocument clip;
        QString err;
        QVERIFY2(io::clip::readClipData(sample(true), &clip, &err), qPrintable(err));
        QCOMPARE(clip.frameCount, 36);
        QCOMPARE(clip.fps, 12.0);

        Document doc;
        const int before = int(doc.scene().root->children.size());
        const int undoCount = doc.undoStack()->count();
        io::ClipImportReport rep;
        QVERIFY2(io::importClipDocument(&doc, clip, io::ClipImportOptions(), &rep, &err), qPrintable(err));
        QCOMPARE(doc.undoStack()->count(), undoCount + 1); // One undo step
        QCOMPARE(doc.scene().width, 300);
        QCOMPARE(doc.scene().height, 200);
        QCOMPARE(doc.scene().fps, 12.0);
        QCOMPARE(doc.scene().frameCount, 48); // Never shortens the scene
        QCOMPARE(rep.groups, 1);
        QCOMPARE(rep.layers, 4);
        QCOMPARE(rep.placeholders, 1);

        const auto &top = doc.scene().root->children;
        QCOMPARE(int(top.size()), before + 3);
        const Layer *paint = top[0].get();
        QCOMPARE(paint->name, QString("Paint"));
        QVERIFY(paint->clipToBelow);
        QVERIFY(paint->locked);
        QCOMPARE(paint->blend, BlendMode::Multiply);
        QCOMPARE(paint->transform.opacityAt(0), 0.5);
        const Drawing *d = paint->drawingAt(0);
        QVERIFY(d);
        const BitmapCanvas &bm = d->art[int(ArtLayer::Colour)].bitmap;
        QCOMPARE(bm.image.size(), QSize(256, 200));
        QCOMPARE(bm.origin, QPointF(-150, -100)); // Canvas centre is the stage origin
        QCOMPARE(paint->artMode[int(ArtLayer::Colour)], ArtMode::Bitmap);
        const Layer *folder = top[1].get();
        QCOMPARE(folder->type, LayerType::Group);
        QCOMPARE(int(folder->children.size()), 2);
        QCOMPARE(folder->children[0]->name, QString("Ink"));
        QVERIFY(!folder->children[1]->visible);
        QVERIFY(folder->children[1]->drawingAt(0)->art[int(ArtLayer::Colour)].bitmap.isNull());

        doc.undoStack()->undo();
        QCOMPARE(int(doc.scene().root->children.size()), before);
        QCOMPARE(doc.scene().width, 1920);
        QCOMPARE(doc.scene().fps, 24.0);
        QCOMPARE(doc.scene().frameCount, 48);
        doc.undoStack()->redo();
        QCOMPARE(doc.scene().fps, 12.0);
        QCOMPARE(int(doc.scene().root->children.size()), before + 3);
    }

    void fitsInsideSceneWhenNotResizing()
    {
        io::clip::ClipDocument clip;
        QString err;
        QVERIFY2(io::clip::readClipData(sample(), &clip, &err), qPrintable(err));
        Document doc;
        io::ClipImportOptions opt;
        opt.resizeScene = false;
        QVERIFY(io::importClipDocument(&doc, clip, opt, nullptr, &err));
        QCOMPARE(doc.scene().width, 1920);
        const Layer *bg = doc.scene().root->children[2].get();
        const BitmapCanvas &bm = bg->drawingAt(0)->art[int(ArtLayer::Colour)].bitmap;
        QCOMPARE(bm.scale, 1080.0 / 200.0); // min(1920/300, 1080/200)
    }

    void openAsNewScene()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("art.clip");
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(sample());
        f.close();
        QString err;
        io::ClipImportReport rep;
        auto scene = io::sceneFromClipFile(path, &rep, &err);
        QVERIFY2(scene, qPrintable(err));
        QCOMPARE(scene->name, QString("art"));
        QCOMPARE(int(scene->root->children.size()), 3);
        QCOMPARE(scene->width, 300);
        Document doc;
        doc.resetScene(std::move(scene));
        QCOMPARE(int(doc.scene().root->children.size()), 3);

        QVERIFY(!io::sceneFromClipFile(dir.filePath("missing.clip"), nullptr, &err));
        QFile bad(dir.filePath("bad.clip"));
        QVERIFY(bad.open(QIODevice::WriteOnly));
        bad.write(sample().left(200));
        bad.close();
        QVERIFY(!io::sceneFromClipFile(dir.filePath("bad.clip"), nullptr, &err));
    }

    // ---- Hardening ----

    void tileInflateIsCapped()
    {
        // A raw deflate "bomb": a tiny stream that expands to 4 MiB of zeros
        // (qUncompress would happily grow to that and beyond). The tile must
        // be rejected without the inflate ever exceeding 5 * 65536 bytes.
        const QByteArray bomb = qCompress(QByteArray(4 * 1024 * 1024, '\0'), 9);
        QVERIFY(bomb.size() < 8192);
        // An external chunk built by hand holding the bomb as tile 0.
        QByteArray blocks;
        put32(blocks, 19);
        blocks += u16("BlockDataBeginChunk");
        put32(blocks, 0);
        put32(blocks, 5 * 65536);
        put32(blocks, 256);
        put32(blocks, 256);
        put32(blocks, 1);
        const QByteArray z = bomb.mid(4);
        put32(blocks, quint32(z.size() + 4));
        const quint32 le = quint32(z.size());
        blocks.append(char(le)).append(char(le >> 8)).append(char(le >> 16)).append(char(le >> 24));
        blocks += z;
        QByteArray d;
        put64(d, quint64(id('a').size()));
        d += id('a');
        put64(d, quint64(blocks.size()));
        d += blocks;
        std::vector<Spec> l { { 1, "Root", 1, 2, 0 }, { 2, "A", 0, 0, 0, 256, 0, 1, 0, 0, 10 } };
        const auto db = makeDb(256, 256, l, { { 10, id('a') } });
        io::clip::ClipDocument doc;
        QString err;
        QVERIFY2(io::clip::readClipData(makeClip(db, { chunk("CHNKExta", d) }), &doc, &err), qPrintable(err));
        QVERIFY(doc.root.children[0].image.isNull());
        // The same stream sized exactly like a tile does decode (cap is not too tight).
        QByteArray zeros(65536 * 5, '\0');
        io::clip::ClipDocument ok;
        const auto db2 = makeDb(256, 256, l, { { 10, id('a') } });
        QVERIFY(io::clip::readClipData(makeClip(db2, { externalChunk(id('a'), { { 0, zeros } }) }), &ok, &err));
        QVERIFY(ok.root.children[0].image.isNull()); // Fully transparent: nothing to keep
    }

    void inflateHandlesAllBlockTypes()
    {
        // Incompressible data forces stored blocks, repetitive data fixed/dynamic ones.
        QByteArray noise(65536 * 5, '\0');
        quint32 st = 12345;
        for (int i = 0; i < noise.size(); ++i) {
            st = st * 1664525u + 1013904223u;
            noise[i] = char(st >> 24);
        }
        for (int i = 0; i < 65536; ++i)
            noise[i] = char(255); // Opaque
        std::vector<Spec> l { { 1, "Root", 1, 2, 0 }, { 2, "A", 0, 0, 0, 256, 0, 1, 0, 0, 10 } };
        const auto db = makeDb(256, 256, l, { { 10, id('a') } });
        io::clip::ClipDocument doc;
        QString err;
        QVERIFY2(io::clip::readClipData(
                     makeClip(db, { externalChunk(id('a'), { { 0, noise } }) }), &doc, &err), qPrintable(err));
        const QImage &img = doc.root.children[0].image;
        QCOMPARE(img.size(), QSize(256, 256));
        const auto *px = reinterpret_cast<const unsigned char *>(noise.constData());
        // Pixel (5, 7): B G R from the colour plane (alpha 255, so premultiplied == straight).
        const int i = 7 * 256 + 5;
        QCOMPARE(img.pixel(5, 7),
            qRgba(px[65536 + i * 4 + 2], px[65536 + i * 4 + 1], px[65536 + i * 4], 255));
    }

    void oneBitTile()
    {
        QByteArray bits(65536 / 8, '\0');
        bits[0] = char(0x80); // Pixel (0,0) on
        bits[1] = char(0x01); // Pixel (15,0) on
        std::vector<Spec> l { { 1, "Root", 1, 2, 0 }, { 2, "A", 0, 0, 0, 256, 0, 1, 0, 0, 10 } };
        const auto db = makeDb(256, 256, l, { { 10, id('a') } });
        io::clip::ClipDocument doc;
        QString err;
        QVERIFY2(io::clip::readClipData(
                     makeClip(db, { externalChunk(id('a'), { { 0, bits } }) }), &doc, &err), qPrintable(err));
        const auto &a = doc.root.children[0];
        QCOMPARE(a.pos, QPoint(0, 0));
        QCOMPARE(a.image.size(), QSize(16, 1));
        QCOMPARE(a.image.pixel(0, 0), qRgba(0, 0, 0, 255));
        QCOMPARE(qAlpha(a.image.pixel(7, 0)), 0);
        QCOMPARE(a.image.pixel(15, 0), qRgba(0, 0, 0, 255));
    }

    void offscreenParameterSize()
    {
        // The Offscreen Attribute carries the bitmap size after a UTF-16 "Parameter"
        // marker (18 bytes in); here a 300x40 bitmap on a 300x200 canvas.
        QByteArray full = u16("Parameter");
        put32(full, 300);
        put32(full, 40);
        std::vector<Spec> l { { 1, "Root", 1, 2, 0 }, { 2, "A", 0, 0, 0, 256, 0, 1, 0, 0, 10 } };
        const auto db = makeDb(300, 200, l, { { 10, id('a') } }, false, { { 10, full } });
        io::clip::ClipDocument doc;
        QString err;
        // Tile row 0 only (the bitmap is 40 px tall): two tiles of solid red.
        QVERIFY2(io::clip::readClipData(
                     makeClip(db, { externalChunk(id('a'), { { 0, rgbaTile(255, 0, 0, 255) }, { 1, rgbaTile(255, 0, 0, 255) } }) }),
                     &doc, &err), qPrintable(err));
        const auto &a = doc.root.children[0];
        QCOMPARE(a.image.size(), QSize(300, 40)); // Not 300x200: the Parameter size is used
        QCOMPARE(a.image.pixel(299, 39), qRgba(255, 0, 0, 255));
    }

    void oversizedOffscreenRejected()
    {
        // Parameter claims 30000x4000 (120 Mpx) on a 64x64 canvas.
        QByteArray full = u16("Parameter");
        put32(full, 30000);
        put32(full, 4000);
        std::vector<Spec> l { { 1, "Root", 1, 2, 0 }, { 2, "A", 0, 0, 0, 256, 0, 1, 0, 0, 10 } };
        const auto db = makeDb(64, 64, l, { { 10, id('a') } }, false, { { 10, full } });
        io::clip::ClipDocument doc;
        QString err;
        QVERIFY(io::clip::readClipData(
            makeClip(db, { externalChunk(id('a'), { { 0, rgbaTile(1, 2, 3, 255) } }) }), &doc, &err));
        QVERIFY(doc.root.children[0].image.isNull());
        QVERIFY(doc.warnings.join('\n').contains("too large"));
    }

    void sharedBlockDecodedOnce()
    {
        // Many layers pointing at the same external block share one image.
        std::vector<Spec> l { { 1, "Root", 1, 2, 0 } };
        std::vector<std::pair<int, QByteArray>> offs;
        for (int i = 0; i < 20; ++i) {
            l.push_back({ qint64(2 + i), QString("L%1").arg(i), 0, 0, i == 19 ? 0 : 3 + i, 256, 0, 1, 0, 0, 10 + i });
            offs.push_back({ 10 + i, id('a') });
        }
        const auto db = makeDb(256, 256, l, offs);
        io::clip::ClipDocument doc;
        QString err;
        QVERIFY2(io::clip::readClipData(
                     makeClip(db, { externalChunk(id('a'), { { 0, rgbaTile(9, 8, 7, 255) } }) }), &doc, &err),
            qPrintable(err));
        QCOMPARE(doc.root.children.size(), size_t(20));
        for (const auto &c : doc.root.children) {
            QCOMPARE(c.image.pixel(1, 1), qRgba(9, 8, 7, 255));
            QCOMPARE(c.image.constBits(), doc.root.children[0].image.constBits()); // Shared pixels
        }
    }

    void cancelStopsTheRead()
    {
        std::atomic<bool> cancel(true);
        io::clip::ClipDocument doc;
        QString err;
        QVERIFY(!io::clip::readClipData(sample(), &doc, &err, &cancel));
        QVERIFY(err.contains("cancel", Qt::CaseInsensitive));
        cancel = false;
        QVERIFY(io::clip::readClipData(sample(), &doc, &err, &cancel));
    }

    void trailingBytesAndBadHeaderOffsetTolerated()
    {
        const QByteArray ok = sample();
        io::clip::ClipDocument doc;
        QString err;
        // Padding after the footer chunk.
        QVERIFY2(io::clip::readClipData(ok + QByteArray(100, '\0'), &doc, &err), qPrintable(err));
        QCOMPARE(doc.root.children.size(), size_t(3));
        // Footer missing, then junk: the chunks before the junk are used.
        QByteArray noFoot = ok.left(ok.size() - 16) + QByteArray(37, 'x');
        QVERIFY2(io::clip::readClipData(noFoot, &doc, &err), qPrintable(err));
        // A header offset that points into the middle of a chunk falls back to 24.
        QByteArray badOff = ok;
        badOff.replace(16, 8, QByteArray::fromHex("0000000000000040"));
        QVERIFY2(io::clip::readClipData(badOff, &doc, &err), qPrintable(err));
        QCOMPARE(doc.root.children.size(), size_t(3));
        // Junk right after the header is still an error.
        QByteArray junk = ok.left(24) + QByteArray(64, 'x');
        QVERIFY(!io::clip::readClipData(junk, &doc, &err));
    }

    void flagsAndPlaceholders()
    {
        std::vector<Spec> l { { 1, "Root", 1, 2, 0 }, { 2, "Draft", 0, 0, 3, 256, 0, 1, 0, 0, 10 },
            { 3, "Ref", 0, 0, 4, 256, 0, 1, 0, 0, 10 }, { 4, "Vec", 0, 0, 5, 256, 0, 1, 0, 0, 10 },
            { 5, "Filt", 0, 0, 6, 256, 0, 1, 0, 0, 10 }, { 6, "ThreeD", 0, 0, 7, 256, 0, 1, 0, 0, 10 },
            { 7, "NoRaster", 0, 0, 0, 256, 0, 1, 0, 0, 0 } };
        l[1].extra = "LayerDraft=1";
        l[2].extra = "ReferenceLayer=1";
        l[3].extra = "VectorNormalType=1";
        l[4].extra = "FilterLayerInfo=x'0102'";
        l[5].extra = "Layer3DInfo=x'0102'";
        const auto db = makeDb(64, 64, l, { { 10, id('a') } });
        io::clip::ClipDocument doc;
        QString err;
        QVERIFY2(io::clip::readClipData(
                     makeClip(db, { externalChunk(id('a'), { { 0, rgbaTile(1, 2, 3, 255) } }) }), &doc, &err),
            qPrintable(err));
        QCOMPARE(doc.root.children.size(), size_t(6));
        const auto &c = doc.root.children;
        QVERIFY(c[0].draft && !c[0].reference && !c[0].placeholder);
        QVERIFY(c[1].reference && !c[1].draft);
        QVERIFY(c[2].placeholder && c[2].note == "vector layer");
        QVERIFY(c[3].placeholder && c[3].note == "filter layer");
        QVERIFY(c[4].placeholder && c[4].note == "3D layer");
        QVERIFY(c[5].placeholder && c[5].note == "layer without raster data");
        QVERIFY(!c[0].image.isNull());
    }

    void hostileSqliteBlobsAreTruncated()
    {
        // A 1 MiB blob in a Layer column must not be copied whole into memory;
        // the layer still imports (blobs only matter as present / absent).
        std::vector<Spec> l { { 1, "Root", 1, 2, 0 }, { 2, "T", 0, 0, 0, 256, 0, 1, 0, 0, 0 } };
        const auto db = makeDb(64, 64, l, {});
        // Patch in the blob through a second pass is awkward; instead build one and re-open.
        QTemporaryFile f;
        QVERIFY(f.open());
        f.write(db);
        f.flush();
        {
            QSqlDatabase d = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("blob"));
            d.setDatabaseName(f.fileName());
            QVERIFY(d.open());
            QSqlQuery q(d);
            q.prepare("UPDATE Layer SET FilterLayerInfo=? WHERE MainId=2");
            q.addBindValue(QByteArray(1 << 20, 'z'));
            QVERIFY(q.exec());
            d.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("blob"));
        QFile r(f.fileName());
        QVERIFY(r.open(QIODevice::ReadOnly));
        io::clip::ClipDocument doc;
        QString err;
        QVERIFY2(io::clip::readClipData(makeClip(r.readAll(), {}), &doc, &err), qPrintable(err));
        QCOMPARE(doc.root.children.size(), size_t(1));
        QVERIFY(doc.root.children[0].placeholder);
        QCOMPARE(doc.root.children[0].note, QString("filter layer"));
    }
};

QTEST_MAIN(TstClipImport)
#include "tst_clip_import.moc"
