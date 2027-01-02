#include "core/Document.h"
#include "io/oca/OcaExport.h"
#include "io/oca/OcaImport.h"
#include "render/Renderer.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>
using namespace wp;
class OcaTest : public QObject {
    Q_OBJECT
private slots:
    void package()
    {
        QTemporaryDir tmp;
        QString path = tmp.filePath("Shot.oca");
        Document doc;
        auto &s = doc.scene();
        s.width = 80;
        s.height = 40;
        s.fps = 23.976;
        s.setFrameCount(5);
        auto *l = s.drawingLayers().first();
        auto name = doc.createDrawing(l->uid, 0);
        doc.setExposure(l->uid, { name, name, "", name, name }, "test");
        l->name = "Ink / 筆";
        l->visible = false;
        auto &b = l->drawingAt(0)->art[0].bitmap;
        b.setImage(QImage(4, 4, QImage::Format_ARGB32_Premultiplied));
        b.edit().fill(Qt::red);
        l->transform.channels[0].setKey(3, 0);
        l->transform.channels[0].setKey(4, 10);
        QVERIFY(!io::exportOca(s, path, [](int n, int) { return n < 3; }).isEmpty());
        QVERIFY(!QFileInfo::exists(path));
        auto err = io::exportOca(s, path);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        QVERIFY(!io::exportOca(s, path).isEmpty());
        QFile file(path + "/Shot.oca");
        QVERIFY(file.open(QIODevice::ReadOnly));
        auto root = QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(root["endTime"].toInt(), 5);
        QCOMPARE(root["frameRate"].toDouble(), s.fps);
        auto layer = root["layers"].toArray().first().toObject();
        QCOMPARE(layer["name"].toString(), l->name);
        QVERIFY(!layer["visible"].toBool(true));
        auto frames = layer["frames"].toArray();
        QCOMPARE(frames.size(), 4);
        QCOMPARE(frames.at(0)["duration"].toInt(), 2);
        QCOMPARE(frames.at(1)["name"].toString(), "_blank");
        QCOMPARE(frames.at(1)["fileName"].toString(), "");
        auto last = frames.last().toObject();
        QCOMPARE(last["frameNumber"].toInt(), 4);
        QImage img(path + "/" + last["fileName"].toString());
        QCOMPARE(img.pixelColor(51, 21), QColor(Qt::red));
        QCOMPARE(img.pixelColor(41, 21).alpha(), 0);
        if (qEnvironmentVariableIsSet("WP_DUMP_DIR"))
            QVERIFY(io::exportOca(s, qEnvironmentVariable("WP_DUMP_DIR") + "/Shot.oca").isEmpty());
        // Re-import the exported package through the independent import command.
        io::OcaImport imported;
        err = io::readOca(file.fileName(), imported);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        QCOMPARE(imported.duration, 5);
        QVERIFY(!imported.layers.empty());
        auto *ink = imported.layers.front().get();
        QCOMPARE(ink->name, l->name);
        QVERIFY(!ink->visible);
        QCOMPARE(ink->drawingAt(0), ink->drawingAt(1));
        QVERIFY(!ink->drawingAt(2));
        ink->visible = true;
        Document restored;
        QVERIFY(io::applyOca(restored, std::move(imported), false));
        QCOMPARE(restored.scene().frameCount, 5);
        const auto result = Renderer::renderFrame(restored.scene(), 4, 1., true);
        QCOMPARE(result.pixelColor(51, 21), QColor(Qt::red));
        QCOMPARE(result.pixelColor(41, 21).alpha(), 0);
        restored.undoStack()->undo();
        QCOMPARE(restored.scene().frameCount, 48);
        s.width = 0;
        QVERIFY(!io::exportOca(s, tmp.filePath("invalid")).isEmpty());
    }
    void clippingAndBlend()
    {
        QTemporaryDir tmp;
        Document doc;
        auto &s = doc.scene();
        s.width = 16;
        s.height = 16;
        s.setFrameCount(1);
        auto *base = s.drawingLayers().first();
        auto shade = std::make_unique<Layer>(LayerType::Drawing, QStringLiteral("Shade"));
        shade->clipToBelow = true;
        shade->blend = BlendMode::LinearBurn;
        auto *parent = base->parent;
        parent->addChild(std::move(shade), base->indexInParent());
        auto glow = std::make_unique<Layer>(LayerType::Drawing, QStringLiteral("Glow"));
        glow->blend = BlendMode::GlowDodge;
        parent->addChild(std::move(glow), 0);
        const QString path = tmp.filePath("Clip.oca");
        QStringList warnings;
        QVERIFY(io::exportOca(s, path, {}, &warnings).isEmpty());
        QFile file(path + "/Clip.oca");
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto layers = QJsonDocument::fromJson(file.readAll()).object()["layers"].toArray();
        QCOMPARE(layers.size(), 3);
        QVERIFY(!layers[0].toObject()["inheritAlpha"].toBool());
        QVERIFY(layers[1].toObject()["inheritAlpha"].toBool());
        QCOMPARE(layers[1].toObject()["blendingMode"].toString(), "linear_burn");
        QCOMPARE(warnings.size(), 1);
        QVERIFY(warnings.first().contains("Glow"));
#ifdef Q_OS_UNIX
        QVERIFY(QDir(tmp.path()).mkdir("usual"));
        QCOMPARE(QFileInfo(path).permissions(), QFileInfo(tmp.filePath("usual")).permissions());
#endif
    }
};
QTEST_MAIN(OcaTest)
#include "tst_oca_export.moc"
