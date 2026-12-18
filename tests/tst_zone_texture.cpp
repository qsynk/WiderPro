#include "core/Document.h"
#include "io/ProjectIO.h"
#include "panels/effects/EffectPresets.h"
#include "render/Renderer.h"

#include <QTemporaryDir>
#include <QTest>

using namespace wp;

class ZoneTextureTest : public QObject {
    Q_OBJECT
private slots:
    void followsSeparateIslands()
    {
        Document doc;
        doc.setSceneSettings(160, 100, 24, 5, Qt::transparent);
        auto &scene = doc.scene();
        auto *layer = doc.currentLayer();
        auto uid = layer->uid;
        const auto colour = scene.palettes.palettes.first().addSolid("test", QColor(150, 80, 120));
        doc.setCurrentColor(colour);
        QString a = doc.createDrawing(uid, 0), b = doc.createDrawing(uid, 2);
        doc.setExposure(uid, { a, a, b, b, b }, "Exposure");
        for (int f : { 0, 2 }) {
            auto &art = layer->drawingAt(f)->layer(ArtLayer::Colour);
            for (int x : { f == 0 ? -50 : -28, 20 }) {
                FillRegion region;
                region.uid = newUid();
                region.color = colour;
                region.path.addRect(x, -10, 20, 20);
                art.fills.append(region);
            }
        }
        auto &move = layer->transform.channel(Channel::PosX);
        move.setKey(3, 0);
        move.setKey(4, 9);
        const auto clean = Renderer::renderFrame(scene, 0);
        doc.undoStack()->clear();
        QCOMPARE(applyEffectPreset(doc, EffectPreset::ZoneTexture, uid), uid);
        QCOMPARE(doc.undoStack()->count(), 1);
        const auto first = Renderer::renderFrame(scene, 0);
        QVERIFY(first != clean);
        QCOMPARE(first, Renderer::renderFrame(scene, 1));
        const auto second = Renderer::renderFrame(scene, 2);
        QCOMPARE(first.copy(30, 40, 20, 20), second.copy(52, 40, 20, 20));
        QCOMPARE(first.copy(100, 40, 20, 20), second.copy(100, 40, 20, 20));
        const auto last = Renderer::renderFrame(scene, 4);
        QCOMPARE(last.copy(61, 40, 20, 20), first.copy(30, 40, 20, 20));
        doc.undoStack()->undo();
        QCOMPARE(Renderer::renderFrame(scene, 0), clean);
        doc.undoStack()->redo();
        QCOMPARE(Renderer::renderFrame(scene, 0), first);
        QTemporaryDir tmp;
        const auto path = tmp.filePath("texture.wpro");
        QString error;
        QVERIFY2(io::saveScene(scene, path, &error), qPrintable(error));
        auto copy = io::loadScene(path, &error);
        QVERIFY2(copy, qPrintable(error));
        QCOMPARE(Renderer::renderFrame(*copy, 4), last);
        QCOMPARE(Renderer::renderFrame(*copy, 0), first);
    }
    void brushGrainAndTolerance()
    {
        QCOMPARE(int(LayerEffect::Type::PaperTexture), 9);
        LayerEffect e = LayerEffect::create(LayerEffect::Type::PaperTexture);
        QVERIFY(!e.params.value("followZone").toBool());
        e.params["followZone"] = true;
        e.params["zoneColor"] = QColor(100, 100, 100);
        e.params["amount"] = 1.;
        e.params["tolerance"] = 5;
        QImage src(32, 32, QImage::Format_ARGB32_Premultiplied);
        src.fill(QColor(102, 100, 100, 128));
        src.setPixelColor(2, 2, Qt::blue);
        src.setPixelColor(0, 0, Qt::transparent);
        QImage previous;
        for (int grain : { 0, 1, 2 }) {
            e.params["grain"] = grain;
            auto img = src;
            Renderer::applyEffect(img, e, 1);
            QVERIFY(img != src);
            QVERIFY(img != previous);
            QCOMPARE(img.pixel(2, 2), src.pixel(2, 2));
            QCOMPARE(img.pixel(0, 0), src.pixel(0, 0));
            QCOMPARE(qAlpha(img.pixel(12, 12)), 128);
            QTransform turn;
            turn.rotate(90);
            QImage rotated = src.transformed(turn);
            Renderer::applyEffect(rotated, e, 1, 0, &turn);
            QCOMPARE(rotated, img.transformed(turn));
            previous = img;
        }
    }
};
QTEST_MAIN(ZoneTextureTest)
#include "tst_zone_texture.moc"
