#include "core/Document.h"
#include "panels/effects/EffectPresets.h"
#include "render/Effects.h"
#include "render/Generators.h"
#include "render/Renderer.h"

#include "PerfSupport.h"
#include <QElapsedTimer>
#include <QPainter>
#include <QSet>
#include <QTest>

#include <algorithm>

using namespace wp;

namespace {

QImage blank(int w, int h, QColor c = Qt::transparent)
{
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    img.fill(c);
    return img;
}

QImage spot(QColor bg = Qt::transparent)
{
    QImage img = blank(64, 64, bg);
    QPainter p(&img);
    p.fillRect(28, 28, 8, 8, Qt::white);
    return img;
}

QImage applyFx(QImage img, LayerEffect::Type t, const QVariantMap &over = {}, int frame = 0)
{
    LayerEffect e = LayerEffect::create(t);
    for (auto it = over.begin(); it != over.end(); ++it)
        e.params[it.key()] = it.value();
    applyExtendedEffect(img, e, 1.0, frame);
    return img;
}

QImage gen(const GeneratorSettings &s, int frame)
{
    Scene scene;
    Layer layer(LayerType::Generator, QStringLiteral("g"));
    layer.generator = s;
    QImage img = blank(200, 120);
    QPainter p(&img);
    p.translate(100, 60);
    renderGenerator(p, scene, layer, frame, QPolygonF(QRectF(-100, -60, 200, 120)));
    p.end();
    return img;
}

bool nonEmpty(const QImage &i)
{
    for (int y = 0; y < i.height(); ++y) {
        const QRgb *s = reinterpret_cast<const QRgb *>(i.constScanLine(y));
        for (int x = 0; x < i.width(); ++x)
            if (qAlpha(s[x]))
                return true;
    }
    return false;
}

} // namespace

class TstSatsuei : public QObject {
    Q_OBJECT
private slots:
    void bloomBrightensAround()
    {
        QImage src = spot(QColor(20, 20, 20));
        QImage out = applyFx(src, LayerEffect::Type::Bloom,
            { { "threshold", 0.5 }, { "radius", 6.0 }, { "intensity", 1.0 } });
        QVERIFY(qRed(out.pixel(24, 32)) > qRed(src.pixel(24, 32)));
    }
    void aberrationSeparatesChannels()
    {
        QImage out = applyFx(spot(), LayerEffect::Type::ChromaticAberration,
            { { "amount", 4.0 }, { "angle", 0.0 } });
        bool differs = false;
        for (int x = 20; x < 44; ++x) {
            QRgb c = out.pixel(x, 32);
            if (qRed(c) != qBlue(c))
                differs = true;
        }
        QVERIFY(differs);
    }
    void posterizeReducesLevels()
    {
        QImage g(256, 1, QImage::Format_ARGB32_Premultiplied);
        for (int x = 0; x < 256; ++x)
            g.setPixel(x, 0, qRgb(x, x, x));
        QImage out = applyFx(g, LayerEffect::Type::Posterize, { { "levels", 4 } });
        QSet<int> v;
        for (int x = 0; x < 256; ++x)
            v.insert(qRed(out.pixel(x, 0)));
        QVERIFY(v.size() <= 4);
        QVERIFY(v.size() >= 2);
    }
    void outlineAddsPixels()
    {
        QImage out = applyFx(
            spot(), LayerEffect::Type::Outline, { { "width", 3.0 }, { "color", QColor(Qt::red) } });
        QVERIFY(qAlpha(out.pixel(26, 32)) > 0);
        QCOMPARE(qAlpha(out.pixel(5, 5)), 0);
    }
    void vignetteDarkensCorners()
    {
        QImage out = applyFx(blank(64, 64, Qt::white), LayerEffect::Type::Vignette,
            { { "amount", 0.8 }, { "softness", 0.5 } });
        QVERIFY(qRed(out.pixel(0, 0)) < qRed(out.pixel(32, 32)));
    }
    void motionBlurSpreads()
    {
        QImage out = applyFx(
            spot(), LayerEffect::Type::MotionBlur, { { "angle", 0.0 }, { "distance", 12.0 } });
        QVERIFY(qAlpha(out.pixel(22, 32)) > 0);
        QCOMPARE(qAlpha(out.pixel(32, 10)), 0);
    }
    void diffusionGlows()
    {
        QImage src = spot(QColor(10, 10, 10));
        QImage out = applyFx(src, LayerEffect::Type::Diffusion, { { "radius", 6.0 } });
        QVERIFY(qRed(out.pixel(24, 32)) > qRed(src.pixel(24, 32)));
    }
    void colourGradeChanges()
    {
        QImage out = applyFx(blank(8, 8, QColor(128, 128, 128)), LayerEffect::Type::ColorGrade,
            { { "saturation", 0.0 }, { "temperature", 80.0 } });
        QVERIFY(qRed(out.pixel(4, 4)) != qBlue(out.pixel(4, 4)));
    }
    void grainAnimatedAndDeterministic()
    {
        QImage base = blank(32, 32, QColor(128, 128, 128));
        QImage a = applyFx(base, LayerEffect::Type::FilmGrain, { { "amount", 0.5 } }, 3);
        QImage b = applyFx(base, LayerEffect::Type::FilmGrain, { { "amount", 0.5 } }, 3);
        QImage c = applyFx(base, LayerEffect::Type::FilmGrain, { { "amount", 0.5 } }, 4);
        QCOMPARE(a, b);
        QVERIFY(a != base);
        QVERIFY(a != c);
    }
    void paperTextureOnlyWhereOpaque()
    {
        QImage src = blank(32, 32);
        QPainter(&src).fillRect(0, 0, 16, 32, QColor(200, 200, 200));
        QImage out = applyFx(src, LayerEffect::Type::PaperTexture, { { "amount", 0.8 } });
        QVERIFY(out != src);
        QCOMPARE(qAlpha(out.pixel(24, 10)), 0);
    }
    void emptyImageIsSafe()
    {
        for (auto t : LayerEffect::allTypes()) {
            QImage e;
            LayerEffect fx = LayerEffect::create(t);
            applyExtendedEffect(e, fx, 1.0, 0);
            QImage t0 = blank(1, 1);
            applyExtendedEffect(t0, fx, 1.0, 0);
        }
    }
    void generatorsDeterministicAndAnimated()
    {
        for (auto t : GeneratorSettings::allTypes()) {
            GeneratorSettings s = GeneratorSettings::create(t);
            if (t == GeneratorSettings::Type::SpeedLines)
                s.params["innerRadius"] = 20.0;
            QCOMPARE(gen(s, 5), gen(s, 5));
            QVERIFY2(nonEmpty(gen(s, 5)), qPrintable(GeneratorSettings::typeName(t)));
        }
        for (auto t : { GeneratorSettings::Type::Noise, GeneratorSettings::Type::LightLeak,
                 GeneratorSettings::Type::Particles, GeneratorSettings::Type::SpeedLines }) {
            GeneratorSettings s = GeneratorSettings::create(t);
            if (t == GeneratorSettings::Type::SpeedLines)
                s.params["innerRadius"] = 20.0;
            QVERIFY2(gen(s, 2) != gen(s, 9), qPrintable(GeneratorSettings::typeName(t)));
        }
    }
    void particlePresets()
    {
        for (const char *name : { "sparkles", "dust", "snow", "rain", "fireworks", "petals" }) {
            GeneratorSettings s = GeneratorSettings::create(GeneratorSettings::Type::Particles);
            s.params["preset"] = QString::fromLatin1(name);
            QCOMPARE(gen(s, 7), gen(s, 7));
            QVERIFY2(nonEmpty(gen(s, 7)), name);
            QVERIFY2(gen(s, 7) != gen(s, 8), name);
        }
    }
    void presetsAddEffects()
    {
        Document doc;
        Layer *l = doc.addLayer(LayerType::Drawing);
        const Uid uid = l->uid;
        for (EffectPreset p : allEffectPresets()) {
            QVERIFY(!effectPresetEffects(p).isEmpty());
            QVERIFY(!effectPresetName(p).isEmpty());
        }
        applyEffectPreset(doc, EffectPreset::FilmLook, uid);
        QCOMPARE(doc.scene().findLayer(uid)->effects.size(),
            effectPresetEffects(EffectPreset::FilmLook).size());
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().findLayer(uid)->effects.size(), 0);
        doc.undoStack()->redo();
        QVERIFY(doc.scene().findLayer(uid)->effects.size() > 0);
    }
    void impactSetsShake()
    {
        Document doc;
        doc.addLayer(LayerType::Drawing);
        applyEffectPreset(doc, EffectPreset::Impact);
        QVERIFY(doc.scene().cameraShake.enabled);
        doc.undoStack()->undo();
        QVERIFY(!doc.scene().cameraShake.enabled);
    }
    void shakeMergesAndUndoes()
    {
        Document doc;
        CameraShake s = doc.scene().cameraShake;
        const int n = doc.undoStack()->count();
        s.amplitude = 20;
        setCameraShake(doc, s, QStringLiteral("a"), QStringLiteral("k"));
        s.amplitude = 30;
        setCameraShake(doc, s, QStringLiteral("a"), QStringLiteral("k"));
        QCOMPARE(doc.undoStack()->count(), n + 1);
        QCOMPARE(doc.scene().cameraShake.amplitude, 30.0);
        doc.undoStack()->undo();
        QVERIFY(doc.scene().cameraShake.amplitude != 30.0);
    }
    void adjustmentAndGeneratorLayers()
    {
        Document doc;
        Layer *a = addAdjustmentLayer(doc);
        QVERIFY(a && a->type == LayerType::Adjustment);
        Layer *g
            = addGeneratorLayer(doc, GeneratorSettings::Type::Particles, QStringLiteral("rain"));
        QVERIFY(g && g->type == LayerType::Generator);
        QCOMPARE(g->generator.params.value("preset").toString(), QStringLiteral("rain"));
    }
    void adjustmentAffectsLayersBelow()
    {
        Document doc;
        Layer *g = doc.addLayer(LayerType::Generator);
        const Uid gu = g->uid;
        doc.modifyLayer(gu, QStringLiteral("gen"), [](Layer &x) {
            x.generator = GeneratorSettings::create(GeneratorSettings::Type::Solid);
            x.generator.params["color"] = QColor(200, 100, 50);
        });
        doc.setCurrentLayer(gu);
        QImage plain = Renderer::renderFrame(doc.scene(), 0, 0.1);
        Layer *adj = addAdjustmentLayer(doc);
        QVERIFY(adj);
        doc.modifyLayer(adj->uid, QStringLiteral("fx"), [](Layer &x) {
            x.effects.push_back(LayerEffect::create(LayerEffect::Type::Posterize));
            x.effects.back().params["levels"] = 2;
        });
        QImage with = Renderer::renderFrame(doc.scene(), 0, 0.1);
        QVERIFY(plain != with);
    }
    void performance()
    {
#ifdef NDEBUG
        QImage src(1920, 1080, QImage::Format_ARGB32_Premultiplied);
        src.fill(QColor(90, 120, 160));
        QPainter(&src).fillRect(800, 400, 300, 200, Qt::white);
        for (auto t : LayerEffect::allTypes()) {
            if (t == LayerEffect::Type::Blur || t == LayerEffect::Type::Glow
                || t == LayerEffect::Type::DropShadow || t == LayerEffect::Type::ColorAdjust
                || t == LayerEffect::Type::Tint)
                continue;
            LayerEffect e = LayerEffect::create(t);
            qint64 best = 1 << 30; // Best of three: robust against scheduler noise
            for (int i = 0; i < 3; ++i) {
                QImage img = src.copy();
                QElapsedTimer tm;
                tm.start();
                applyExtendedEffect(img, e, 1.0, 0);
                best = std::min<qint64>(best, tm.elapsed());
            }
            // Generous: wall-clock limits are flaky on shared CI machines.
            QVERIFY2(best < wptest::perfLimitMs(2000), qPrintable(LayerEffect::typeName(t)));
        }
#endif
    }
};

QTEST_MAIN(TstSatsuei)
#include "tst_satsuei.moc"
