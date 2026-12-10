// PSD/PSB, OpenToonz import, 16-bit PNG/TIFF, OpenEXR export and .wpkg packages.

#include "core/Document.h"
#include "io/ProjectIO.h"
#include "io/export/ExportWriters.h"
#include "io/export/TiffWriter.h"
#include "io/exr/ExrWriter.h"
#include "io/opentoonz/OpenToonzImport.h"
#include "io/package/Package.h"
#include "io/package/ZipFile.h"
#include "io/psd/PsdFile.h"
#include "io/psd/PsdScene.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QImageReader>
#include <QPainter>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QTest>

using namespace wp;
namespace pf = wp::io::psd;

namespace {

// Gradient-ish test pattern with full 16-bit sample values.
QImage pattern16(int w, int h, int seed)
{
    QImage img(w, h, QImage::Format_RGBA64);
    QRandomGenerator rng{quint32(seed)};
    for (int y = 0; y < h; ++y) {
        quint16 *line = reinterpret_cast<quint16 *>(img.scanLine(y));
        for (int x = 0; x < w; ++x) {
            line[x * 4 + 0] = quint16((x * 65535) / std::max(1, w - 1));
            line[x * 4 + 1] = quint16((y * 65535) / std::max(1, h - 1));
            line[x * 4 + 2] = quint16(rng.generate() & 0xffff);
            line[x * 4 + 3] = (x + y) % 7 == 0 ? quint16(32768) : quint16(65535);
        }
    }
    return img;
}

// 8-bit-exact pattern (every sample is v * 257).
QImage pattern8(int w, int h, int seed)
{
    QImage img = pattern16(w, h, seed);
    for (int y = 0; y < h; ++y) {
        quint16 *line = reinterpret_cast<quint16 *>(img.scanLine(y));
        for (int i = 0; i < w * 4; ++i)
            line[i] = quint16((line[i] >> 8) * 257);
    }
    return img;
}

QImage solidBitmap(int w, int h, const QColor &c)
{
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    img.fill(c);
    return img;
}

pf::PsdLayer makeLayer(const QString &name, QPoint pos, const QImage &img, int opacity = 255)
{
    pf::PsdLayer l;
    l.name = name;
    l.pos = pos;
    l.image = img;
    l.opacity = opacity;
    return l;
}

pf::PsdLayer makeGroupEnd()
{
    pf::PsdLayer l;
    l.kind = pf::LayerKind::GroupEnd;
    l.name = QStringLiteral("</Layer group>");
    return l;
}

pf::PsdLayer makeGroup(const QString &name)
{
    pf::PsdLayer l;
    l.kind = pf::LayerKind::GroupOpen;
    l.name = name;
    return l;
}

bool sameImage(const QImage &a, const QImage &b)
{
    return a.size() == b.size() && a.convertToFormat(QImage::Format_RGBA64)
        == b.convertToFormat(QImage::Format_RGBA64);
}

void addBitmapLayer(Scene &scene, const QString &name, const QImage &img, const QPointF &origin)
{
    auto layer = std::make_unique<Layer>(LayerType::Drawing, name);
    layer->artMode[int(ArtLayer::Colour)] = ArtMode::Bitmap;
    Drawing d;
    d.name = QStringLiteral("1");
    d.layer(ArtLayer::Colour).bitmap.image = img;
    d.layer(ArtLayer::Colour).bitmap.origin = origin;
    layer->drawings[d.name] = d;
    layer->exposure = QVector<QString>(scene.frameCount, QStringLiteral("1"));
    scene.root->addChild(std::move(layer), 0);
}

} // namespace

class TestStudioFiles : public QObject {
    Q_OBJECT

private slots:
    // ---- PSD -------------------------------------------------------------------------------
    void packBitsRoundTrip()
    {
        QByteArray data;
        for (int i = 0; i < 300; ++i)
            data.append(char(i % 5 == 0 ? 7 : i));
        data.append(QByteArray(200, 'x'));
        data.append(QByteArray("abcabcabc"));
        const QByteArray packed = pf::packBits(reinterpret_cast<const uchar *>(data.constData()),
            int(data.size()));
        QByteArray out(data.size(), '\0');
        QVERIFY(pf::unpackBits(reinterpret_cast<const uchar *>(packed.constData()),
            int(packed.size()), reinterpret_cast<uchar *>(out.data()), int(out.size())));
        QCOMPARE(out, data);
        QVERIFY(packed.size() < data.size());
    }

    void psdRoundTrip8()
    {
        pf::PsdDocument doc;
        doc.width = 64;
        doc.height = 48;
        doc.depth = 8;
        doc.layers.push_back(makeLayer(QStringLiteral("Background"), QPoint(0, 0), pattern8(64, 48, 1)));
        doc.layers.push_back(makeGroupEnd());
        pf::PsdLayer inner = makeLayer(QStringLiteral("Line art レイヤー"), QPoint(5, -3), pattern8(20, 17, 2), 128);
        inner.visible = false;
        inner.blendKey = "mul ";
        doc.layers.push_back(inner);
        doc.layers.push_back(makeGroup(QStringLiteral("A")));
        QImage flat(64, 48, QImage::Format_RGBA64);
        flat.fill(Qt::white);
        doc.merged = flat;

        QString err;
        const QByteArray bytes = pf::writePsd(doc, &err);
        QVERIFY2(!bytes.isEmpty(), qPrintable(err));
        QVERIFY(bytes.startsWith("8BPS"));
        QCOMPARE(quint8(bytes[5]), quint8(1)); // PSD version 1

        pf::PsdDocument back;
        QVERIFY2(pf::readPsd(bytes, &back, &err), qPrintable(err));
        QCOMPARE(back.width, 64);
        QCOMPARE(back.height, 48);
        QCOMPARE(back.depth, 8);
        QVERIFY(!back.large);
        QCOMPARE(back.layers.size(), 4);
        QCOMPARE(back.layers[0].name, QStringLiteral("Background"));
        QVERIFY(sameImage(back.layers[0].image, doc.layers[0].image));
        QCOMPARE(back.layers[1].kind, pf::LayerKind::GroupEnd);
        QCOMPARE(back.layers[2].name, inner.name);
        QCOMPARE(back.layers[2].opacity, 128);
        QVERIFY(!back.layers[2].visible);
        QCOMPARE(back.layers[2].blendKey, QByteArray("mul "));
        QCOMPARE(back.layers[2].pos, QPoint(5, -3));
        QVERIFY(sameImage(back.layers[2].image, inner.image));
        QCOMPARE(back.layers[3].kind, pf::LayerKind::GroupOpen);
        QCOMPARE(back.layers[3].name, QStringLiteral("A"));
        QVERIFY(!back.merged.isNull());
        QVERIFY(back.layers[0].visible);

        // RLE: a flat layer must compress well.
        pf::PsdDocument flatDoc;
        flatDoc.width = 200;
        flatDoc.height = 200;
        QImage white(200, 200, QImage::Format_RGBA64);
        white.fill(Qt::white);
        flatDoc.layers.push_back(makeLayer(QStringLiteral("flat"), QPoint(0, 0), white));
        flatDoc.merged = white;
        QVERIFY(pf::writePsd(flatDoc).size() < 200 * 200 * 4 / 4);
    }

    void psdRoundTrip16()
    {
        pf::PsdDocument doc;
        doc.width = 40;
        doc.height = 30;
        doc.depth = 16;
        doc.layers.push_back(makeLayer(QStringLiteral("deep"), QPoint(2, 3), pattern16(30, 20, 9)));
        doc.merged = pattern16(40, 30, 3);
        QString err;
        const QByteArray bytes = pf::writePsd(doc, &err);
        QVERIFY2(!bytes.isEmpty(), qPrintable(err));
        QVERIFY(bytes.contains("Lr16")); // 16-bit documents keep layers in the Lr16 block
        pf::PsdDocument back;
        QVERIFY2(pf::readPsd(bytes, &back, &err), qPrintable(err));
        QCOMPARE(back.depth, 16);
        QCOMPARE(back.layers.size(), 1);
        QVERIFY(sameImage(back.layers[0].image, doc.layers[0].image));
        QCOMPARE(back.layers[0].pos, QPoint(2, 3));
    }

    void psbHeader()
    {
        for (int depth : { 8, 16 }) {
            pf::PsdDocument doc;
            doc.width = 33;
            doc.height = 21;
            doc.depth = depth;
            doc.large = true;
            doc.layers.push_back(makeLayer(QStringLiteral("big"), QPoint(1, 1), pattern8(30, 18, 5)));
            doc.layers.push_back(makeGroupEnd());
            doc.layers.push_back(makeLayer(QStringLiteral("in"), QPoint(0, 0), pattern8(10, 10, 6)));
            doc.layers.push_back(makeGroup(QStringLiteral("G")));
            doc.merged = pattern8(33, 21, 4);
            QString err;
            const QByteArray bytes = pf::writePsd(doc, &err);
            QVERIFY2(!bytes.isEmpty(), qPrintable(err));
            QVERIFY(bytes.startsWith("8BPS"));
            QCOMPARE(quint8(bytes[4]), quint8(0));
            QCOMPARE(quint8(bytes[5]), quint8(2)); // PSB version 2
            pf::PsdDocument back;
            QVERIFY2(pf::readPsd(bytes, &back, &err), qPrintable(err));
            QVERIFY(back.large);
            QCOMPARE(back.layers.size(), 4);
            QVERIFY(sameImage(back.layers[0].image, doc.layers[0].image));
            QCOMPARE(back.layers[3].name, QStringLiteral("G"));
            QVERIFY(!back.merged.isNull());
        }
    }

    void psdRejectsGarbage()
    {
        pf::PsdDocument d;
        QString err;
        QVERIFY(!pf::readPsd(QByteArray("not a psd file at all, definitely"), &d, &err));
        QVERIFY(!err.isEmpty());
        pf::PsdDocument doc;
        doc.width = 8;
        doc.height = 8;
        doc.layers.push_back(makeLayer(QStringLiteral("x"), QPoint(0, 0), pattern8(8, 8, 1)));
        QByteArray bytes = pf::writePsd(doc);
        bytes.truncate(bytes.size() / 2);
        QVERIFY(!pf::readPsd(bytes, &d, &err));
    }

    void psdExportFromScene()
    {
        Document doc;
        Scene &scene = doc.scene();
        scene.width = 64;
        scene.height = 48;
        scene.root->children.clear();
        addBitmapLayer(scene, QStringLiteral("BG"), solidBitmap(64, 48, QColor(200, 30, 30)),
            QPointF(-32, -24));
        addBitmapLayer(scene, QStringLiteral("Ball"), solidBitmap(10, 10, QColor(30, 30, 220)),
            QPointF(-5, -5));
        Layer *ball = scene.root->children[0].get();
        ball->blend = BlendMode::Multiply;
        ball->transform.channel(Channel::Opacity).setBaseValue(50);
        auto hidden = std::make_unique<Layer>(LayerType::Drawing, QStringLiteral("Hidden"));
        hidden->visible = false;
        scene.root->addChild(std::move(hidden), 0);

        for (int depth : { 8, 16 }) {
            const pf::PsdDocument built = io::buildLayeredFrame(scene, 0, depth);
            QCOMPARE(built.width, 64);
            QCOMPARE(built.depth, depth);
            // bottom to top: BG, Ball, Hidden
            QCOMPARE(built.layers.size(), 3);
            QCOMPARE(built.layers[0].name, QStringLiteral("BG"));
            QCOMPARE(built.layers[1].name, QStringLiteral("Ball"));
            QCOMPARE(built.layers[1].opacity, 128);
            QCOMPARE(built.layers[1].blendKey, QByteArray("mul "));
            QCOMPARE(built.layers[1].image.size(), QSize(10, 10));
            QCOMPARE(built.layers[1].pos, QPoint(27, 19));
            QVERIFY(!built.layers[2].visible);

            QTemporaryDir dir;
            const QString path = dir.filePath(QStringLiteral("f.psd"));
            QString err;
            QVERIFY2(io::exportLayeredPsd(scene, 0, depth, false, 1.0, path, &err), qPrintable(err));
            pf::PsdDocument back;
            QVERIFY2(pf::readPsdFile(path, &back, &err), qPrintable(err));
            QCOMPARE(back.layers.size(), 3);
            QCOMPARE(back.depth, depth);
            QCOMPARE(back.layers[1].opacity, 128);
        }
    }

    void psdImportLayersAndGroups()
    {
        pf::PsdDocument psd;
        psd.width = 100;
        psd.height = 60;
        psd.layers.push_back(makeLayer(QStringLiteral("BG"), QPoint(0, 0), pattern8(100, 60, 1)));
        psd.layers.push_back(makeGroupEnd());
        pf::PsdLayer a = makeLayer(QStringLiteral("Face"), QPoint(10, 10), pattern8(20, 20, 2), 191);
        a.blendKey = "scrn";
        psd.layers.push_back(a);
        pf::PsdLayer b = makeLayer(QStringLiteral("Hair"), QPoint(30, 5), pattern8(8, 8, 3));
        b.visible = false;
        psd.layers.push_back(b);
        psd.layers.push_back(makeGroup(QStringLiteral("Character")));

        Document doc;
        const int before = int(doc.scene().root->children.size());
        io::PsdImportOptions o;
        io::PsdImportReport rep;
        QString err;
        QVERIFY2(io::importPsdDocument(&doc, psd, QStringLiteral("x"), o, &rep, &err), qPrintable(err));
        Scene &scene = doc.scene();
        QCOMPARE(scene.width, 100);
        QCOMPARE(scene.height, 60);
        QCOMPARE(int(scene.root->children.size()), before + 2);
        Layer *group = scene.root->children[0].get();
        QCOMPARE(group->name, QStringLiteral("Character"));
        QCOMPARE(group->type, LayerType::Group);
        QCOMPARE(int(group->children.size()), 2);
        // children are front to back: Hair (top), Face
        QCOMPARE(group->children[0]->name, QStringLiteral("Hair"));
        QVERIFY(!group->children[0]->visible);
        Layer *face = group->children[1].get();
        QCOMPARE(face->name, QStringLiteral("Face"));
        QCOMPARE(face->blend, BlendMode::Screen);
        QVERIFY(qAbs(face->transform.opacityAt(0) - 191 / 255.0) < 0.01);
        QCOMPARE(face->artMode[int(ArtLayer::Colour)], ArtMode::Bitmap);
        const Drawing *d = face->drawingAt(0);
        QVERIFY(d);
        const BitmapCanvas &bm = d->layer(ArtLayer::Colour).bitmap;
        QCOMPARE(bm.image.size(), QSize(20, 20));
        QCOMPARE(bm.origin, QPointF(10 - 50, 10 - 30));
        QCOMPARE(scene.root->children[1]->name, QStringLiteral("BG"));
        QCOMPARE(rep.layers, 3);
        QCOMPARE(rep.groups, 1);

        // One undo step restores everything.
        doc.undoStack()->undo();
        QCOMPARE(int(doc.scene().root->children.size()), before);
        doc.undoStack()->redo();
        QCOMPARE(int(doc.scene().root->children.size()), before + 2);
    }

    void psdImportAnimationCels()
    {
        pf::PsdDocument psd;
        psd.width = 64;
        psd.height = 64;
        // Group A: three drawings; group B: two drawings + a hidden one; a loose background.
        psd.layers.push_back(makeLayer(QStringLiteral("paper"), QPoint(0, 0), pattern8(64, 64, 1)));
        psd.layers.push_back(makeGroupEnd());
        psd.layers.push_back(makeLayer(QStringLiteral("a1"), QPoint(0, 0), pattern8(10, 10, 2)));
        psd.layers.push_back(makeLayer(QStringLiteral("a2"), QPoint(1, 1), pattern8(10, 10, 3)));
        psd.layers.push_back(makeLayer(QStringLiteral("a3"), QPoint(2, 2), pattern8(10, 10, 4)));
        psd.layers.push_back(makeGroup(QStringLiteral("A")));
        psd.layers.push_back(makeGroupEnd());
        psd.layers.push_back(makeLayer(QStringLiteral("b1"), QPoint(5, 5), pattern8(6, 6, 5)));
        pf::PsdLayer hid = makeLayer(QStringLiteral("guide"), QPoint(5, 5), pattern8(6, 6, 6));
        hid.visible = false;
        psd.layers.push_back(hid);
        psd.layers.push_back(makeLayer(QStringLiteral("b2"), QPoint(6, 6), pattern8(6, 6, 7)));
        psd.layers.push_back(makeGroup(QStringLiteral("B")));

        Document doc;
        QCOMPARE(doc.scene().frameCount, 48);
        io::PsdImportOptions o;
        o.mode = io::PsdImportMode::AnimationCels;
        io::PsdImportReport rep;
        QString err;
        QVERIFY2(io::importPsdDocument(&doc, psd, QStringLiteral("cels"), o, &rep, &err), qPrintable(err));
        Scene &scene = doc.scene();
        Layer *b = scene.root->children[0].get();
        Layer *a = scene.root->children[1].get();
        QCOMPARE(a->name, QStringLiteral("A"));
        QCOMPARE(a->type, LayerType::Drawing);
        QCOMPARE(int(a->drawings.size()), 3);
        QCOMPARE(a->drawingNameAt(0), QStringLiteral("1"));
        QCOMPARE(a->drawingNameAt(1), QStringLiteral("2"));
        QCOMPARE(a->drawingNameAt(2), QStringLiteral("3"));
        QCOMPARE(a->drawingNameAt(3), QString());
        QCOMPARE(a->findDrawing(QStringLiteral("2"))->layer(ArtLayer::Colour).bitmap.origin,
            QPointF(1 - 32, 1 - 32));
        QCOMPARE(b->name, QStringLiteral("B"));
        QCOMPARE(int(b->drawings.size()), 2); // hidden guide skipped
        QCOMPARE(b->drawingNameAt(1), QStringLiteral("2"));
        QCOMPARE(scene.root->children[2]->name, QStringLiteral("paper"));
        QCOMPARE(scene.root->children[2]->drawingNameAt(0), QStringLiteral("1"));

        // Longer cel than the scene: the scene is extended.
        pf::PsdDocument many;
        many.width = 16;
        many.height = 16;
        many.layers.push_back(makeGroupEnd());
        for (int i = 0; i < 60; ++i)
            many.layers.push_back(makeLayer(QStringLiteral("l%1").arg(i), QPoint(0, 0), pattern8(4, 4, i)));
        many.layers.push_back(makeGroup(QStringLiteral("C")));
        Document doc2;
        QVERIFY(io::importPsdDocument(&doc2, many, QStringLiteral("m"), o, nullptr, &err));
        QCOMPARE(doc2.scene().frameCount, 60);
        QCOMPARE(doc2.scene().root->children[0]->drawingNameAt(59), QStringLiteral("60"));
        doc2.undoStack()->undo();
        QCOMPARE(doc2.scene().frameCount, 48);
    }

    void psdImportFlatten()
    {
        pf::PsdDocument psd;
        psd.width = 20;
        psd.height = 20;
        psd.layers.push_back(makeLayer(QStringLiteral("red"), QPoint(0, 0), pattern8(20, 20, 1)));
        QImage blue(10, 10, QImage::Format_RGBA64);
        blue.fill(QColor(0, 0, 255));
        psd.layers.push_back(makeLayer(QStringLiteral("blue"), QPoint(5, 5), blue));
        Document doc;
        io::PsdImportOptions o;
        o.mode = io::PsdImportMode::Flatten;
        QString err;
        QVERIFY2(io::importPsdDocument(&doc, psd, QStringLiteral("flat"), o, nullptr, &err), qPrintable(err));
        Layer *l = doc.scene().root->children[0].get();
        QCOMPARE(l->name, QStringLiteral("flat"));
        const BitmapCanvas &bm = l->drawingAt(0)->layer(ArtLayer::Colour).bitmap;
        QCOMPARE(bm.image.size(), QSize(20, 20));
        QCOMPARE(bm.image.pixelColor(10, 10), QColor(0, 0, 255));
    }

    // ---- OpenToonz ---------------------------------------------------------------------------
    void openToonzImport()
    {
        QTemporaryDir dir;
        QDir root(dir.path());
        QVERIFY(root.mkpath(QStringLiteral("scenes")));
        QVERIFY(root.mkpath(QStringLiteral("drawings")));
        for (int i = 1; i <= 2; ++i) {
            QImage img(32, 16, QImage::Format_ARGB32);
            img.fill(i == 1 ? QColor(255, 0, 0) : QColor(0, 255, 0));
            QVERIFY(img.save(root.filePath(QStringLiteral("drawings/A.%1.png").arg(i, 4, 10, QLatin1Char('0')))));
        }
        const QByteArray xml = R"(<?xml version='1.0' encoding='UTF-8'?>
<tnz framecount="4" version="71.1">
  <generator>OpenToonz 1.4.0</generator>
  <properties>
    <cameras><camera><cameraSize>16 9</cameraSize><cameraRes>640 360</cameraRes></camera></cameras>
    <outputs><output name="main"><range>0 -1</range><step>1</step><fps>12</fps></output>
    <output name="preview"><range>0 -1</range><fps>30</fps></output></outputs>
  </properties>
  <levelSet>
    <levels>
      <level id='1' name='A'><info dpix="120" dpiy="120"/><path>"+drawings/A..png"</path></level>
      <level id='2' name='B'><info type="s"/><path>"+drawings/B.pli"</path></level>
    </levels>
  </levelSet>
  <xsheet>
    <columns>
      <levelColumn><status>0</status><cells>
        <cell>0 2 <level id='1'/> 1 1</cell>
        <cell>2 2 <level id='1'/> 2 0</cell>
      </cells></levelColumn>
      <levelColumn><status>0</status><cells>
        <cell>0 4 <level id='2'/> 1 1</cell>
      </cells></levelColumn>
      <soundColumn><status>0</status></soundColumn>
    </columns>
  </xsheet>
</tnz>)";
        const QString tnz = root.filePath(QStringLiteral("scenes/test.tnz"));
        QFile f(tnz);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(xml);
        f.close();

        io::OtzScene parsed;
        QString err;
        QVERIFY2(io::parseTnz(xml, &parsed, &err), qPrintable(err));
        QCOMPARE(parsed.width, 640);
        QCOMPARE(parsed.height, 360);
        QCOMPARE(parsed.fps, 12.0);
        QCOMPARE(parsed.frameCount, 4);
        QCOMPARE(parsed.levels.size(), 2);
        QCOMPARE(parsed.levels.value(QStringLiteral("1")).path, QStringLiteral("+drawings/A..png"));
        QCOMPARE(parsed.columns.size(), 2);
        QCOMPARE(parsed.columns[0].runs.size(), 2);
        QCOMPARE(parsed.columns[0].runs[1].inc, 0);
        QVERIFY(!parsed.warnings.isEmpty()); // sound column

        const QMap<int, QString> files = io::findLevelFiles(QStringLiteral("+drawings/A..png"), tnz);
        QCOMPARE(files.size(), 2);
        QVERIFY(files.contains(2));

        Document doc;
        io::OtzImportReport rep;
        QVERIFY2(io::importOpenToonzScene(&doc, tnz, &rep, &err), qPrintable(err));
        Scene &scene = doc.scene();
        QCOMPARE(scene.width, 640);
        QCOMPARE(scene.height, 360);
        QCOMPARE(scene.fps, 12.0);
        QCOMPARE(scene.frameCount, 4);
        QCOMPARE(int(scene.root->children.size()), 3); // B, A + the default layer
        Layer *b = scene.root->children[0].get();
        Layer *a = scene.root->children[1].get();
        QCOMPARE(b->name, QStringLiteral("B"));
        QCOMPARE(a->name, QStringLiteral("A"));
        QCOMPARE(a->drawingNameAt(0), QStringLiteral("1"));
        QCOMPARE(a->drawingNameAt(1), QStringLiteral("2"));
        QCOMPARE(a->drawingNameAt(2), QStringLiteral("2"));
        QCOMPARE(a->drawingNameAt(3), QStringLiteral("2"));
        const BitmapCanvas &bm = a->findDrawing(QStringLiteral("1"))->layer(ArtLayer::Colour).bitmap;
        QCOMPARE(bm.image.size(), QSize(32, 16));
        QCOMPARE(bm.image.pixelColor(3, 3), QColor(255, 0, 0));
        QCOMPARE(a->findDrawing(QStringLiteral("2"))->layer(ArtLayer::Colour).bitmap.image.pixelColor(3, 3),
            QColor(0, 255, 0));
        // B is a PLI level: placeholders with the right names.
        QCOMPARE(int(b->drawings.size()), 4);
        QVERIFY(b->findDrawing(QStringLiteral("3"))->isEmpty());
        QCOMPARE(b->drawingNameAt(3), QStringLiteral("4"));
        QCOMPARE(rep.loaded, 2);
        QCOMPARE(rep.placeholders.size(), 1);
        QVERIFY(rep.placeholders[0].contains(QStringLiteral("B.pli")));

        doc.undoStack()->undo();
        QCOMPARE(int(doc.scene().root->children.size()), 1);
        QCOMPARE(doc.scene().width, 1920);
    }

    void openToonzRejectsOtherXml()
    {
        io::OtzScene s;
        QString err;
        QVERIFY(!io::parseTnz("<html></html>", &s, &err));
        QVERIFY(!io::parseTnz("<tnz><broken>", &s, &err));
    }

    // ---- OpenEXR -----------------------------------------------------------------------------
    void halfFloat()
    {
        for (float v : { 0.0f, 1.0f, 0.5f, 0.25f, 2.0f, 0.333333f, 65504.0f, 1e-6f }) {
            const float back = io::halfToFloat(io::floatToHalf(v));
            QVERIFY2(qAbs(back - v) <= qAbs(v) * 0.001f + 1e-7f, qPrintable(QString::number(v)));
        }
        QCOMPARE(io::floatToHalf(1.0f), quint16(0x3c00));
        QCOMPARE(io::floatToHalf(-2.0f), quint16(0xc000));
        QCOMPARE(io::floatToHalf(1e9f), quint16(0x7c00)); // Infinity
    }

    void exrHeaderAndSize()
    {
        QImage img = pattern16(7, 5, 1);
        io::ExrOptions o;
        o.compression = io::ExrCompression::None;
        o.linear = false;
        const QByteArray bytes = io::encodeExr(img, o);
        QVERIFY(bytes.startsWith(QByteArray("\x76\x2f\x31\x01", 4)));
        QCOMPARE(quint8(bytes[4]), quint8(2)); // version 2
        QCOMPARE(quint8(bytes[5]), quint8(0)); // flags: plain scanline file
        for (const char *attr : { "channels", "compression", "dataWindow", "displayWindow",
                 "lineOrder", "pixelAspectRatio", "screenWindowCenter", "screenWindowWidth" })
            QVERIFY2(bytes.contains(QByteArray(attr) + '\0'), attr);
        QVERIFY(bytes.contains(QByteArray("chlist\0", 7)));
        // Uncompressed: 5 blocks of (4 + 4 + 7 * 2 * 4) bytes after header and offset table.
        const int blockSize = 8 + 7 * 2 * 4;
        const int headerEnd = bytes.indexOf(QByteArray("\0\0", 2), bytes.indexOf("screenWindowWidth"));
        QVERIFY(headerEnd > 0);
        // Total size = header + 5 offsets + 5 blocks. Find the header end exactly: the first block
        // offset stored in the table must equal header + 40.
        auto rd64 = [&](int p) {
            quint64 v = 0;
            for (int i = 7; i >= 0; --i)
                v = (v << 8) | quint8(bytes[p + i]);
            return v;
        };
        // Table starts right after the single 0 byte that ends the header.
        int tablePos = -1;
        for (int p = bytes.indexOf("screenWindowWidth"); p < bytes.size(); ++p)
            if (bytes[p] == 0 && p + 1 < bytes.size() && rd64(p + 1) == quint64(p + 1 + 5 * 8)) {
                tablePos = p + 1;
                break;
            }
        QVERIFY(tablePos > 0);
        QCOMPARE(qint64(bytes.size()), qint64(tablePos + 5 * 8 + 5 * blockSize));
        for (int i = 0; i < 5; ++i)
            QCOMPARE(rd64(tablePos + i * 8), quint64(tablePos + 5 * 8 + i * blockSize));

        io::ExrImage dec;
        QString err;
        QVERIFY2(io::decodeExr(bytes, &dec, &err), qPrintable(err));
        QCOMPARE(dec.width, 7);
        QCOMPARE(dec.height, 5);
        // Values: premultiplied straight (no linear conversion).
        const quint16 *px = reinterpret_cast<const quint16 *>(img.constScanLine(2)) + 3 * 4;
        const float a = px[3] / 65535.0f;
        const size_t idx = (size_t(2) * 7 + 3) * 4;
        QVERIFY(qAbs(dec.rgba[idx + 3] - a) < 0.001f);
        QVERIFY(qAbs(dec.rgba[idx + 0] - px[0] / 65535.0f * a) < 0.001f);
        QVERIFY(qAbs(dec.rgba[idx + 2] - px[2] / 65535.0f * a) < 0.001f);
    }

    void exrZipRoundTrip()
    {
        // 40 lines = 3 ZIP blocks; a smooth image compresses.
        QImage img(64, 40, QImage::Format_RGBA64);
        for (int y = 0; y < 40; ++y) {
            quint16 *line = reinterpret_cast<quint16 *>(img.scanLine(y));
            for (int x = 0; x < 64; ++x) {
                line[x * 4 + 0] = quint16(x * 1000);
                line[x * 4 + 1] = quint16(y * 1500);
                line[x * 4 + 2] = 20000;
                line[x * 4 + 3] = 65535;
            }
        }
        io::ExrOptions raw;
        raw.compression = io::ExrCompression::None;
        io::ExrOptions zip;
        zip.compression = io::ExrCompression::Zip;
        const QByteArray a = io::encodeExr(img, raw);
        const QByteArray b = io::encodeExr(img, zip);
        QVERIFY(b.size() < a.size());
        io::ExrImage da, db;
        QString err;
        QVERIFY2(io::decodeExr(a, &da, &err), qPrintable(err));
        QVERIFY2(io::decodeExr(b, &db, &err), qPrintable(err));
        QCOMPARE(db.compression, 3);
        QVERIFY(da.rgba == db.rgba);
        // sRGB 0.5 grey -> ~0.214 linear
        QImage grey(2, 2, QImage::Format_RGBA64);
        grey.fill(QColor(128, 128, 128));
        io::ExrImage dg;
        QVERIFY(io::decodeExr(io::encodeExr(grey), &dg));
        QVERIFY(qAbs(dg.rgba[0] - 0.2158f) < 0.01f);
        QCOMPARE(dg.rgba[3], 1.0f);
    }

    // ---- 16-bit PNG / TIFF -----------------------------------------------------------------
    void tiffLzwRoundTrip()
    {
        QByteArray data;
        QRandomGenerator rng{5u};
        for (int i = 0; i < 300000; ++i)
            data.append(char((i / 40) % 3 == 0 ? rng.bounded(256) : (i / 7) & 0xff));
        const QByteArray packed = io::tiffLzwEncode(data);
        QVERIFY(packed.size() < data.size());
        QCOMPARE(io::tiffLzwDecode(packed, int(data.size())), data);
        QCOMPARE(io::tiffLzwDecode(io::tiffLzwEncode(QByteArray("abababababababab")), 16),
            QByteArray("abababababababab"));
    }

    void tiffHeader()
    {
        const QImage img = pattern16(50, 30, 2);
        for (bool lzw : { false, true }) {
            const QByteArray t = io::encodeTiff16(img, true, lzw);
            QVERIFY(t.startsWith(QByteArray("II*\0", 4)));
            auto u16 = [&](int p) { return quint16(quint8(t[p]) | (quint8(t[p + 1]) << 8)); };
            auto u32 = [&](int p) { return quint32(u16(p)) | (quint32(u16(p + 2)) << 16); };
            const int ifd = int(u32(4));
            QVERIFY(ifd > 8 && ifd < t.size());
            const int n = u16(ifd);
            QMap<int, quint32> tags;
            for (int i = 0; i < n; ++i) {
                const int e = ifd + 2 + i * 12;
                tags[u16(e)] = u16(e + 2) == 3 && u32(e + 4) == 1 ? u16(e + 8) : u32(e + 8);
            }
            QCOMPARE(tags[256], 50u);
            QCOMPARE(tags[257], 30u);
            QCOMPARE(tags[277], 4u);
            QCOMPARE(tags[259], lzw ? 5u : 1u);
            QCOMPARE(tags[338], 2u);
            const int bitsOffset = int(tags[258]);
            QCOMPARE(int(u16(bitsOffset)), 16);
        }
        // Uncompressed pixel data round trips: single strip for this size.
        const QByteArray t = io::encodeTiff16(img, true, false);
        QVERIFY(t.size() >= 50 * 30 * 8);
    }

    void exportSequences16()
    {
        Document doc;
        Scene &scene = doc.scene();
        scene.width = 48;
        scene.height = 32;
        scene.root->children.clear();
        scene.setFrameCount(3);
        addBitmapLayer(scene, QStringLiteral("BG"), solidBitmap(48, 32, QColor(10, 120, 200)),
            QPointF(-24, -16));

        QTemporaryDir dir;
        struct Case {
            io::ExportFormat fmt;
            const char *ext;
        };
        for (const Case &c : { Case { io::ExportFormat::PngSequence16, "png" },
                 Case { io::ExportFormat::TiffSequence16, "tif" },
                 Case { io::ExportFormat::ExrSequence, "exr" },
                 Case { io::ExportFormat::PsdSequence, "psd" } }) {
            io::ExportSettings s;
            s.format = c.fmt;
            s.from = 0;
            s.to = 2;
            s.path = dir.filePath(QStringLiteral("out_%1.%1").arg(QLatin1String(c.ext)));
            QString err;
            bool cancelled = false;
            QVERIFY2(io::exportScene(scene, s, {}, &err, &cancelled), qPrintable(err));
            for (int f = 0; f < 3; ++f) {
                const QString file = io::sequenceFileName(s.path, f, QLatin1String(c.ext));
                QVERIFY2(QFileInfo::exists(file), qPrintable(file));
            }
        }
        // 16-bit PNG: IHDR bit depth is 16
        QFile png(io::sequenceFileName(dir.filePath(QStringLiteral("out_png.png")), 0, QStringLiteral("png")));
        QVERIFY(png.open(QIODevice::ReadOnly));
        const QByteArray head = png.read(32);
        QCOMPARE(quint8(head[24]), quint8(16));
        QImageReader r(png.fileName());
        const QImage back = r.read();
        QVERIFY(!back.isNull());
        QCOMPARE(back.size(), QSize(48, 32));
        QCOMPARE(back.convertToFormat(QImage::Format_ARGB32).pixelColor(5, 5), QColor(10, 120, 200));
        // With transparency the alpha channel is kept (colour type 6)
        io::ExportSettings st;
        st.format = io::ExportFormat::PngSequence16;
        st.transparent = true;
        st.path = dir.filePath(QStringLiteral("t.png"));
        QString err2;
        QVERIFY(io::exportScene(scene, st, {}, &err2));
        QFile pngT(io::sequenceFileName(st.path, 0, QStringLiteral("png")));
        QVERIFY(pngT.open(QIODevice::ReadOnly));
        QCOMPARE(quint8(pngT.read(32)[25]), quint8(6));
        // EXR decodes to the camera size
        QFile exr(io::sequenceFileName(dir.filePath(QStringLiteral("out_exr.exr")), 1, QStringLiteral("exr")));
        QVERIFY(exr.open(QIODevice::ReadOnly));
        io::ExrImage ex;
        QVERIFY(io::decodeExr(exr.readAll(), &ex));
        QCOMPARE(ex.width, 48);
        QCOMPARE(ex.height, 32);
        QVERIFY(io::exportFormatIsSequence(io::ExportFormat::ExrSequence));
        QVERIFY(!io::exportFormatName(io::ExportFormat::PsdSequence).isEmpty());
        QCOMPARE(io::exportFormatExtension(io::ExportFormat::TiffSequence16), QStringLiteral("tif"));
    }

    void renderFrame16MatchesDepth()
    {
        Document doc;
        Scene &scene = doc.scene();
        scene.width = 16;
        scene.height = 16;
        const QImage img = io::renderFrame16(scene, 0, 1.0, false);
        QCOMPARE(img.format(), QImage::Format_RGBA64);
        QCOMPARE(img.size(), QSize(16, 16));
        const QImage t = io::renderFrame16(scene, 0, 2.0, true);
        QCOMPARE(t.size(), QSize(32, 32));
    }

    // ---- ZIP and packages --------------------------------------------------------------------
    void zipRoundTrip()
    {
        QCOMPARE(io::crc32Of(QByteArray("123456789")), 0xCBF43926u);
        QBuffer buf;
        buf.open(QIODevice::WriteOnly);
        io::ZipWriter w(&buf);
        QVERIFY(w.add(QStringLiteral("a.txt"), QByteArray("hello")));
        QVERIFY(w.add(QStringLiteral("assets/日本.bin"), QByteArray(100000, 'z')));
        QVERIFY(w.add(QStringLiteral("empty"), QByteArray()));
        QVERIFY(w.finish());
        buf.close();

        buf.open(QIODevice::ReadOnly);
        io::ZipReader r;
        QString err;
        QVERIFY2(r.open(&buf, &err), qPrintable(err));
        QCOMPARE(r.names().size(), 3);
        QByteArray out;
        QVERIFY(r.read(QStringLiteral("a.txt"), &out));
        QCOMPARE(out, QByteArray("hello"));
        QVERIFY(r.read(QStringLiteral("assets/日本.bin"), &out));
        QCOMPARE(out, QByteArray(100000, 'z'));
        QVERIFY(r.read(QStringLiteral("empty"), &out));
        QVERIFY(out.isEmpty());
        QVERIFY(!r.read(QStringLiteral("missing"), &out, &err));

        // A flipped byte is caught by the CRC.
        QByteArray bytes = buf.data();
        bytes[40] = char(bytes[40] ^ 0x55);
        QBuffer bad;
        bad.setData(bytes);
        bad.open(QIODevice::ReadOnly);
        io::ZipReader rb;
        QVERIFY(rb.open(&bad));
        bool anyFailed = false;
        for (const QString &n : rb.names())
            if (!rb.read(n, &out))
                anyFailed = true;
        QVERIFY(anyFailed);

        QBuffer notZip;
        notZip.setData(QByteArray(100, 'x'));
        notZip.open(QIODevice::ReadOnly);
        io::ZipReader rn;
        QVERIFY(!rn.open(&notZip, &err));
    }

    void packageRoundTrip()
    {
        auto scene = Scene::createDefault();
        scene->name = QStringLiteral("Cut 68");
        scene->width = 320;
        scene->height = 180;
        scene->fps = 24;
        scene->setFrameCount(12);
        scene->cut.title = QStringLiteral("Test Show");
        scene->cut.cut = QStringLiteral("068");
        scene->cut.artist = QStringLiteral("Yuki");
        scene->cut.memo = QStringLiteral("watch the hair");
        DialogueEntry dlg;
        dlg.uid = newUid();
        dlg.start = 2;
        dlg.end = 6;
        dlg.speaker = QStringLiteral("A");
        dlg.text = QStringLiteral("konnichiwa");
        scene->timesheet.dialogue.push_back(dlg);
        scene->timesheet.cameraNotes[4] = QStringLiteral("T.U.");
        scene->timesheet.memos[1] = QStringLiteral("hold");

        scene->root->children.clear();
        auto layer = std::make_unique<Layer>(LayerType::Drawing, QStringLiteral("A"));
        layer->artMode[int(ArtLayer::Colour)] = ArtMode::Bitmap;
        layer->artMode[int(ArtLayer::Line)] = ArtMode::Vector;
        layer->cellNotes[3] = QStringLiteral("open");
        for (int i = 1; i <= 3; ++i) {
            Drawing d;
            d.name = QString::number(i);
            VectorStroke s;
            s.uid = newUid();
            s.color = scene->palettes.palettes.front().swatches.value(0).id;
            s.width = 3.5f;
            for (int k = 0; k < 6; ++k) {
                StrokePoint p;
                p.pos = QPointF(k * 10 + i, k * k);
                p.pressure = 0.2f + 0.1f * k;
                s.points.push_back(p);
            }
            d.layer(ArtLayer::Line).strokes.push_back(s);
            FillRegion fr;
            fr.uid = newUid();
            fr.color = s.color;
            fr.path.addEllipse(QPointF(5 * i, 5), 20, 10);
            d.layer(ArtLayer::Colour).fills.push_back(fr);
            QImage img = solidBitmap(16 + i, 8, QColor(20 * i, 50, 90, 200));
            // Two drawings share identical bitmaps (deduplicated in the package).
            if (i == 3)
                img = solidBitmap(17, 8, QColor(20, 50, 90, 200));
            d.layer(ArtLayer::Colour).bitmap.image = img;
            d.layer(ArtLayer::Colour).bitmap.origin = QPointF(-8, -4);
            layer->drawings[d.name] = d;
        }
        layer->resizeExposure(12);
        for (int f = 0; f < 12; ++f)
            layer->exposure[f] = QString::number(f / 4 + 1);
        scene->root->addChild(std::move(layer), 0);

        QString err;
        const QByteArray bytes = io::packageToBytes(*scene, &err);
        QVERIFY2(!bytes.isEmpty(), qPrintable(err));

        // Layout: manifest, project JSON without base64 bitmaps, PNG assets.
        QBuffer buf;
        buf.setData(bytes);
        buf.open(QIODevice::ReadOnly);
        io::ZipReader zip;
        QVERIFY(zip.open(&buf, &err));
        QVERIFY(zip.contains(QStringLiteral("manifest.json")));
        QVERIFY(zip.contains(QStringLiteral("project.json")));
        int assets = 0;
        for (const QString &n : zip.names())
            if (n.startsWith(QStringLiteral("assets/")) && n.endsWith(QStringLiteral(".png")))
                ++assets;
        QCOMPARE(assets, 2); // three bitmaps, two of them identical (deduplicated)
        QByteArray project, png;
        QVERIFY(zip.read(QStringLiteral("project.json"), &project));
        QVERIFY(!project.contains("\"png\""));
        QVERIFY(project.contains("\"asset\""));
        QVERIFY(zip.read(QStringLiteral("assets/bitmap_00001.png"), &png));
        QVERIFY(png.startsWith(QByteArray("\x89PNG", 4)));

        io::PackageInfo info;
        auto back = io::packageFromBytes(bytes, &err, &info);
        QVERIFY2(back != nullptr, qPrintable(err));
        QCOMPARE(info.cut.cut, QStringLiteral("068"));
        QCOMPARE(info.width, 320);
        QCOMPARE(info.frameCount, 12);
        QCOMPARE(info.assetCount, 2);
        QVERIFY(info.created.isValid());
        QVERIFY(!info.appVersion.isEmpty());

        // Every drawing, palette, timesheet and cut value is identical.
        QCOMPARE(io::sceneToJson(*back), io::sceneToJson(*scene));
        QCOMPARE(back->cut.artist, QStringLiteral("Yuki"));
        QCOMPARE(back->timesheet.dialogue.size(), 1);
        QCOMPARE(back->timesheet.cameraNotes.value(4), QStringLiteral("T.U."));
        Layer *l = back->root->children[0].get();
        QCOMPARE(int(l->drawings.size()), 3);
        const Drawing &d2 = l->drawings.at(QStringLiteral("2"));
        QCOMPARE(d2.layer(ArtLayer::Line).strokes.size(), 1);
        QCOMPARE(d2.layer(ArtLayer::Line).strokes[0].points.size(), 6);
        QCOMPARE(d2.layer(ArtLayer::Colour).fills.size(), 1);
        QCOMPARE(d2.layer(ArtLayer::Colour).bitmap.image.size(), QSize(18, 8));
        QVERIFY(d2.layer(ArtLayer::Colour).bitmap.image
            == scene->root->children[0]->drawings.at(QStringLiteral("2")).layer(ArtLayer::Colour).bitmap.image);
        QCOMPARE(l->drawingNameAt(9), QStringLiteral("3"));
    }

    // Writes sample files for manual validation with other tools (WP_DUMP_DIR=/path).
    void dumpSamples()
    {
        const QString dir = qEnvironmentVariable("WP_DUMP_DIR");
        if (dir.isEmpty())
            QSKIP("WP_DUMP_DIR not set");
        for (int depth : { 8, 16 }) {
            pf::PsdDocument doc;
            doc.width = 40;
            doc.height = 30;
            doc.depth = depth;
            doc.layers.push_back(makeLayer(QStringLiteral("bg"), QPoint(0, 0), pattern8(40, 30, 1)));
            doc.layers.push_back(makeGroupEnd());
            doc.layers.push_back(makeLayer(QStringLiteral("in1"), QPoint(4, 4), pattern8(12, 9, 2), 200));
            doc.layers.push_back(makeLayer(QStringLiteral("in2"), QPoint(10, 8), pattern8(12, 9, 3)));
            doc.layers.push_back(makeGroup(QStringLiteral("Grp")));
            doc.merged = pattern8(40, 30, 4);
            for (bool large : { false, true }) {
                doc.large = large;
                QVERIFY(pf::writePsdFile(doc,
                    QStringLiteral("%1/s%2.%3").arg(dir).arg(depth).arg(large ? "psb" : "psd")));
            }
        }
        const QImage img = pattern16(300, 200, 7);
        QVERIFY(io::writeTiff16(img, dir + QStringLiteral("/raw.tif"), true, false));
        QVERIFY(io::writeTiff16(img, dir + QStringLiteral("/lzw.tif"), true, true));
        QVERIFY(io::writeTiff16(img, dir + QStringLiteral("/lzw_rgb.tif"), false, true));
        io::ExrOptions o;
        QVERIFY(io::writeExr(img, dir + QStringLiteral("/zip.exr"), o));
        o.compression = io::ExrCompression::None;
        QVERIFY(io::writeExr(img, dir + QStringLiteral("/raw.exr"), o));
        QVERIFY(pattern16(300, 200, 7).convertToFormat(QImage::Format_RGBA64).save(dir + QStringLiteral("/p16.png")));
    }

    void packageFileAndDocument()
    {
        QTemporaryDir dir;
        Document doc;
        doc.scene().name = QStringLiteral("pkg");
        const QString path = dir.filePath(QStringLiteral("p.wpkg"));
        QString err;
        QVERIFY2(io::savePackage(doc.scene(), path, &err), qPrintable(err));
        io::PackageInfo info;
        QVERIFY2(io::readPackageInfo(path, &info, &err), qPrintable(err));
        QCOMPARE(info.sceneName, QStringLiteral("pkg"));

        auto scene = io::loadPackage(path, &err);
        QVERIFY2(scene != nullptr, qPrintable(err));
        Document other;
        other.resetScene(std::move(scene));
        QCOMPARE(other.scene().name, QStringLiteral("pkg"));
        QVERIFY(other.filePath().isEmpty());
        QVERIFY(!other.undoStack()->canUndo());

        // A plain .wpro file and garbage are rejected cleanly.
        QVERIFY(io::loadPackage(dir.filePath(QStringLiteral("nope.wpkg")), &err) == nullptr);
        QFile junk(dir.filePath(QStringLiteral("junk.wpkg")));
        QVERIFY(junk.open(QIODevice::WriteOnly));
        junk.write(QByteArray(500, 'q'));
        junk.close();
        QVERIFY(io::loadPackage(junk.fileName(), &err) == nullptr);
        QVERIFY(!err.isEmpty());
    }
};

QTEST_MAIN(TestStudioFiles)
#include "tst_studio_files.moc"
