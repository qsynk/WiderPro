#include "core/Document.h"
#include "io/clip/ClipFile.h"
#include "io/clip/ClipScene.h"

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QUndoStack>
#include <QtTest>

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
    QString extra; // Additional column assignment, e.g. "TextLayerString='hi'"
};

QByteArray makeDb(int w, int h, const std::vector<Spec> &layers,
    const std::vector<std::pair<int, QByteArray>> &offscreens, bool timeline = false)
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
               "LayerRenderMipmap INT, TextLayerString TEXT, LayerDraft INT)");
        for (const Spec &s : layers) {
            QSqlQuery ins(db);
            ins.prepare("INSERT INTO Layer (MainId,CanvasId,LayerName,LayerFolder,LayerFirstChildIndex,"
                        "LayerNextIndex,LayerOpacity,LayerComposite,LayerVisibility,LayerClip,LayerLock,"
                        "LayerRenderMipmap,TextLayerString) VALUES (?,1,?,?,?,?,?,?,?,?,?,?,?)");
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
            ins.addBindValue(s.extra.isEmpty() ? QVariant() : QVariant(s.extra));
            if (!ins.exec()) qWarning("insert layer failed");
        }
        // Mipmap n -> MipmapInfo n -> Offscreen n
        q.exec("CREATE TABLE Mipmap (MainId INTEGER PRIMARY KEY, BaseMipmapInfo INT)");
        q.exec("CREATE TABLE MipmapInfo (MainId INTEGER PRIMARY KEY, Offscreen INT)");
        q.exec("CREATE TABLE Offscreen (MainId INTEGER PRIMARY KEY, BlockData BLOB, Attribute BLOB)");
        for (const auto &o : offscreens) {
            q.exec(QString("INSERT INTO Mipmap VALUES (%1,%1)").arg(o.first));
            q.exec(QString("INSERT INTO MipmapInfo VALUES (%1,%1)").arg(o.first));
            QSqlQuery ins(db);
            ins.prepare("INSERT INTO Offscreen VALUES (?,?,NULL)");
            ins.addBindValue(o.first);
            ins.addBindValue(o.second);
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
    note.extra = "hello";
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
        QCOMPARE(io::clip::blendModeFromClip(22, &exact), int(BlendMode::Normal)); // Hue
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
        doc.undoStack()->redo();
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
};

QTEST_MAIN(TstClipImport)
#include "tst_clip_import.moc"
