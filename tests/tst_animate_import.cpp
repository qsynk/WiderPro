#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "io/animate/AnimateImport.h"
#include "io/package/ZipFile.h"
#include "render/Renderer.h"

#include <QBuffer>
#include <QTemporaryDir>
#include <QTest>

using namespace wp;
using namespace wp::io;
namespace {
const QByteArray xml
    = "<DOMDocument xmlns=\"http://ns.adobe.com/xfl/2008/\" width=\"64\" height=\"48\" "
      "frameRate=\"12\" backgroundColor=\"#112233\">"
      "<media><DOMBitmapItem name=\"A\" href=\"folder/a%20b.png\"/></media>"
      "<timelines><DOMTimeline name=\"Shot\"><layers>"
      "<DOMLayer name=\"前\"><frames><DOMFrame index=\"0\" "
      "duration=\"2\"><Actionscript><script><![CDATA[throw new "
      "Error(\"never\");]]></script></Actionscript>"
      "<elements><DOMBitmapInstance libraryItemName=\"A\"><matrix><Matrix a=\"0\" b=\"2\" c=\"-1\" "
      "d=\"0\" tx=\"20\" ty=\"10\"/></matrix>"
      "<color><Color alphaMultiplier=\"0.5\"/></color></DOMBitmapInstance></elements></DOMFrame>"
      "<DOMFrame index=\"3\"><elements><DOMBitmapInstance "
      "libraryItemName=\"A\"/></elements></DOMFrame></frames></DOMLayer>"
      "<DOMLayer name=\"Back\" visible=\"false\" locked=\"true\"><frames><DOMFrame index=\"0\" "
      "duration=\"4\"><elements>"
      "<DOMShape><fills><FillStyle index=\"1\"><SolidColor color=\"#0000ff\"/></FillStyle></fills>"
      "<edges><Edge fillStyle1=\"1\" edges=\"! 0 0| 640 0| 640 640| 0 640| 0 "
      "0\"/></edges></DOMShape>"
      "</elements></DOMFrame></frames></DOMLayer></layers></DOMTimeline></timelines></DOMDocument>";
bool save(const QString &path, const QByteArray &data)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}
QByteArray package(const QByteArray &manifest, const QString &asset = "LIBRARY/folder/a b.png")
{
    QImage image(6, 4, QImage::Format_ARGB32);
    image.fill(Qt::red);
    QBuffer png;
    png.open(QIODevice::WriteOnly);
    image.save(&png, "PNG");
    QBuffer buf;
    buf.open(QIODevice::WriteOnly);
    ZipWriter writer(&buf);
    if (!writer.add("DOMDocument.xml", manifest) || !writer.add(asset, png.data())
        || !writer.finish())
        return { };
    return buf.data();
}
}
class AnimateTest : public QObject {
    Q_OBJECT
private slots:
    void layers()
    {
        QTemporaryDir dir;
        auto path = dir.filePath("作画.fla");
        QVERIFY(save(path, package(xml)));
        AnimateImport r;
        auto err = readAnimate(path, r);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        QCOMPARE(r.layers.size(), 2u);
        QCOMPARE(r.duration, 4);
        QCOMPARE(r.fps, 12.);
        QCOMPARE(r.background, QColor("#112233"));
        QVERIFY(!r.warnings.isEmpty());
        auto &front = *r.layers[0];
        QCOMPARE(front.name, QStringLiteral("前"));
        QCOMPARE(front.exposure, QStringList({ "1", "1", "", "4" }));
        QCOMPARE(front.drawings.size(), 2u);
        QVERIFY(!r.layers[1]->visible && r.layers[1]->locked);
        QCOMPARE(r.layers[1]->drawingAt(0)->layer(ArtLayer::Colour).bitmap.image().pixelColor(5, 5),
            QColor(Qt::blue));
        Document doc;
        const auto before = doc.scene().width;
        QVERIFY(applyAnimate(doc, std::move(r), false));
        QCOMPARE(doc.undoStack()->count(), 1);
        QCOMPARE(doc.scene().drawingLayers().front()->name, QStringLiteral("前"));
        auto frame = [&](int i) { return Renderer::renderFrame(doc.scene(), i, 1, true); };
        auto first = frame(0);
        QCOMPARE(frame(1), first);
        QCOMPARE(first.pixelColor(17, 13).red(), 255);
        QVERIFY(std::abs(first.pixelColor(17, 13).alpha() - 128) <= 1);
        QCOMPARE(qAlpha(first.pixel(21, 13)), 0);
        QCOMPARE(qAlpha(frame(2).pixel(17, 13)), 0);
        QCOMPARE(frame(3).pixelColor(1, 1), QColor(Qt::red));
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().width, before);
        doc.undoStack()->redo();
        QCOMPARE(frame(0), first);
    }
    void nestedBitmapOpacity()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("opacity.fla");
        auto manifest = xml;
        manifest.replace("<elements><DOMBitmapInstance libraryItemName=\"A\"><matrix>",
            "<elements><DOMGroup><color><Color alphaMultiplier=\"0.5\"/></color>"
            "<members><DOMBitmapInstance libraryItemName=\"A\"><matrix>");
        manifest.replace("</DOMBitmapInstance></elements>",
            "</DOMBitmapInstance></members></DOMGroup></elements>");
        QVERIFY(save(path, package(manifest)));
        AnimateImport result;
        const auto error = readAnimate(path, result);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        auto &layer = *result.layers.front();
        const auto &first = layer.drawingAt(0)->layer(ArtLayer::Colour).bitmap.image();
        QCOMPARE(first.pixel(2, 3), qRgba(64, 0, 0, 64));
        // The same asset at full opacity in the next drawing must be untouched.
        const auto &last = layer.drawingAt(3)->layer(ArtLayer::Colour).bitmap.image();
        QCOMPARE(last.pixel(2, 3), qRgb(255, 0, 0));
    }
    void unpacked()
    {
        QTemporaryDir dir;
        auto path = dir.filePath("shot.xfl");
        QVERIFY(save(path, "PROXY-CS5"));
        QVERIFY(dir.path().size());
        QVERIFY(QDir(dir.path()).mkpath("LIBRARY/folder"));
        QImage image(6, 4, QImage::Format_ARGB32);
        image.fill(Qt::red);
        QVERIFY(image.save(dir.filePath("LIBRARY/folder/a b.png")));
        auto manifest = dir.filePath("DOMDocument.xml");
        QVERIFY(save(manifest, xml));
        AnimateImport r;
        QVERIFY(readAnimate(path, r).isEmpty());
        QVERIFY(readAnimate(manifest, r).isEmpty());
        for (auto bad : { "../secret.png", "%2E%2E/secret.png", "file:///other",
                 "https://example.org/x", "C:\\secret.png", "/tmp/x" }) {
            QVERIFY(save(manifest, QByteArray(xml).replace("folder/a%20b.png", bad)));
            QVERIFY(!readAnimate(path, r).isEmpty());
            QVERIFY(r.layers.empty());
        }
        QVERIFY(save(manifest, xml));
        std::atomic_bool cancel { true };
        QVERIFY(!readAnimate(path, r, &cancel).isEmpty());
        QVERIFY(r.layers.empty());
    }
    void losslessBitmap()
    {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkdir("bin"));
        auto file = dir.filePath("document.xfl");
        QVERIFY(save(file,
            QByteArray(xml).replace("href=\"folder/a%20b.png\"", "bitmapDataHRef=\"M 1.dat\"")));
        QByteArray header = QByteArray::fromHex("0305080002000200") + QByteArray(16, 0)
            + QByteArray::fromHex("0101");
        auto compressed = qCompress(QByteArray::fromHex("ff00ff00").repeated(4)).mid(4);
        auto asset = dir.filePath("bin/M 1.dat");
        QByteArray data
            = header + char(compressed.size()) + char(0) + compressed + QByteArray(2, 0);
        QVERIFY(save(asset, data));
        AnimateImport result;
        auto error = readAnimate(file, result);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(result.layers.front()
                     ->drawingAt(3)
                     ->layer(ArtLayer::Colour)
                     .bitmap.image().pixelColor(1, 1),
            QColor(Qt::green));
        QVERIFY(save(asset, data.chopped(4)));
        QVERIFY(!readAnimate(file, result).isEmpty());
    }
    void rejected()
    {
        QTemporaryDir dir;
        auto path = dir.filePath("bad.fla");
        auto valid = package(xml);
        auto broken = valid;
        broken[broken.indexOf("<DOMDocument")] = '!';
        QList<QByteArray> cases { broken, valid.chopped(5), package(xml, "../a.png"),
            package(xml, "DOMDocument.xml"),
            package(QByteArray(xml).replace("index=\"3\"", "index=\"1\"")),
            package(QByteArray(xml).replace("duration=\"4\"", "duration=\"100001\"")),
            package(QByteArray(xml).replace("tx=\"20\"", "tx=\"nan\"")),
            package("<!DOCTYPE a [<!ENTITY b 'oops'>]>" + xml), package(xml.left(200)),
            package(xml, "missing"), QByteArray::fromHex("d0cf11e0a1b11ae1") };
        for (auto &data : cases) {
            QVERIFY(save(path, data));
            AnimateImport result;
            QVERIFY(!readAnimate(path, result).isEmpty());
            QVERIFY(result.layers.empty());
        }
    }
    void selectionMarkersInEdges()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("selected.fla");
        auto manifest = xml;
        manifest.replace("! 0 0| 640 0|", "! 0 0S2| 640 0S4|");
        manifest.replace("visible=\"false\" ", "");
        QVERIFY(save(path, package(manifest)));
        AnimateImport result;
        const auto error = readAnimate(path, result);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(result.layers[1]->drawingAt(0)->layer(ArtLayer::Colour).bitmap.image().pixelColor(
                     5, 5),
            QColor(Qt::blue));
    }
    void manyFullFrameCels()
    {
        // 40 full HD drawings are more pixels than the old fixed cel limit.
        QByteArray frames;
        for (int i = 0; i < 40; ++i)
            frames += "<DOMFrame index=\"" + QByteArray::number(i)
                + "\"><elements><DOMShape><fills><FillStyle index=\"1\"><SolidColor "
                  "color=\"#0000ff\"/></FillStyle></fills><edges><Edge fillStyle1=\"1\" "
                  "edges=\"!0 0|38400 0|38400 21600|0 21600|0 0\"/></edges></DOMShape>"
                  "</elements></DOMFrame>";
        QTemporaryDir dir;
        const auto path = dir.filePath("DOMDocument.xml");
        QVERIFY(save(path,
            "<DOMDocument width=\"1920\" height=\"1080\"><timelines><DOMTimeline><layers>"
            "<DOMLayer><frames>"
                + frames + "</frames></DOMLayer></layers></DOMTimeline></timelines></DOMDocument>"));
        AnimateImport result;
        const auto error = readAnimate(path, result);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(result.layers.front()->drawings.size(), 40u);
    }
    void compressedSymbol()
    {
        // Python zipfile, ZIP_DEFLATED, independent of WiderPro's stored ZIP writer.
        const auto archive = QByteArray::fromBase64(
            "UEsDBBQAAAAIAMx9kl0kaMWJ1AAAAHIBAAAUAAAAc2hvdC9ET01Eb2N1bWVudC54bWxlkNFqwzAMRX9F6APmQs"
            "vog+2nMgis60P3A26iNgbbAUdhyd9XSea2Y0++lsTRvdKH0/"
            "HQ1UOkxPDjG24Nvu8QWvK3lg3u9mh1P8VLF3qrq1SHoSFoM10Nnt/GGFBZrR4D7CMFn0ikgL9/"
            "f1YHN1Fei5+"
            "zhOQiCUHg1yxybX3MEnxqaDS4QWiG7Nh3yeBWBinQ7HIdPS8bq9SzSzVB8Jfs8lQxxa8HOTrOfrT6uLzAAt0j8"
            "CQJF9elr/"
            "7xpPbcpoozkcWsKkFElmzqT2L1cgr1cmR7B1BLAwQUAAAACADMfZJdvH8nccoAAABGAgAAEgAAAHNob3QvTElC"
            "UkFSWS9TLnhtbM1SzQ7CIAx+"
            "FcQHKPPMuPiTmGg8zBeYrihJ2czcwSV7eMs2thivHiShLf3KB19avTkds9ZfKto36I1unEdyJRrNwHk6UN5i/"
            "eyThxAabevc45DZhVC4ssBXKpU0Ggk9ls2AZvf8wQzWEXFixy5rWprqE67PKnLFuqKqFtdgU7m0VvGSYDRMVzg"
            "eWbC4hbe37ISNcBLIRA+lcqGE6lYqWt5dtAPrSAHzD2H+NkRV3/"
            "qS3+gL6qz9A30QGwlzbyG2Gz6GAObhgM+"
            "xeQNQSwECFAMUAAAACADMfZJdJGjFidQAAAByAQAAFAAAAAAAAAAAAAAAgAEAAAAAc2hvdC9ET01Eb2N1bWVud"
            "C54bWxQSwECFAMUAAAACADMfZJdvH8nccoAAABGAgAAEgAAAAAAAAAAAAAAgAEGAQAAc2hvdC9MSUJSQVJZL1M"
            "ueG1sUEsFBgAAAAACAAIAggAAAAACAAAAAA==");
        QTemporaryDir dir;
        auto path = dir.filePath("symbol.fla");
        QVERIFY(save(path, archive));
        AnimateImport result;
        auto error = readAnimate(path, result);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        auto &layer = *result.layers.front();
        QCOMPARE(layer.exposure.size(), 3);
        for (int i = 0; i < 3; ++i) {
            auto &b = layer.drawingAt(i)->layer(ArtLayer::Colour).bitmap;
            QCOMPARE(b.origin, QPointF(-24, -18));
            QCOMPARE(b.image().pixelColor(2, 2), QColor(i == 1 ? Qt::blue : Qt::red));
        }
        auto corrupt = archive;
        corrupt[50] = char(corrupt[50] ^ 1);
        QVERIFY(save(path, corrupt));
        QVERIFY(!readAnimate(path, result).isEmpty());
    }
};
QTEST_MAIN(AnimateTest)
#include "tst_animate_import.moc"
