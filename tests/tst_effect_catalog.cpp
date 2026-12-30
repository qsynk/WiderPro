// The list of effects from the Rust library, their keyframes, and how the
// application draws, saves and retimes them.

#include "app/CommandRegistry.h"
#include "core/CelTiming.h"
#include "core/Document.h"
#include "core/EffectCatalog.h"
#include "io/ProjectIO.h"
#include "render/Effects.h"
#include "render/Renderer.h"

#include <QPainter>
#include <QTemporaryDir>
#include <QTest>

using namespace wp;

namespace {

LayerEffect make(const char *id)
{
    const EffectInfo *i = effectInfo(QString::fromLatin1(id));
    return i ? LayerEffect::create(i->type) : LayerEffect();
}

// Something to work on: soft and hard edges, colours, a half clear part.
QImage art(const QSize &size, const QRectF &where)
{
    QImage img(size, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    QLinearGradient g(where.topLeft(), where.bottomRight());
    g.setColorAt(0, QColor(250, 120, 40));
    g.setColorAt(1, QColor(40, 90, 230, 140));
    p.setPen(QPen(QColor(20, 20, 30), 4));
    p.setBrush(g);
    p.drawEllipse(where);
    p.fillRect(QRectF(where.center(), QSizeF(12, 7)), QColor(250, 250, 250));
    return img;
}

int largestDifference(const QImage &a, const QImage &b)
{
    int most = 0;
    for (int y = 0; y < a.height(); ++y) {
        const QRgb *p = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *q = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x)
            most = std::max({ most, std::abs(qRed(p[x]) - qRed(q[x])),
                std::abs(qGreen(p[x]) - qGreen(q[x])), std::abs(qBlue(p[x]) - qBlue(q[x])),
                std::abs(qAlpha(p[x]) - qAlpha(q[x])) });
    }
    return most;
}

} // namespace

class TstEffectCatalog : public QObject {
    Q_OBJECT

private slots:
    void theListIsComplete()
    {
        const auto &all = effectCatalog();
        QVERIFY(all.size() >= 74);
        QSet<QString> ids;
        QSet<int> types;
        for (const EffectInfo &i : all) {
            QVERIFY2(!i.id.isEmpty() && !i.name.isEmpty() && !i.tip.isEmpty(), qPrintable(i.id));
            QVERIFY(effectGroups().contains(i.group));
            ids << i.id;
            types << int(i.type);
            QCOMPARE(LayerEffect::create(i.type).params, i.defaults);
            for (const ParamSpec &s : i.params) {
                QVERIFY2(i.defaults.contains(s.key), qPrintable(i.id + '.' + s.key));
                if (s.kind == ParamSpec::Kind::Number) {
                    const double d = i.defaults.value(s.key).toDouble();
                    QVERIFY2(d >= s.min && d <= s.max, qPrintable(i.id + '.' + s.key));
                }
            }
        }
        QCOMPARE(ids.size(), all.size());
        QCOMPARE(types.size(), all.size());
        // Files know effects by number: the first ones must not move.
        QCOMPARE(effectInfo(LayerEffect::Type::Blur)->id, QStringLiteral("blur"));
        QCOMPARE(effectInfo(LayerEffect::Type::LiquidShapes)->id, QStringLiteral("liquidShapes"));
        QCOMPARE(LayerEffect::create(LayerEffect::Type::DropShadow).params.value("color").value<QColor>(),
            QColor(0, 0, 0, 120));
        QVERIFY(effectInfo(QStringLiteral("lensBlur"))->matches(QStringLiteral("bokeh")));
        QVERIFY(!effectInfo(QStringLiteral("lensBlur"))->matches(QStringLiteral("halftone")));
    }

    void everyEffectHasACommand()
    {
        for (const EffectInfo &i : effectCatalog()) {
            const QString id = QStringLiteral("layer.effect.") + i.id;
            const auto commands = CommandRegistry::commands();
            QVERIFY2(std::any_of(commands.begin(), commands.end(),
                         [&](const CommandInfo &c) { return c.id == id && c.run; }),
                qPrintable(id));
        }
    }

    // Only the part around the art is worked on. Nobody may see that.
    void thePartGivesTheSameAsTheWhole()
    {
        const QImage img = art({ 420, 300 }, QRectF(170, 110, 70, 60));
        for (const EffectInfo &i : effectCatalog()) {
            if (!i.inRust)
                continue;
            const LayerEffect e = LayerEffect::create(i.type);
            const double reach = rustEffectReach(e, 1.0);
            if (reach < 0)
                continue;
            QImage part = img;
            Renderer::applyEffect(part, e, 1.0, 3);
            // Two faint dots far out make the application take the whole picture.
            QImage whole = img;
            whole.setPixel(0, 0, qRgba(1, 1, 1, 1));
            whole.setPixel(419, 299, qRgba(1, 1, 1, 1));
            Renderer::applyEffect(whole, e, 1.0, 3);
            const int off = int(std::ceil(reach)) + 2;
            const QRect middle = img.rect().adjusted(off, off, -off, -off)
                & QRect(170 - off, 110 - off, 70 + 2 * off, 60 + 2 * off);
            if (middle.width() < 40 || middle.height() < 40)
                continue;
            QVERIFY2(largestDifference(part.copy(middle), whole.copy(middle)) <= 2, qPrintable(i.id));
        }
    }

    void everyEffectDrawsSomethingValid()
    {
        for (const EffectInfo &i : effectCatalog()) {
            if (!LayerEffect::isImageEffect(i.type))
                continue;
            for (const QSize &size : { QSize(160, 120), QSize(1, 1), QSize(3, 90) }) {
                QImage img = art(size, QRectF(40, 30, 70, 60));
                Renderer::applyEffect(img, LayerEffect::create(i.type), 1.0, 5);
                QCOMPARE(img.size(), size);
                for (int y = 0; y < img.height(); ++y)
                    for (int x = 0; x < img.width(); ++x) {
                        const QRgb c = reinterpret_cast<const QRgb *>(img.constScanLine(y))[x];
                        QVERIFY2(qRed(c) <= qAlpha(c) && qGreen(c) <= qAlpha(c) && qBlue(c) <= qAlpha(c),
                            qPrintable(i.id));
                    }
            }
        }
    }

    void parametersMoveWithTheirKeys()
    {
        LayerEffect e = make("lensBlur");
        QVERIFY(!e.isAnimated());
        e.setParam("radius", 4.0, 0);
        QCOMPARE(e.params.value("radius").toDouble(), 4.0);
        e.addKey("radius", 0);
        e.setParam("radius", 24.0, 10); // Animated: becomes a key
        QCOMPARE(e.keyFrames("radius"), (QVector<int> { 0, 10 }));
        QCOMPARE(e.at(0).params.value("radius").toDouble(), 4.0);
        QCOMPARE(e.at(10).params.value("radius").toDouble(), 24.0);
        const double middle = e.at(5).params.value("radius").toDouble();
        QVERIFY(middle > 8 && middle < 20);
        QVERIFY(!e.at(5).isAnimated());
        QVERIFY(effectChangesOverTime(e));

        // The last key that goes leaves its value.
        e.removeKey("radius", 0);
        e.removeKey("radius", 10);
        QVERIFY(!e.isAnimated());
        QCOMPARE(e.params.value("radius").toDouble(), 24.0);

        // A choice jumps, it has nothing between two names.
        e.addKey("shape", 0);
        e.setParam("shape", 4, 8);
        QCOMPARE(e.at(7).params.value("shape").toInt(), 0);
        QCOMPARE(e.at(8).params.value("shape").toInt(), 4);

        LayerEffect s = make("dropShadow");
        s.setParam("color", QColor(0, 0, 0, 255), 0);
        s.addKey("color", 0);
        s.setParam("color", QColor(200, 100, 50, 55), 10);
        QCOMPARE(s.keyFrames(), (QVector<int> { 0, 10 }));
        const QColor c = s.at(5).params.value("color").value<QColor>();
        QVERIFY(c.red() > 60 && c.red() < 140 && c.alpha() > 100 && c.alpha() < 210);
        s.clearKeys("color", 10);
        QVERIFY(!s.isAnimated());
        QCOMPARE(s.params.value("color").value<QColor>(), QColor(200, 100, 50, 55));

        // Curves and layers are not numbers.
        LayerEffect t = make("toneCurve");
        t.addKey("master", 0);
        QVERIFY(!t.isAnimated());
    }

    void keysSurviveSavingAndRetiming()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        const Uid uid = doc.currentLayerUid();
        LayerEffect e = make("lensBlur");
        e.addKey("radius", 0);
        e.setParam("radius", 30.0, 12);
        LayerEffect newer;
        newer.type = LayerEffect::Type(9999);
        newer.params = { { "secret", 5.0 } };
        doc.modifyLayer(uid, "fx", [&](Layer &l) { l.effects = { e, newer }; });

        QTemporaryDir dir;
        const QString path = dir.filePath("a.wpro");
        QVERIFY(io::saveScene(doc.scene(), path));
        const auto back = io::loadScene(path);
        QVERIFY(back);
        const Layer *l = back->findLayer(uid);
        QVERIFY(l);
        QCOMPARE(l->effects.size(), 2);
        QCOMPARE(l->effects[0].keyFrames("radius"), (QVector<int> { 0, 12 }));
        QCOMPARE(l->effects[0].at(12).params.value("radius").toDouble(), 30.0);
        // An effect this version does not know stays in the file and draws nothing.
        QCOMPARE(int(l->effects[1].type), 9999);
        QCOMPARE(l->effects[1].params.value("secret").toDouble(), 5.0);
        QImage img = art({ 60, 40 }, QRectF(10, 10, 30, 20));
        const QImage before = img;
        Renderer::applyEffect(img, l->effects[1], 1.0, 0);
        QCOMPARE(img, before);
    }

    void animatedEffectsShowInTheFrame()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        const Uid uid = doc.currentLayerUid();
        doc.modifyLayer(uid, "bmp",
            [](Layer &l) { l.artMode[size_t(int(ArtLayer::Line))] = ArtMode::Bitmap; });
        LayerEffect e = make("invertColours");
        e.setParam("amount", 0.0, 0);
        e.addKey("amount", 0);
        e.setParam("amount", 1.0, 10);
        doc.modifyLayer(uid, "fx", [&](Layer &l) {
            l.type = LayerType::Generator;
            l.generator = GeneratorSettings::create(GeneratorSettings::Type::Solid);
            l.effects = { e };
        });
        auto pixel = [&](int frame) {
            QImage img(64, 36, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::transparent);
            QPainter p(&img);
            p.translate(32, 18);
            Renderer::Options o;
            o.drawBackground = false;
            Renderer::drawStage(p, doc.scene(), frame, o);
            p.end();
            return QColor::fromRgba(qUnpremultiply(img.pixel(32, 18)));
        };
        const QColor first = pixel(0), last = pixel(10);
        QVERIFY(first.alpha() > 0);
        QVERIFY(std::abs(first.red() - (255 - last.red())) <= 3);
        QVERIFY(first != last);
    }
};

QTEST_MAIN(TstEffectCatalog)
#include "tst_effect_catalog.moc"
