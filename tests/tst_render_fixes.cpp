// Regression tests for render/effect defects found by the audit and review.
#include "canvas/CameraPath.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "panels/effects/EffectPresets.h"
#include "render/Effects.h"
#include "render/LayerBlend.h"
#include "render/Renderer.h"

#include <QPainter>
#include <QTest>

#include <cmath>
#include <limits>

using namespace wp;

namespace {

QImage blank(int w, int h, QColor c = Qt::transparent)
{
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    img.fill(c);
    return img;
}

LayerEffect fxWith(LayerEffect::Type t, const QVariantMap &over)
{
    LayerEffect e = LayerEffect::create(t);
    for (auto it = over.begin(); it != over.end(); ++it)
        e.params[it.key()] = it.value();
    return e;
}

VectorStroke lineAt(double y)
{
    VectorStroke s;
    s.points = { { QPointF(10, y), 1.0f }, { QPointF(110, y), 1.0f } };
    s.width = 6;
    s.minWidth = 6;
    return s;
}

QImage drawn(const ArtContent &art, const DrawingStyle &style = {})
{
    QImage img = blank(128, 64);
    QPainter p(&img);
    Renderer::drawArt(p, art, PaletteList(), style);
    return img;
}

} // namespace

class TstRenderFixes : public QObject {
    Q_OBJECT
private slots:
    void motionBlurHugeDistanceIsBounded()
    {
        for (double d : { 1e12, 1e300, std::numeric_limits<double>::infinity(),
                 std::numeric_limits<double>::quiet_NaN() }) {
            QImage img = blank(64, 48, Qt::white);
            applyExtendedEffect(img, fxWith(LayerEffect::Type::MotionBlur,
                                         { { "distance", d }, { "angle", 33.0 } }), 1.0, 0);
            QCOMPARE(img.size(), QSize(64, 48));
        }
    }
    void motionBlurDoesNotBlurPerpendicular()
    {
        QImage img = blank(200, 64);
        QPainter(&img).fillRect(0, 32, 200, 1, Qt::white);
        applyExtendedEffect(img,
            fxWith(LayerEffect::Type::MotionBlur, { { "distance", 40.0 }, { "angle", 0.0 } }), 1.0,
            0);
        QCOMPARE(qAlpha(img.pixel(100, 31)), 0);
        QCOMPARE(qAlpha(img.pixel(100, 33)), 0);
        QVERIFY(qAlpha(img.pixel(100, 32)) > 200);
    }
    void tinyGlowRadiusIsNoop()
    {
        for (auto t : { LayerEffect::Type::Diffusion, LayerEffect::Type::Bloom }) {
            QImage img = blank(32, 32, QColor(100, 100, 100));
            const QImage before = img;
            applyExtendedEffect(img, fxWith(t, { { "radius", 1.0 }, { "threshold", 0.0 } }), 1.0, 0);
            QCOMPARE(img, before);
        }
    }
    void presetRefusesLockedLayer()
    {
        Document doc;
        Layer *l = doc.addLayer(LayerType::Adjustment);
        QVERIFY(l);
        const Uid uid = l->uid;
        doc.modifyLayer(uid, QStringLiteral("lock"), [](Layer &x) { x.locked = true; });
        const int steps = doc.undoStack()->count();
        const int layers = doc.scene().layersInOrder().size();
        QCOMPARE(applyEffectPreset(doc, EffectPreset::Sunlight, uid), Uid(0));
        QCOMPARE(doc.undoStack()->count(), steps);
        QCOMPARE(doc.scene().layersInOrder().size(), layers);
        QVERIFY(doc.scene().findLayer(uid)->effects.isEmpty());
    }
    void coreBlurKeepsCoverage()
    {
        QImage img = blank(64, 64);
        QPainter(&img).fillRect(28, 28, 8, 8, Qt::white);
        double before = 0;
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x)
                before += qAlpha(img.pixel(x, y));
        Renderer::applyEffect(img, fxWith(LayerEffect::Type::Blur, { { "radius", 6.0 } }), 1.0, 0);
        double after = 0;
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x)
                after += qAlpha(img.pixel(x, y));
        QVERIFY(std::abs(after - before) < before * 0.03);
        QVERIFY(qAlpha(img.pixel(28, 28)) < 255);
        QVERIFY(qAlpha(img.pixel(24, 32)) > 0);
        QVERIFY(qAlpha(img.pixel(24, 32)) == qAlpha(img.pixel(39, 32)));
    }
    void colorAdjustMatchesReference()
    {
        const QColor cols[] = { QColor(200, 60, 30), QColor(30, 120, 220), QColor(128, 128, 128),
            QColor(250, 250, 10), QColor(5, 5, 5) };
        for (const QColor &c : cols) {
            QImage img = blank(2, 2, c);
            Renderer::applyEffect(img,
                fxWith(LayerEffect::Type::ColorAdjust,
                    { { "hue", 40 }, { "saturation", 30 }, { "brightness", 10 }, { "contrast", 20 } }),
                1.0, 0);
            float h, s, l, a;
            c.getHslF(&h, &s, &l, &a);
            QColor ref = c;
            if (h >= 0)
                h = std::fmod(h + 40 / 360.0f + 1.0f, 1.0f);
            s = std::clamp(s * 1.3f, 0.0f, 1.0f);
            ref.setHslF(h < 0 ? 0 : h, s, l, a);
            auto adj = [](int v) {
                return std::clamp(int(std::lround((v - 127.5) * 1.2 + 127.5 + 25.5)), 0, 255);
            };
            const QRgb got = img.pixel(0, 0);
            QVERIFY2(std::abs(qRed(got) - adj(ref.red())) <= 3, qPrintable(c.name()));
            QVERIFY2(std::abs(qGreen(got) - adj(ref.green())) <= 3, qPrintable(c.name()));
            QVERIFY2(std::abs(qBlue(got) - adj(ref.blue())) <= 3, qPrintable(c.name()));
        }
    }
    void blurKeepsOpaqueEdges()
    {
        QImage img = blank(64, 48, Qt::white);
        Renderer::applyEffect(img, fxWith(LayerEffect::Type::Blur, { { "radius", 12.0 } }), 1.0, 0);
        QCOMPARE(img, blank(64, 48, Qt::white));
    }
    void smallBlurRadiusStillSoftens()
    {
        // One unit at full size, and six units in a 20% render.
        for (const auto &[radius, ppu] : { std::pair { 1.0, 1.0 }, std::pair { 6.0, 0.2 } }) {
            QImage img = blank(32, 32);
            QPainter(&img).fillRect(8, 8, 16, 16, Qt::white);
            Renderer::applyEffect(
                img, fxWith(LayerEffect::Type::Blur, { { "radius", radius } }), ppu, 0);
            QVERIFY(qAlpha(img.pixel(7, 16)) > 0);
            QVERIFY(qAlpha(img.pixel(8, 16)) < 255);
            QCOMPARE(qAlpha(img.pixel(16, 16)), 255);
        }
    }
    void overlayEffectsStayOnLayerArt()
    {
        for (const LayerEffect &e : { fxWith(LayerEffect::Type::Vignette, { { "amount", 1.0 } }),
                 fxWith(LayerEffect::Type::FilmGrain, { { "amount", 0.5 } }) }) {
            QImage art = blank(64, 64);
            QPainter(&art).fillRect(0, 0, 32, 64, QColor(200, 100, 50));
            Renderer::applyEffect(art, e, 1.0, 0, nullptr, true);
            QCOMPARE(qAlpha(art.pixel(63, 0)), 0);
            QCOMPARE(qAlpha(art.pixel(0, 0)), 255);
            // Opaque pixels look the same either way.
            QImage layer = blank(64, 64, QColor(200, 100, 50));
            QImage frame = layer;
            Renderer::applyEffect(layer, e, 1.0, 0, nullptr, true);
            Renderer::applyEffect(frame, e, 1.0, 0);
            QCOMPARE(layer, frame);
        }
    }
    void passThroughFolderNeedsNoIsolation()
    {
        Document doc;
        Layer *outer = doc.addLayer(LayerType::Group);
        const Uid outerUid = outer->uid;
        outer->blend = BlendMode::Normal;
        Layer *inner = doc.addLayer(LayerType::Group, {}, outerUid);
        const Uid innerUid = inner->uid;
        QCOMPARE(inner->blend, BlendMode::PassThrough);
        Layer *art = doc.addLayer(LayerType::Drawing, {}, innerUid);
        const Uid artUid = art->uid;
        auto isolated = [&] { return isolatesChildBlends(*doc.scene().findLayer(outerUid)); };
        QVERIFY(!isolated());
        doc.scene().findLayer(artUid)->blend = BlendMode::Multiply;
        QVERIFY(isolated());
        doc.scene().findLayer(artUid)->blend = BlendMode::Normal;
        Layer *adjust = doc.addLayer(LayerType::Adjustment, {}, innerUid);
        adjust->effects = { LayerEffect::create(LayerEffect::Type::InvertColours) };
        QVERIFY(isolated());
    }
    void modifiedOutlineCacheFollowsModifiers()
    {
        ArtContent art;
        art.strokes = { lineAt(32) };
        art.strokes[0].modifiers.dash = 10;
        art.strokes[0].modifiers.gap = 10;
        const QImage dashed = drawn(art);
        QVERIFY(dashed != blank(128, 64));
        QCOMPARE(drawn(art), dashed);
        art.strokes[0].modifiers.gap = 30;
        QVERIFY(drawn(art) != dashed);
        art.strokes[0].modifiers.gap = 10;
        art.strokes[0].modifiers.thickness = 3;
        QVERIFY(drawn(art) != dashed);
    }
    void tintedBitmapCacheFollowsColour()
    {
        ArtContent art;
        art.bitmap.setImage(blank(16, 16, Qt::black));
        DrawingStyle style;
        style.tint = QColor(Qt::red);
        const QImage red = drawn(art, style);
        QCOMPARE(red.pixelColor(4, 4), QColor(Qt::red));
        style.tint = QColor(Qt::blue);
        QCOMPARE(drawn(art, style).pixelColor(4, 4), QColor(Qt::blue));
    }
    void cameraPathDrawsFewFields()
    {
        const auto scene = Scene::createDefault();
        QCOMPARE(cameraFieldFrames(*scene), QVector<int> { 0 });
        scene->frameCount = 2000;
        scene->camera.channel(Channel::PosX).setKey(0, 0);
        scene->camera.channel(Channel::PosX).setKey(1999, 4000);
        const QVector<int> frames = cameraFieldFrames(*scene);
        QVERIFY(frames.size() <= 96);
        QVERIFY(frames.size() > 2);
        QCOMPARE(frames.first(), 0);
        QCOMPARE(frames.last(), 1999);
    }
    void frameOverrideKeepsOnionSkins()
    {
        Document doc;
        Layer *layer = doc.addLayer(LayerType::Drawing);
        const Uid uid = layer->uid;
        for (int frame : { 0, 1 }) {
            const QString name = doc.createDrawing(uid, frame);
            Drawing *d = doc.scene().findLayer(uid)->drawingAt(frame);
            QVERIFY(d);
            VectorStroke stroke = lineAt(frame * 80.0);
            stroke.color = doc.currentColor();
            d->layer(ArtLayer::Line).strokes = { stroke };
            doc.notifyDrawingChanged(uid, name);
        }
        doc.setCurrentFrame(1);
        OnionSkinSettings onion = doc.onionSkin();
        onion.enabled = true;
        onion.previous = 1;
        doc.setOnionSkin(onion);
        CanvasView canvas(&doc);
        canvas.resize(640, 480);
        const QImage normal = canvas.grab().toImage();
        // Showing the cel already on screen must look no different.
        canvas.setFrameOverride(uid, 1);
        QCOMPARE(canvas.grab().toImage(), normal);
        canvas.setFrameOverride(uid, 0);
        QVERIFY(canvas.grab().toImage() != normal);
        canvas.setFrameOverride(0, -1);
        QCOMPARE(canvas.grab().toImage(), normal);
    }
};

QTEST_MAIN(TstRenderFixes)
#include "tst_render_fixes.moc"
