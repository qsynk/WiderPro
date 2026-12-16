// Regression tests for render/effect defects found by the audit and review.
#include "core/Document.h"
#include "panels/effects/EffectPresets.h"
#include "render/Effects.h"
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
};

QTEST_MAIN(TstRenderFixes)
#include "tst_render_fixes.moc"
