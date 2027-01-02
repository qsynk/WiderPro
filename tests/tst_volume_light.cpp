#include "canvas/LayerRunCache.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "render/Effects.h"
#include "render/Renderer.h"

#include <QTemporaryDir>
#include <QTest>

#include <limits>

using namespace wp;
using Type = LayerEffect::Type;

class VolumeLightTest : public QObject {
    Q_OBJECT
    static LayerEffect sweep()
    {
        auto e = LayerEffect::create(Type::VolumeLight);
        e.params["fromX"] = -60.;
        e.params["toX"] = 60.;
        e.params["fromY"] = 0.;
        e.params["toY"] = 0.;
        e.params["startFrame"] = 2;
        e.params["endFrame"] = 6;
        e.params["radius"] = 12.;
        e.params["depth"] = 15.;
        e.params["lightZ"] = 32.;
        return e;
    }
private slots:
    void heldCel()
    {
        QCOMPARE(int(Type::InvertColours), 24);
        QCOMPARE(int(Type::VolumeLight), 25);
        Document doc;
        doc.setSceneSettings(160, 100, 24, 8, Qt::transparent);
        auto *l = doc.currentLayer();
        const auto uid = l->uid;
        auto name = doc.createDrawing(uid, 0);
        doc.exposeDrawing(uid, 0, 8, name);
        auto &bitmap = l->drawingAt(0)->layer(ArtLayer::Colour).bitmap;
        bitmap.origin = { -24, -24 };
        bitmap.setImage(QImage(48, 48, QImage::Format_ARGB32_Premultiplied));
        bitmap.edit().fill(QColor(110, 110, 110));
        auto render = [&](int f) { return Renderer::renderFrame(doc.scene(), f, 1, true); };
        const auto original = render(0);
        doc.undoStack()->clear();
        doc.modifyLayer(uid, "Add light", [](Layer &layer) { layer.effects.append(sweep()); });
        QCOMPARE(doc.undoStack()->count(), 1);
        LayerRunCache cache;
        QVERIFY(!cache.leaves(doc).first().cacheable);
        const auto left = render(0), middle = render(3), right = render(5);
        QCOMPARE(left, render(1));
        QCOMPARE(right, render(7));
        QVERIFY(left != middle);
        QVERIFY(right != middle);
        QVERIFY(qRed(left.pixel(58, 50)) > qRed(left.pixel(101, 50)));
        QVERIFY(qRed(right.pixel(58, 50)) < qRed(right.pixel(101, 50)));
        QCOMPARE(left, render(0));
        for (int y = 0; y < 100; ++y)
            for (int x = 0; x < 160; ++x)
                QCOMPARE(qAlpha(left.pixel(x, y)), qAlpha(original.pixel(x, y)));
        doc.undoStack()->undo();
        QCOMPARE(render(0), original);
        doc.undoStack()->redo();
        QCOMPARE(render(0), left);

        // Translate the light and layer together. The local shading must match.
        doc.modifyLayer(uid, "Move", [](Layer &layer) {
            layer.transform.channel(Channel::PosX).setBaseValue(12);
            auto &params = layer.effects.first().params;
            params["fromX"] = -48.;
            params["toX"] = 72.;
        });
        QCOMPARE(render(0).copy(68, 26, 48, 48), left.copy(56, 26, 48, 48));
        doc.scene().camera.channel(Channel::PosX).setBaseValue(12);
        QCOMPARE(render(0), left);
        QTemporaryDir dir;
        auto path = dir.filePath("lit.wpro");
        QString error;
        QVERIFY2(io::saveScene(doc.scene(), path, &error), qPrintable(error));
        auto copy = io::loadScene(path, &error);
        QVERIFY2(copy, qPrintable(error));
        QCOMPARE(copy->findLayer(uid)->effects.first().type, Type::VolumeLight);
        QCOMPARE(Renderer::renderFrame(*copy, 3, 1, true), middle);
        QCOMPARE(Renderer::renderFrame(*copy, 7, 1, true), right);
    }
    void paintedRelief()
    {
        auto e = sweep();
        QVERIFY(effectChangesOverTime(e));
        e.params["endFrame"] = 2;
        QVERIFY(!effectChangesOverTime(e));
        QImage src(80, 50, QImage::Format_ARGB32_Premultiplied);
        src.fill(QColor(130, 130, 130, 140));
        QPainter(&src).fillRect(30, 10, 20, 30, QColor(40, 40, 40));
        auto a = src, b = src;
        Renderer::applyEffect(a, e, 1, 0);
        e.params["volume"] = 1;
        Renderer::applyEffect(b, e, 1, 0);
        QVERIFY(a != b);
        QCOMPARE(qAlpha(b.pixel(28, 20)), 140);
        auto c = src;
        e.params["lightColor"] = QColor(Qt::red);
        Renderer::applyEffect(c, e, 1, 0);
        QVERIFY(qRed(c.pixel(16, 24)) > qGreen(c.pixel(16, 24)));
        auto d = src;
        e.params["strength"] = 0.;
        Renderer::applyEffect(d, e, 1, 0);
        QCOMPARE(d, src);
        e.params["strength"] = 1.;
        e.params["radius"] = std::numeric_limits<double>::infinity();
        QTransform singular;
        singular.scale(0, 0);
        Renderer::applyEffect(d, e, 1, 0, &singular);
        QCOMPARE(d, src);
    }
};
QTEST_MAIN(VolumeLightTest)
#include "tst_volume_light.moc"
