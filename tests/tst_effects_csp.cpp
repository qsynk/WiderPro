// Colour adjustments (tone curve, levels, colour balance), radial and spin
// blur, matte tone / highlight, colour override and "apply to cels in a range"
// (roadmap G39, G54, G118, G119, G186).

#include "app/CelRangeOps.h"
#include "app/CommandRegistry.h"
#include "canvas/CanvasView.h"
#include "canvas/LayerRunCache.h"
#include "core/Document.h"
#include "core/EffectParams.h"
#include "io/ProjectIO.h"
#include "panels/PanelRegistry.h"
#include "panels/effects/ParamEditors.h"
#include "widgets/OptionsForm.h"
#include "widgets/ResponseCurveEditor.h"
#include "render/Effects.h"
#include "render/Renderer.h"

#include "TestSupport.h"

#include <QComboBox>
#include <QMenu>
#include <QToolButton>
#include <QElapsedTimer>
#include <QPainter>
#include <QScopeGuard>
#include <QTest>
#include <QUndoStack>

#include <cmath>
#include <functional>

using namespace wp;

namespace {

QImage solidImage(int w, int h, QRgb c = qRgba(0, 0, 0, 0))
{
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    img.fill(c);
    return img;
}

// 1 x n image of opaque grey-ish pixels given as (r, g, b) triples.
QImage pixelsOf(const QVector<QRgb> &px)
{
    QImage img(int(px.size()), 1, QImage::Format_ARGB32_Premultiplied);
    for (int i = 0; i < px.size(); ++i)
        img.setPixel(i, 0, px[i]);
    return img;
}

QImage applyFx(QImage img, LayerEffect::Type t, const QVariantMap &over = {},
    const QTransform *stageToPixel = nullptr)
{
    LayerEffect e = LayerEffect::create(t);
    for (auto it = over.begin(); it != over.end(); ++it)
        e.params[it.key()] = it.value();
    Renderer::applyEffect(img, e, 1.0, 0, stageToPixel);
    return img;
}

QVariantList curve(std::initializer_list<QPointF> pts)
{
    return curveToVariant(ResponseCurve(QVector<QPointF>(pts)));
}

bool near(int a, int b, int tolerance = 1)
{
    return std::abs(a - b) <= tolerance;
}

// A 200 x 100 camera centred on the stage origin: stage (x, y) is pixel
// (x + 100, y + 50) of a frame rendered at scale 1.
void smallCamera(Document &doc)
{
    doc.scene().width = 200;
    doc.scene().height = 100;
    doc.notifyLayersChanged();
}

QColor at(const QImage &img, double x, double y)
{
    return img.pixelColor(int(x + 100), int(y + 50));
}

QImage frame(const Document &doc, int f = 0)
{
    return Renderer::renderFrame(doc.scene(), f, 1.0, true).convertToFormat(QImage::Format_ARGB32);
}

// A drawing layer showing a solid bitmap rectangle (stage coordinates) on
// every frame. Added above the current layer, which it becomes.
Layer *solidLayer(Document &doc, const QRectF &rect, const QColor &color, Uid parent = 0)
{
    Layer *l = doc.addLayer(LayerType::Drawing, {}, parent);
    doc.setCurrentLayer(l->uid);
    const QString name = doc.createDrawing(l->uid, 0);
    doc.exposeDrawing(l->uid, 0, doc.scene().frameCount - 1, name);
    BitmapCanvas &b = l->findDrawing(name)->layer(ArtLayer::Colour).bitmap;
    b.setImage(QImage(rect.size().toSize(), QImage::Format_ARGB32_Premultiplied));
    b.edit().fill(color);
    b.origin = rect.topLeft();
    b.scale = 1.0;
    doc.notifyLayersChanged();
    return l;
}

// A vector layer with a filled rectangle (palette colour `fillColor`) and a
// thick horizontal stroke (palette colour `strokeColor`).
Layer *vectorLayer(Document &doc, ColorId fillColor, ColorId strokeColor)
{
    Layer *l = doc.addLayer(LayerType::Drawing);
    doc.setCurrentLayer(l->uid);
    l->artMode.fill(ArtMode::Vector);
    const QString name = doc.createDrawing(l->uid, 0);
    doc.exposeDrawing(l->uid, 0, doc.scene().frameCount - 1, name);
    Drawing *d = l->findDrawing(name);
    FillRegion f;
    f.path.addRect(QRectF(-80, -40, 60, 40));
    f.color = fillColor;
    d->layer(ArtLayer::Colour).fills.push_back(f);
    VectorStroke s;
    s.type = StrokeType::Pencil;
    s.smooth = false;
    s.points = { StrokePoint { QPointF(20, 20), 1, 0, 0 }, StrokePoint { QPointF(80, 20), 1, 0, 0 } };
    s.width = 16;
    s.minWidth = 16;
    s.color = strokeColor;
    d->layer(ArtLayer::Line).strokes.push_back(s);
    doc.notifyLayersChanged();
    return l;
}

QImage dotImage(int w, int h, QPointF centre, double radius)
{
    QImage img = solidImage(w, h);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::white);
    p.drawEllipse(centre, radius, radius);
    return img;
}

int alphaAt(const QImage &img, int x, int y)
{
    return qAlpha(img.pixel(x, y));
}

QVariantMap pair(ColorId from, ColorId toId, const QColor &toColor = {})
{
    return colorOverridesToVariant({ ColorOverridePair { from, toId, toColor } }).first().toMap();
}

ColorId swatch(const Document &doc, int i)
{
    return doc.scene().palettes.palettes.first().swatches.at(i).id;
}

QColor swatchColor(const Document &doc, int i)
{
    return doc.scene().palettes.palettes.first().swatches.at(i).color;
}

} // namespace

class TestEffectsCsp : public QObject {
    Q_OBJECT

private slots:
    void liquidShapesBlend()
    {
        QImage src = solidImage(120, 80);
        {
            QPainter p(&src);
            p.setPen(Qt::NoPen);
            p.setBrush(Qt::red);
            p.drawEllipse(QPointF(38, 40), 20., 20.);
            p.setBrush(Qt::blue);
            p.drawEllipse(QPointF(82, 40), 20., 20.);
        }
        auto effect = LayerEffect::create(LayerEffect::Type::LiquidShapes);
        QVERIFY(!effectChangesOverTime(effect));
        auto apply = [&](double scale = 1.) {
            auto result = src;
            Renderer::applyEffect(result, effect, scale, 0);
            return result;
        };
        const auto joined = apply();
        QCOMPARE(alphaAt(src, 60, 40), 0);
        const auto bridge = joined.pixelColor(60, 40);
        QVERIFY(bridge.alpha() > 220);
        QVERIFY(bridge.red() > 60 && bridge.blue() > 60);
        QCOMPARE(bridge.green(), 0);
        QCOMPARE(alphaAt(joined, 60, 10), 0);
        QCOMPARE(apply(), joined);
        effect.params["threshold"] = .85;
        QCOMPARE(alphaAt(apply(), 60, 40), 0);
        effect.params["threshold"] = .38;
        effect.params["softness"] = 0.;
        const auto hard = apply();
        effect.params["softness"] = .5;
        const auto soft = apply();
        QVERIFY(soft != hard);
        for (int y = 0; y < soft.height(); ++y) {
            for (int x = 0; x < soft.width(); ++x) {
                const QRgb c = soft.pixel(x, y);
                QVERIFY(qRed(c) <= qAlpha(c) && qGreen(c) <= qAlpha(c) && qBlue(c) <= qAlpha(c));
                QVERIFY(alphaAt(hard, x, y) == 0 || alphaAt(hard, x, y) == 255);
            }
        }
        effect.params["radius"] = 0.;
        QCOMPARE(apply(), src);
    }

    void liquidShapesAnimatedGroup()
    {
        Document doc;
        smallCamera(doc);
        auto *group = doc.addLayer(LayerType::Group);
        const auto uid = group->uid;
        auto *left = solidLayer(doc, { -42, -20, 40, 40 }, Qt::red, uid);
        auto *right = solidLayer(doc, { 2, -20, 40, 40 }, Qt::blue, uid);
        right->transform.channel(Channel::PosX).setKey(0, 0.);
        right->transform.channel(Channel::PosX).setKey(4, 30.);
        doc.setCurrentLayer(uid);
        doc.undoStack()->clear();
        const auto original = frame(doc);
        QCOMPARE(at(original, 0, 0).alpha(), 0);
        for (const auto &cmd : CommandRegistry::commands())
            if (cmd.id == "layer.effect.liquidShapes")
                cmd.run(AppContext { &doc });
        QCOMPARE(doc.undoStack()->count(), 1);
        const auto joined = frame(doc);
        QVERIFY(at(joined, 0, 0).alpha() > 220);
        QCOMPARE(at(frame(doc, 4), 15, 0).alpha(), 0);
        QVERIFY(alphaAt(Renderer::renderFrame(doc.scene(), 0, 2., true), 200, 100) > 220);
        doc.undoStack()->undo();
        QCOMPARE(frame(doc), original);
        doc.undoStack()->redo();
        QCOMPARE(frame(doc), joined);
        const auto copy = io::sceneFromJson(io::sceneToJson(doc.scene()));
        QVERIFY(copy && copy->findLayer(uid));
        QCOMPARE(copy->findLayer(uid)->effects.first().type, LayerEffect::Type::LiquidShapes);
        QCOMPARE(Renderer::renderFrame(*copy, 0, 1., true).convertToFormat(QImage::Format_ARGB32),
            joined);
        group->effects.first().enabled = false;
        QCOMPARE(frame(doc), original);
        QCOMPARE(left->drawingAt(0)->layer(ArtLayer::Colour).bitmap.size(), QSize(40, 40));
    }

    void liquidShapesVectorArt()
    {
        Document doc;
        smallCamera(doc);
        auto *l = vectorLayer(doc, swatch(doc, 1), swatch(doc, 1));
        auto &art = l->drawingAt(0)->layer(ArtLayer::Colour);
        auto other = art.fills.first();
        other.uid = newUid();
        other.path.translate(64, 0);
        art.fills.push_back(other);
        QCOMPARE(at(frame(doc), -18, -20).alpha(), 0);
        l->effects.append(LayerEffect::create(LayerEffect::Type::LiquidShapes));
        QVERIFY(at(frame(doc), -18, -20).alpha() > 220);
        QCOMPARE(art.fills.size(), 2);
        QVERIFY(art.bitmap.isNull());
    }

    // The Effects panel's "Add effect" menu offers every effect type.
    void addEffectMenuListsEveryEffect()
    {
        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        std::unique_ptr<QWidget> panel;
        for (const PanelInfo &p : PanelRegistry::panels())
            if (p.id == QLatin1String("effects"))
                panel.reset(p.create(ctx, nullptr));
        QVERIFY(panel);
        QMenu *menu = nullptr;
        for (QToolButton *b : panel->findChildren<QToolButton *>())
            if (b->text() == QCoreApplication::translate("wp::EffectsPanel", "Add effect") || b->text() == QStringLiteral("Add effect"))
                menu = b->menu();
        QVERIFY(menu);
        QStringList offered;
        std::function<void(QMenu *)> collect = [&](QMenu *m) {
            for (QAction *a : m->actions()) {
                if (a->menu())
                    collect(a->menu());
                else
                    offered << a->text();
            }
        };
        collect(menu);
        for (LayerEffect::Type t : LayerEffect::allTypes())
            QVERIFY2(offered.contains(LayerEffect::typeName(t)), qPrintable(LayerEffect::typeName(t)));
    }

    // ---- G39: tone curve, levels, colour balance ----------------------------------
    void toneCurveMapsPixelsExactly()
    {
        const QImage src = pixelsOf({ qRgb(0, 0, 0), qRgb(51, 51, 51), qRgb(153, 153, 153), qRgb(255, 255, 255) });
        // Master curve through (0.2, 0.4) and (0.6, 0.8): 51 -> 102, 153 -> 204.
        QImage out = applyFx(src, LayerEffect::Type::ToneCurve,
            { { "master", curve({ { 0, 0 }, { 0.2, 0.4 }, { 0.6, 0.8 }, { 1, 1 } }) } });
        QCOMPARE(qRed(out.pixel(0, 0)), 0);
        QVERIFY(near(qRed(out.pixel(1, 0)), 102));
        QVERIFY(near(qGreen(out.pixel(2, 0)), 204));
        QVERIFY(near(qBlue(out.pixel(2, 0)), 204));
        QCOMPARE(qRed(out.pixel(3, 0)), 255);

        // A red curve changes only red; (0.2, 0.6) maps 51 to 153.
        out = applyFx(src, LayerEffect::Type::ToneCurve,
            { { "red", curve({ { 0, 0 }, { 0.2, 0.6 }, { 1, 1 } }) } });
        QVERIFY(near(qRed(out.pixel(1, 0)), 153));
        QCOMPARE(qGreen(out.pixel(1, 0)), 51);
        QCOMPARE(qBlue(out.pixel(1, 0)), 51);

        // Master after channel: both at once.
        out = applyFx(src, LayerEffect::Type::ToneCurve,
            { { "red", curve({ { 0, 0 }, { 0.2, 0.2 }, { 0.6, 0.4 }, { 1, 1 } }) },
                { "master", curve({ { 0, 0 }, { 0.4, 0.2 }, { 1, 1 } }) } });
        QVERIFY(near(qRed(out.pixel(2, 0)), 51)); // 0.6 -> 0.4 -> 0.2
        QVERIFY(qGreen(out.pixel(2, 0)) > 90 && qGreen(out.pixel(2, 0)) < 150); // Master only: 153 -> ~0.47
    }

    void toneCurveKeepsAlphaAndColour()
    {
        // 50 % transparent mid grey: premultiplied (64, 64, 64, 128) = straight 128.
        QImage src = pixelsOf({ qPremultiply(qRgba(100, 100, 100, 128)) });
        const QImage out = applyFx(src, LayerEffect::Type::ToneCurve,
            { { "master", curve({ { 0, 0 }, { 100 / 255.0, 200 / 255.0 }, { 1, 1 } }) } });
        const QRgb s = qUnpremultiply(out.pixel(0, 0));
        QCOMPARE(qAlpha(out.pixel(0, 0)), 128);
        QVERIFY(near(qRed(s), 200, 3)); // Premultiplied rounding
    }

    void levelsMapsPixelsExactly()
    {
        const QImage src = pixelsOf({ qRgb(51, 100, 200), qRgb(153, 153, 153), qRgb(0, 0, 0), qRgb(255, 255, 255) });
        // Input black 51: 51 -> 0, 153 -> (153 - 51) / 204 = 0.5 -> 128.
        QImage out = applyFx(src, LayerEffect::Type::Levels, { { "inBlack", 51.0 } });
        QCOMPARE(qRed(out.pixel(0, 0)), 0);
        QVERIFY(near(qRed(out.pixel(1, 0)), 128));
        QCOMPARE(qRed(out.pixel(3, 0)), 255);
        // Gamma 2: 0.5 -> sqrt(0.5) = 0.7071 -> 180.
        out = applyFx(src, LayerEffect::Type::Levels, { { "inBlack", 51.0 }, { "gamma", 2.0 } });
        QVERIFY(near(qRed(out.pixel(1, 0)), 180));
        // Output range 100..200.
        out = applyFx(src, LayerEffect::Type::Levels, { { "outBlack", 100.0 }, { "outWhite", 200.0 } });
        QCOMPARE(qRed(out.pixel(2, 0)), 100);
        QCOMPARE(qRed(out.pixel(3, 0)), 200);
        // Input white 102 clips: 153 -> 255; 51 -> 0.5 -> 128.
        out = applyFx(src, LayerEffect::Type::Levels, { { "inWhite", 102.0 } });
        QCOMPARE(qRed(out.pixel(1, 0)), 255);
        QVERIFY(near(qRed(out.pixel(0, 0)), 128));
        // One channel only (red = 1): green and blue are untouched.
        out = applyFx(src, LayerEffect::Type::Levels, { { "channel", 1 }, { "inBlack", 51.0 } });
        QCOMPARE(qRed(out.pixel(0, 0)), 0);
        QCOMPARE(qGreen(out.pixel(0, 0)), 100);
        QCOMPARE(qBlue(out.pixel(0, 0)), 200);
    }

    void colourBalanceMovesTheRightRange()
    {
        const QImage src = pixelsOf({ qRgb(128, 128, 128), qRgb(0, 0, 0), qRgb(255, 255, 255) });
        // Midtones +50 cyan-red at value 128 (0.50196): full midtone weight 0.7, so
        // red = 0.50196 + 0.5 * 0.7 = 0.85196 -> 217.
        QImage out = applyFx(src, LayerEffect::Type::ColorBalance,
            { { "midtonesCR", 50.0 }, { "preserveLuminosity", false } });
        QVERIFY(near(qRed(out.pixel(0, 0)), 217));
        QCOMPARE(qGreen(out.pixel(0, 0)), 128);
        QCOMPARE(qBlue(out.pixel(0, 0)), 128);
        // Black and white are outside the midtone range.
        QCOMPARE(qRed(out.pixel(1, 0)), 0);
        QCOMPARE(qRed(out.pixel(2, 0)), 255);
        // Shadows +100 red lifts black to 0.7 (179); highlights -100 pulls white to 0.3 (77).
        out = applyFx(src, LayerEffect::Type::ColorBalance,
            { { "shadowsCR", 100.0 }, { "highlightsCR", -100.0 }, { "preserveLuminosity", false } });
        QVERIFY(near(qRed(out.pixel(1, 0)), 179));
        QVERIFY(near(qRed(out.pixel(2, 0)), 77));
        QCOMPARE(qGreen(out.pixel(1, 0)), 0);
        QCOMPARE(qGreen(out.pixel(2, 0)), 255);
        // Yellow-blue and magenta-green act on blue and green.
        out = applyFx(src, LayerEffect::Type::ColorBalance,
            { { "midtonesMG", -50.0 }, { "midtonesYB", 50.0 }, { "preserveLuminosity", false } });
        QVERIFY(near(qGreen(out.pixel(0, 0)), 128 - 89)); // 0.50196 - 0.35 = 0.15196 -> 39
        QVERIFY(near(qBlue(out.pixel(0, 0)), 217));
    }

    void colourBalancePreservesLuminosity()
    {
        const QImage src = pixelsOf({ qRgb(128, 128, 128), qRgb(60, 120, 200) });
        auto lightness = [](QRgb c) {
            const int hi = std::max({ qRed(c), qGreen(c), qBlue(c) });
            const int lo = std::min({ qRed(c), qGreen(c), qBlue(c) });
            return (hi + lo) / 2.0;
        };
        for (bool preserve : { false, true }) {
            const QImage out = applyFx(src, LayerEffect::Type::ColorBalance,
                { { "midtonesCR", 60.0 }, { "midtonesYB", -40.0 }, { "preserveLuminosity", preserve } });
            const double before = lightness(src.pixel(0, 0));
            const double after = lightness(out.pixel(0, 0));
            if (preserve)
                QVERIFY(std::abs(after - before) <= 1.5);
            else
                QVERIFY(std::abs(after - before) > 10.0);
            QVERIFY(qRed(out.pixel(0, 0)) > qBlue(out.pixel(0, 0))); // Still tinted red
        }
    }

    void curveAndLayerParamsRoundTripInFiles()
    {
        Document doc;
        Layer *a = doc.addLayer(LayerType::Drawing, QStringLiteral("a"));
        Layer *matte = doc.addLayer(LayerType::Drawing, QStringLiteral("m"));
        const ColorId from = swatch(doc, 0), to = swatch(doc, 1);
        LayerEffect curveFx = LayerEffect::create(LayerEffect::Type::ToneCurve);
        curveFx.params["master"] = curve({ { 0, 0 }, { 0.25, 0.4 }, { 0.75, 0.7 }, { 1, 1 } });
        LayerEffect matteFx = LayerEffect::create(LayerEffect::Type::MatteTone);
        matteFx.params["matte"] = layerRefToString(matte->uid);
        matteFx.params["mode"] = 1;
        matteFx.params["softness"] = 7.5;
        LayerEffect overrideFx = LayerEffect::create(LayerEffect::Type::ColourOverride);
        overrideFx.params["pairs"] = colorOverridesToVariant({ { from, to, QColor() },
            { to, 0, QColor(10, 20, 30, 200) } });
        overrideFx.params["tolerance"] = 5.0;
        a->effects = { curveFx, matteFx, overrideFx,
            LayerEffect::create(LayerEffect::Type::Levels), LayerEffect::create(LayerEffect::Type::SpinBlur),
            LayerEffect::create(LayerEffect::Type::RadialBlur),
            LayerEffect::create(LayerEffect::Type::ColorBalance) };

        const QJsonObject json = io::layerToJson(*a);
        const std::unique_ptr<Layer> back = io::layerFromJson(json);
        QVERIFY(back);
        QCOMPARE(back->effects.size(), a->effects.size());
        for (int i = 0; i < a->effects.size(); ++i)
            QCOMPARE(int(back->effects[i].type), int(a->effects[i].type));
        const ResponseCurve c = curveFromVariant(back->effects[0].params.value("master"));
        QCOMPARE(c, curveFromVariant(curveFx.params.value("master")));
        QCOMPARE(c.points().size(), qsizetype(4));
        QCOMPARE(matteLayerOf(back->effects[1]), matte->uid);
        QCOMPARE(back->effects[1].params.value("mode").toInt(), 1);
        QCOMPARE(back->effects[1].params.value("softness").toDouble(), 7.5);
        const QVector<ColorOverridePair> pairs
            = colorOverridesFromVariant(back->effects[2].params.value("pairs"));
        QCOMPARE(pairs.size(), qsizetype(2));
        QCOMPARE(pairs[0].from, from);
        QCOMPARE(pairs[0].toId, to);
        QCOMPARE(pairs[1].toId, ColorId(0));
        QCOMPARE(pairs[1].toColor, QColor(10, 20, 30, 200));
        QCOMPARE(back->effects[2].params.value("tolerance").toDouble(), 5.0);

        // Through a whole scene, with the new ParamSpec kinds declared for the UI.
        const std::unique_ptr<Scene> scene = io::sceneFromJson(io::sceneToJson(doc.scene()));
        QVERIFY(scene);
        const auto kinds = [](LayerEffect::Type t) {
            QSet<int> k;
            for (const ParamSpec &s : LayerEffect::paramSpecs(t))
                k.insert(int(s.kind));
            return k;
        };
        QVERIFY(kinds(LayerEffect::Type::ToneCurve).contains(int(ParamSpec::Kind::Curve)));
        QVERIFY(kinds(LayerEffect::Type::MatteTone).contains(int(ParamSpec::Kind::Layer)));
        QVERIFY(kinds(LayerEffect::Type::ColourOverride).contains(int(ParamSpec::Kind::ColorMap)));
    }

    // ---- G54: radial and spin blur ------------------------------------------------
    void radialBlurSpreadsAlongTheRayAndKeepsTheCentreSharp()
    {
        const QTransform origin = QTransform::fromTranslate(50, 50); // Stage (0,0) = pixel (50,50)
        // A dot 30 px right of the centre.
        QImage out = applyFx(dotImage(101, 101, QPointF(80, 50), 2.0), LayerEffect::Type::RadialBlur,
            { { "amount", 40.0 }, { "quality", 2 } }, &origin);
        const int onDot = alphaAt(out, 80, 50);
        QVERIFY(onDot > 40 && onDot < 200); // Smeared: the dot is weaker...
        QVERIFY(alphaAt(out, 86, 50) > 40); // ...and spread outwards
        QVERIFY(alphaAt(out, 76, 50) > 40); // ...and inwards
        QCOMPARE(alphaAt(out, 80, 58), 0); // Not sideways
        QCOMPARE(alphaAt(out, 80, 42), 0);

        // A dot at the centre does not move at all.
        out = applyFx(dotImage(101, 101, QPointF(50.5, 50.5), 3.0), LayerEffect::Type::RadialBlur,
            { { "amount", 60.0 }, { "quality", 2 } }, &origin);
        QCOMPARE(alphaAt(out, 50, 50), 255);
        QVERIFY(alphaAt(out, 51, 50) >= 250);
        QCOMPARE(alphaAt(out, 50, 58), 0);
        QCOMPARE(alphaAt(out, 58, 50), 0);

        // Zero amount changes nothing; the centre follows the effect's centre params.
        const QImage dot = dotImage(101, 101, QPointF(80, 50), 2.0);
        QCOMPARE(applyFx(dot, LayerEffect::Type::RadialBlur, { { "amount", 0.0 } }, &origin), dot);
        QTransform plain = QTransform::fromTranslate(50, 50);
        out = applyFx(dotImage(101, 101, QPointF(80, 70), 2.0), LayerEffect::Type::RadialBlur,
            { { "centerX", 30.0 }, { "centerY", 20.0 }, { "amount", 80.0 }, { "quality", 2 } },
            &plain); // Centre = the dot itself: stays sharp
        QVERIFY(alphaAt(out, 80, 70) >= 250);
    }

    void spinBlurSpreadsAlongTheArc()
    {
        const QTransform origin = QTransform::fromTranslate(50, 50);
        QImage out = applyFx(dotImage(101, 101, QPointF(80, 50), 2.0), LayerEffect::Type::SpinBlur,
            { { "angle", 60.0 }, { "quality", 2 } }, &origin);
        // Along the arc at radius 30: up and down from the dot...
        QVERIFY(alphaAt(out, 80, 56) > 8);
        QVERIFY(alphaAt(out, 79, 44) > 8);
        QVERIFY(alphaAt(out, 77, 62) > 0 || alphaAt(out, 78, 62) > 0);
        // ...but not radially.
        QCOMPARE(alphaAt(out, 87, 50), 0);
        QCOMPARE(alphaAt(out, 70, 50), 0);
        // A centred dot is unchanged by spinning.
        out = applyFx(dotImage(101, 101, QPointF(50.5, 50.5), 3.0), LayerEffect::Type::SpinBlur,
            { { "angle", 120.0 }, { "quality", 2 } }, &origin);
        QCOMPARE(alphaAt(out, 50, 50), 255);
        QCOMPARE(alphaAt(out, 53, 50) > 0, alphaAt(out, 50, 53) > 0);
    }

    void blurSampleCountIsBoundedAndAreaSized()
    {
        // A strong blur on a large image must stay cheap: the cost is capped at
        // 48 samples per pixel (quality "best"). Check it simply finishes and
        // that a huge amount leaves a sane (non-black, bounded) image.
        QImage big = dotImage(512, 512, QPointF(400, 256), 20.0);
        const QTransform origin = QTransform::fromTranslate(256, 256);
        QElapsedTimer timer;
        timer.start();
        const QImage out = applyFx(big, LayerEffect::Type::RadialBlur,
            { { "amount", 100.0 }, { "quality", 2 } }, &origin);
        QVERIFY(timer.elapsed() < 20000);
        int maxAlpha = 0;
        for (int y = 0; y < out.height(); y += 8)
            for (int x = 0; x < out.width(); x += 8)
                maxAlpha = std::max(maxAlpha, alphaAt(out, x, y));
        QVERIFY(maxAlpha > 0 && maxAlpha < 255);
    }

    void radialBlurWorksAsALayerEffectWithStageCentre()
    {
        Document doc;
        smallCamera(doc);
        // A small square at stage (40, 0); radial blur centred on the stage origin.
        Layer *l = solidLayer(doc, QRectF(36, -4, 8, 8), Qt::white);
        LayerEffect e = LayerEffect::create(LayerEffect::Type::RadialBlur);
        e.params["amount"] = 50.0;
        e.params["quality"] = 2;
        l->effects = { e };
        doc.notifyLayersChanged();
        QImage img = frame(doc);
        QVERIFY(at(img, 40, 0).alpha() < 255);
        QVERIFY(at(img, 40, 0).alpha() > 0);
        QVERIFY(at(img, 50, 0).alpha() > 0); // Spread outwards along x
        QCOMPARE(at(img, 40, 20).alpha(), 0); // Not sideways
        // Moving the centre onto the square keeps it sharp.
        l->effects[0].params["centerX"] = 40.0;
        img = frame(doc);
        QCOMPARE(at(img, 40, 0).alpha(), 255);
    }

    // ---- G118: matte tone and highlight -------------------------------------------
    void matteToneDarkensInsideTheMatteAndOwnAlpha()
    {
        Document doc;
        smallCamera(doc);
        Layer *matte = solidLayer(doc, QRectF(0, -30, 60, 60), Qt::black);
        matte->visible = false; // Usually hidden
        Layer *a = solidLayer(doc, QRectF(-50, -20, 100, 40), Qt::white);
        LayerEffect e = LayerEffect::create(LayerEffect::Type::MatteTone);
        e.params["matte"] = layerRefToString(matte->uid);
        e.params["color"] = QColor(128, 128, 128);
        a->effects = { e };
        doc.notifyLayersChanged();
        const QImage img = frame(doc);
        QCOMPARE(at(img, -25, 0), QColor(255, 255, 255)); // Outside the matte
        QVERIFY(near(at(img, 25, 0).red(), 128));
        QVERIFY(near(at(img, 25, 0).green(), 128));
        QCOMPARE(at(img, 25, 0).alpha(), 255);
        QCOMPARE(at(img, 25, 25).alpha(), 0); // Inside the matte, outside the layer: nothing
        QCOMPARE(at(img, 55, 0).alpha(), 0); // The hidden matte itself is not drawn

        // Opacity scales the effect: 50 % between 255 and 128.
        a->effects[0].params["opacity"] = 0.5;
        QVERIFY(near(at(frame(doc), 25, 0).red(), 192, 1));

        // Disabled or unset matte: the layer is untouched.
        a->effects[0].enabled = false;
        QCOMPARE(at(frame(doc), 25, 0), QColor(255, 255, 255));
        a->effects[0].enabled = true;
        a->effects[0].params["matte"] = QString();
        QCOMPARE(at(frame(doc), 25, 0), QColor(255, 255, 255));
    }

    void matteHighlightLightensAndSoftnessBlurs()
    {
        Document doc;
        smallCamera(doc);
        Layer *matte = solidLayer(doc, QRectF(0, -30, 60, 60), Qt::black);
        matte->visible = false;
        Layer *a = solidLayer(doc, QRectF(-50, -20, 100, 40), QColor(100, 100, 100));
        LayerEffect e = LayerEffect::create(LayerEffect::Type::MatteTone);
        e.params["matte"] = layerRefToString(matte->uid);
        e.params["mode"] = 1; // Highlight
        e.params["color"] = QColor(255, 255, 255);
        e.params["opacity"] = 0.5;
        a->effects = { e };
        doc.notifyLayersChanged();
        // c + 0.5 * 1 * (1 - c) = 100 + 0.5 * 155 = 177.5
        QVERIFY(near(at(frame(doc), 25, 0).red(), 178, 1));
        QCOMPARE(at(frame(doc), -25, 0).red(), 100);
        QCOMPARE(at(frame(doc), 25, 0).alpha(), 255);

        // Softness: a hard edge becomes a ramp (bokashi) across the matte edge.
        a->effects[0].params["opacity"] = 1.0;
        a->effects[0].params["color"] = QColor(255, 255, 255);
        QCOMPARE(at(frame(doc), 1, 0).red(), 255);
        QCOMPARE(at(frame(doc), -1, 0).red(), 100);
        a->effects[0].params["softness"] = 14.0;
        const QImage soft = frame(doc);
        QVERIFY(at(soft, -1, 0).red() > 100 && at(soft, -1, 0).red() < 255);
        QVERIFY(at(soft, 1, 0).red() > 100 && at(soft, 1, 0).red() < 255);
        QVERIFY(at(soft, -1, 0).red() < at(soft, 6, 0).red());
        QCOMPARE(at(soft, 30, 0).red(), 255); // Deep inside: full
        QCOMPARE(at(soft, -30, 0).red(), 100); // Far outside: none
    }

    void matteFollowsTheMatteLayerOverTime()
    {
        Document doc;
        smallCamera(doc);
        doc.scene().frameCount = 24;
        Layer *matte = solidLayer(doc, QRectF(0, -30, 60, 60), Qt::black);
        matte->visible = false;
        // A second drawing for frames 12.. that covers the left side instead.
        const QString second = doc.createDrawing(matte->uid, 12);
        doc.exposeDrawing(matte->uid, 12, 23, second);
        BitmapCanvas &b = matte->findDrawing(second)->layer(ArtLayer::Colour).bitmap;
        b.setImage(QImage(60, 60, QImage::Format_ARGB32_Premultiplied));
        b.edit().fill(Qt::black);
        b.origin = QPointF(-60, -30);
        b.scale = 1.0;
        Layer *a = solidLayer(doc, QRectF(-50, -20, 100, 40), Qt::white);
        LayerEffect e = LayerEffect::create(LayerEffect::Type::MatteTone);
        e.params["matte"] = layerRefToString(matte->uid);
        e.params["color"] = QColor(0, 0, 0);
        a->effects = { e };
        doc.notifyLayersChanged();
        QCOMPARE(at(frame(doc, 0), 25, 0).red(), 0);
        QCOMPARE(at(frame(doc, 0), -25, 0).red(), 255);
        QCOMPARE(at(frame(doc, 15), 25, 0).red(), 255);
        QCOMPARE(at(frame(doc, 15), -25, 0).red(), 0);
        // The matte may itself have a matte effect; a cycle must not hang.
        LayerEffect back = LayerEffect::create(LayerEffect::Type::MatteTone);
        back.params["matte"] = layerRefToString(a->uid);
        matte->effects = { back };
        doc.notifyLayersChanged();
        QCOMPARE(at(frame(doc, 0), -25, 0).red(), 255);
    }

    void cachesNeverSplitOrCacheAMatteLayerApart()
    {
        CanvasView::setCacheVerification(true);
        auto off = qScopeGuard([] { CanvasView::setCacheVerification(false); });
        const int before = CanvasView::cacheMismatches();
        Document doc;
        smallCamera(doc);
        doc.scene().frameCount = 40;
        QVector<Layer *> layers;
        for (int i = 0; i < 20; ++i)
            layers << solidLayer(doc, QRectF(-90 + i * 8, -40 + (i % 5) * 12, 40, 30),
                QColor::fromHsv((i * 41) % 360, 200, 220));
        Layer *matte = layers[4];
        matte->visible = false;
        Layer *consumer = layers[12];
        LayerEffect e = LayerEffect::create(LayerEffect::Type::MatteTone);
        e.params["matte"] = layerRefToString(matte->uid);
        e.params["color"] = QColor(0, 0, 0);
        consumer->effects = { e };
        doc.notifyLayersChanged();

        // The consumer is never cached with the layers around it.
        LayerRunCache probe;
        bool seen = false;
        for (const LayerRunCache::Leaf &leaf : probe.leaves(doc)) {
            if (leaf.layer == consumer) {
                seen = true;
                QVERIFY(!leaf.cacheable);
            }
        }
        QVERIFY(seen);
        QVERIFY(layerReadsOtherLayers(*consumer));
        QVERIFY(!layerReadsOtherLayers(*matte));
        QVERIFY(!Renderer::canRenderInBands(doc.scene(), Renderer::Options()));

        CanvasView canvas(&doc);
        canvas.resize(600, 400);
        // Make the matte cover the consumer's area, so editing it changes the picture.
        auto paintMatte = [&](const QColor &c, const QRectF &r) {
            Drawing d = *matte->drawingAt(0);
            BitmapCanvas &b = d.layer(ArtLayer::Colour).bitmap;
            b.setImage(QImage(r.size().toSize(), QImage::Format_ARGB32_Premultiplied));
            b.edit().fill(c);
            b.origin = r.topLeft();
            doc.setDrawing(matte->uid, d, QStringLiteral("Edit matte"));
        };
        paintMatte(Qt::black, QRectF(-20, -50, 100, 100));
        for (Layer *current : { layers[3], consumer, matte, layers[18], layers[0], layers[13] }) {
            doc.setCurrentLayer(current->uid);
            (void)canvas.grab();
        }
        // Edit the matte while other layers are current, grabbing in between.
        for (Layer *current : { layers[18], consumer, matte, layers[2], matte, layers[6] }) {
            doc.setCurrentLayer(current->uid);
            (void)canvas.grab();
            paintMatte(QColor(0, 0, 0), QRectF(-60 + (current == consumer ? 10 : 0), -50, 90, 100));
            (void)canvas.grab();
            doc.undoStack()->undo();
            (void)canvas.grab();
            doc.undoStack()->redo();
            (void)canvas.grab();
        }
        // Change frames (the matte is animated by an extra drawing).
        const QString second = doc.createDrawing(matte->uid, 20);
        doc.exposeDrawing(matte->uid, 20, 39, second);
        BitmapCanvas &b = matte->findDrawing(second)->layer(ArtLayer::Colour).bitmap;
        b.setImage(QImage(30, 30, QImage::Format_ARGB32_Premultiplied));
        b.edit().fill(Qt::black);
        b.origin = QPointF(30, -10);
        doc.notifyLayersChanged();
        doc.setCurrentLayer(layers[18]->uid);
        for (int f : { 0, 5, 19, 20, 30, 39, 3 }) {
            doc.setCurrentFrame(f);
            (void)canvas.grab();
        }
        // Hide / show the matte and the consumer.
        matte->visible = true;
        doc.notifyLayerChanged(matte->uid);
        (void)canvas.grab();
        matte->visible = false;
        doc.notifyLayerChanged(matte->uid);
        (void)canvas.grab();
        QCOMPARE(CanvasView::cacheMismatches(), before);
    }

    // ---- G119: colour override -------------------------------------------------------
    void colourOverrideRemapsVectorColoursWithoutEditingCels()
    {
        Document doc;
        smallCamera(doc);
        const ColorId fillId = swatch(doc, 2), strokeId = swatch(doc, 3), toId = swatch(doc, 4);
        Layer *l = vectorLayer(doc, fillId, strokeId);
        const QImage plain = frame(doc);
        QCOMPARE(at(plain, -50, -20), swatchColor(doc, 2));
        QCOMPARE(at(plain, 50, 20), swatchColor(doc, 3));

        LayerEffect e = LayerEffect::create(LayerEffect::Type::ColourOverride);
        e.params["pairs"] = QVariantList { pair(fillId, 0, QColor(10, 200, 30)), pair(strokeId, toId) };
        l->effects = { e };
        doc.notifyLayersChanged();
        QCOMPARE(at(frame(doc), -50, -20), QColor(10, 200, 30)); // Fixed colour
        QCOMPARE(at(frame(doc), 50, 20), swatchColor(doc, 4)); // Another swatch
        // The cel is untouched.
        const Drawing *d = l->drawingAt(0);
        QCOMPARE(d->layer(ArtLayer::Colour).fills.first().color, fillId);
        QCOMPARE(d->layer(ArtLayer::Line).strokes.first().color, strokeId);

        // The offscreen path (another effect forces it) gives the same picture.
        const QImage direct = frame(doc);
        l->effects.push_back(LayerEffect::create(LayerEffect::Type::Levels)); // Identity
        doc.notifyLayersChanged();
        const QImage offscreen = frame(doc);
        QCOMPARE(at(offscreen, -50, -20), QColor(10, 200, 30));
        QCOMPARE(at(offscreen, 50, 20), swatchColor(doc, 4));
        QCOMPARE(at(offscreen, 0, 0), at(direct, 0, 0));

        // Disabled: back to the original colours.
        l->effects[0].enabled = false;
        QCOMPARE(at(frame(doc), -50, -20), swatchColor(doc, 2));
    }

    void colourOverrideRemapsBitmapPixelsWithTolerance()
    {
        Document doc;
        smallCamera(doc);
        const ColorId srcId = swatch(doc, 2);
        const QColor src = swatchColor(doc, 2);
        Layer *exact = solidLayer(doc, QRectF(-90, -40, 40, 40), src);
        const QColor near3(std::min(255, src.red() + 3), src.green(), src.blue());
        Layer *close = solidLayer(doc, QRectF(-40, -40, 40, 40), near3);
        Layer *other = solidLayer(doc, QRectF(10, -40, 40, 40), QColor(1, 2, 3));
        LayerEffect e = LayerEffect::create(LayerEffect::Type::ColourOverride);
        e.params["pairs"] = QVariantList { pair(srcId, 0, QColor(0, 0, 255)) };
        for (Layer *l : { exact, close, other })
            l->effects = { e };
        doc.notifyLayersChanged();
        QImage img = frame(doc);
        QCOMPARE(at(img, -70, -20), QColor(0, 0, 255));
        QCOMPARE(at(img, -20, -20), near3); // Not an exact match
        QCOMPARE(at(img, 30, -20), QColor(1, 2, 3));
        // With tolerance 4 the near colour is remapped too.
        for (Layer *l : { exact, close, other })
            l->effects[0].params["tolerance"] = 4.0;
        img = frame(doc);
        QCOMPARE(at(img, -20, -20), QColor(0, 0, 255));
        QCOMPARE(at(img, 30, -20), QColor(1, 2, 3));
        // The bitmap itself is unchanged.
        QCOMPARE(exact->drawingAt(0)->layer(ArtLayer::Colour).bitmap.image().pixelColor(5, 5), src);
    }

    void colourOverrideKeepsTheLayerCacheable()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = solidLayer(doc, QRectF(-50, -20, 100, 40), Qt::red);
        LayerEffect e = LayerEffect::create(LayerEffect::Type::ColourOverride);
        e.params["pairs"] = QVariantList { pair(swatch(doc, 2), 0, QColor(Qt::green)) };
        l->effects = { e };
        doc.notifyLayersChanged();
        LayerRunCache probe;
        for (const LayerRunCache::Leaf &leaf : probe.leaves(doc))
            if (leaf.layer == l)
                QVERIFY(leaf.cacheable);
        QVERIFY(!effectChangesOverTime(e));
        // And it does not force the serial renderer by itself.
        for (Layer *x : { l })
            x->visible = true;
        QVERIFY(Renderer::canRenderInBands(doc.scene(), Renderer::Options()));

        CanvasView::setCacheVerification(true);
        auto off = qScopeGuard([] { CanvasView::setCacheVerification(false); });
        const int before = CanvasView::cacheMismatches();
        QVector<Layer *> more;
        for (int i = 0; i < 8; ++i)
            more << solidLayer(doc, QRectF(-90 + i * 20, 10, 15, 15), QColor::fromHsv(i * 40, 200, 200));
        more[3]->effects = { e };
        doc.notifyLayersChanged();
        CanvasView canvas(&doc);
        canvas.resize(500, 300);
        (void)canvas.grab();
        doc.setCurrentLayer(more[6]->uid);
        (void)canvas.grab();
        // Editing the pairs updates the picture (the layer's generation changes).
        doc.modifyLayer(l->uid, QStringLiteral("Edit override"), [&](Layer &x) {
            x.effects[0].params["pairs"]
                = QVariantList { pair(swatch(doc, 2), 0, QColor(Qt::blue)) };
        });
        (void)canvas.grab();
        QCOMPARE(CanvasView::cacheMismatches(), before);
    }

    // ---- G186: apply to a range of cels ---------------------------------------------
    void applyFilterBakesIntoDistinctDrawingsInTheRange()
    {
        Document doc;
        Layer *l = doc.addLayer(LayerType::Drawing);
        doc.setCurrentLayer(l->uid);
        QStringList names;
        for (int i = 0; i < 3; ++i) {
            const QString n = doc.createDrawing(l->uid, i * 2);
            doc.exposeDrawing(l->uid, i * 2, i * 2 + 1, n);
            BitmapCanvas &b = l->findDrawing(n)->layer(ArtLayer::Colour).bitmap;
            b.setImage(solidImage(20, 20, qRgba(255, 255, 255, 255)));
            b.origin = QPointF(0, 0);
            b.scale = 1.0;
            names << n;
        }
        const int undoBefore = doc.undoStack()->index();
        LayerEffect e = LayerEffect::create(LayerEffect::Type::Levels);
        e.params["outBlack"] = 100.0;
        e.params["outWhite"] = 100.0; // Every colour becomes 100
        // Frames 1..2 touch drawings 1 (frames 0-1) and 2 (frames 2-3), not 3.
        const CelRangeResult r = applyFilterToCels(doc, { l->uid }, 1, 2, e);
        QVERIFY(r.error.isEmpty());
        QCOMPARE(r.drawings, 2);
        QCOMPARE(r.layers, 1);
        auto red = [&](int i) {
            return qRed(l->findDrawing(names[i])->layer(ArtLayer::Colour).bitmap.image().pixel(5, 5));
        };
        QCOMPARE(red(0), 100);
        QCOMPARE(red(1), 100);
        QCOMPARE(red(2), 255);
        QCOMPARE(doc.undoStack()->index(), undoBefore + 1); // One undo step
        doc.undoStack()->undo();
        QCOMPARE(doc.undoStack()->index(), undoBefore);
        QCOMPARE(red(0), 255);
        QCOMPARE(red(1), 255);
        doc.undoStack()->redo();
        QCOMPARE(red(1), 100);

        // No range: every drawing of the layer.
        doc.undoStack()->undo();
        const CelRangeResult all = applyFilterToCels(doc, { l->uid }, -1, -1, e);
        QCOMPARE(all.drawings, 3);
        QCOMPARE(red(2), 100);

        // Blur grows the bitmap so the soft edge is not cut off.
        LayerEffect blur = LayerEffect::create(LayerEffect::Type::Blur);
        blur.params["radius"] = 6.0;
        const QRectF boundsBefore = l->findDrawing(names[0])->layer(ArtLayer::Colour).bitmap.bounds();
        applyFilterToCels(doc, { l->uid }, 0, 0, blur);
        const BitmapCanvas &bb = l->findDrawing(names[0])->layer(ArtLayer::Colour).bitmap;
        QVERIFY(bb.bounds().width() > boundsBefore.width());
        QVERIFY(bb.bounds().contains(boundsBefore));
        const QPointF outside = QPointF(-2, 10); // Just outside the old edge
        QVERIFY(qAlpha(bb.image().pixel(int(bb.toPixel(outside).x()), int(bb.toPixel(outside).y()))) > 0);

        // Non-image effects and locked layers are refused / skipped.
        QVERIFY(!applyFilterToCels(doc, { l->uid }, -1, -1,
                    LayerEffect::create(LayerEffect::Type::MatteTone)).error.isEmpty());
        l->locked = true;
        QCOMPARE(applyFilterToCels(doc, { l->uid }, -1, -1, e).drawings, 0);
    }

    void transformCelsMovesScalesAndRotatesVectorAndBitmap()
    {
        Document doc;
        Layer *l = doc.addLayer(LayerType::Drawing);
        doc.setCurrentLayer(l->uid);
        const QString n = doc.createDrawing(l->uid, 0);
        doc.exposeDrawing(l->uid, 0, 3, n);
        const QString n2 = doc.createDrawing(l->uid, 4);
        Drawing *d = l->findDrawing(n);
        VectorStroke s;
        s.points = { StrokePoint { QPointF(10, 0), 1, 0, 0 }, StrokePoint { QPointF(30, 0), 1, 0, 0 } };
        s.width = 4;
        d->layer(ArtLayer::Line).strokes.push_back(s);
        FillRegion f;
        f.path.addRect(QRectF(0, 0, 10, 10));
        d->layer(ArtLayer::Colour).fills.push_back(f);
        BitmapCanvas &bm = d->layer(ArtLayer::Colour).bitmap;
        bm.setImage(solidImage(10, 10, qRgba(255, 0, 0, 255)));
        bm.origin = QPointF(10, -5); // Covers (10..20, -5..5)
        bm.scale = 1.0;
        l->findDrawing(n2)->layer(ArtLayer::Line).strokes.push_back(s);
        const int undoBefore = doc.undoStack()->index();

        // Offset: everything moves, pixels are kept.
        CelTransform t;
        t.offset = QPointF(5, 7);
        CelRangeResult r = transformCels(doc, { l->uid }, 0, 3, t);
        QCOMPARE(r.drawings, 1);
        QCOMPARE(doc.undoStack()->index(), undoBefore + 1);
        d = l->findDrawing(n);
        QCOMPARE(d->layer(ArtLayer::Line).strokes[0].points[0].pos, QPointF(15, 7));
        QCOMPARE(d->layer(ArtLayer::Colour).fills[0].path.boundingRect(), QRectF(5, 7, 10, 10));
        QCOMPARE(d->layer(ArtLayer::Colour).bitmap.origin, QPointF(15, 2));
        QCOMPARE(l->findDrawing(n2)->layer(ArtLayer::Line).strokes[0].points[0].pos, QPointF(10, 0)); // Outside the range
        doc.undoStack()->undo();
        d = l->findDrawing(n);
        QCOMPARE(d->layer(ArtLayer::Line).strokes[0].points[0].pos, QPointF(10, 0));

        // Uniform scale x2: strokes get twice as wide; the bitmap keeps its pixels.
        t = {};
        t.scaleX = t.scaleY = 2.0;
        transformCels(doc, { l->uid }, -1, -1, t);
        d = l->findDrawing(n);
        QCOMPARE(d->layer(ArtLayer::Line).strokes[0].points[1].pos, QPointF(60, 0));
        QCOMPARE(d->layer(ArtLayer::Line).strokes[0].width, 8.0f);
        QCOMPARE(d->layer(ArtLayer::Colour).bitmap.scale, 2.0);
        QCOMPARE(d->layer(ArtLayer::Colour).bitmap.size(), QSize(10, 10));
        QCOMPARE(d->layer(ArtLayer::Colour).bitmap.bounds(), QRectF(20, -10, 20, 20));
        doc.undoStack()->undo();

        // Rotation by 90 degrees about the (0, 0) pivot: (x, y) -> (-y, x). The
        // bitmap is resampled: the square at x 10..20, y -5..5 lands at x -5..5, y 10..20.
        t = {};
        t.rotation = 90.0;
        transformCels(doc, { l->uid }, 0, 0, t);
        d = l->findDrawing(n);
        const QPointF p0 = d->layer(ArtLayer::Line).strokes[0].points[0].pos;
        QVERIFY(std::abs(p0.x()) < 1e-6 && std::abs(p0.y() - 10) < 1e-6);
        const BitmapCanvas &b = d->layer(ArtLayer::Colour).bitmap;
        QVERIFY(std::abs(b.bounds().center().x()) < 1.0);
        QVERIFY(std::abs(b.bounds().center().y() - 15) < 1.0);
        const QPointF px = b.toPixel(QPointF(0, 15));
        QCOMPARE(qAlpha(b.image().pixel(int(px.x()), int(px.y()))), 255);
        QCOMPARE(qRed(b.image().pixel(int(px.x()), int(px.y()))), 255);
        const QPointF away = b.toPixel(QPointF(15, 0)); // Where the square was
        QVERIFY(away.x() < 0 || away.y() < 0 || away.x() >= b.width() || away.y() >= b.height()
            || qAlpha(b.image().pixel(int(away.x()), int(away.y()))) == 0);
        doc.undoStack()->undo();

        // Locked layers are skipped.
        l->locked = true;
        t = {};
        t.offset = QPointF(1, 1);
        QCOMPARE(transformCels(doc, { l->uid }, -1, -1, t).drawings, 0);
        // Identity does nothing.
        l->locked = false;
        QCOMPARE(transformCels(doc, { l->uid }, -1, -1, CelTransform()).drawings, 0);
    }

    void celTransformAppliesOffsetAfterScaleAndRotation()
    {
        CelTransform t;
        t.scaleX = t.scaleY = 2.0;
        t.offset = QPointF(5, 7);
        QPointF m = t.matrix(QPointF(0, 0)).map(QPointF(10, 0));
        QVERIFY(std::abs(m.x() - 25) < 1e-9 && std::abs(m.y() - 7) < 1e-9);
        // The pivot scales about itself, then moves by exactly the offset.
        m = t.matrix(QPointF(3, 4)).map(QPointF(3, 4));
        QVERIFY(std::abs(m.x() - 8) < 1e-9 && std::abs(m.y() - 11) < 1e-9);
        CelTransform r;
        r.rotation = 90.0;
        r.offset = QPointF(5, 7);
        m = r.matrix(QPointF(0, 0)).map(QPointF(10, 0));
        QVERIFY(std::abs(m.x() - 5) < 1e-9 && std::abs(m.y() - 17) < 1e-9);

        Document doc;
        Layer *l = doc.addLayer(LayerType::Drawing);
        doc.setCurrentLayer(l->uid);
        l->artMode.fill(ArtMode::Vector);
        const QString n = doc.createDrawing(l->uid, 0);
        doc.exposeDrawing(l->uid, 0, 0, n);
        VectorStroke s;
        s.points = { StrokePoint { QPointF(10, 0), 1, 0, 0 }, StrokePoint { QPointF(30, 0), 1, 0, 0 } };
        s.width = 4;
        l->findDrawing(n)->layer(ArtLayer::Line).strokes.push_back(s);
        QCOMPARE(transformCels(doc, { l->uid }, 0, 0, t).drawings, 1);
        const Drawing *d = l->findDrawing(n);
        QCOMPARE(d->layer(ArtLayer::Line).strokes[0].points[0].pos, QPointF(25, 7));
        QCOMPARE(d->pivot, QPointF(5, 7));
    }

    void bakingCentreBlursKeepsContentPushedPastTheOldEdge()
    {
        for (auto type : { LayerEffect::Type::RadialBlur, LayerEffect::Type::SpinBlur }) {
            Document doc;
            Layer *l = doc.addLayer(LayerType::Drawing);
            doc.setCurrentLayer(l->uid);
            const QString n = doc.createDrawing(l->uid, 0);
            doc.exposeDrawing(l->uid, 0, 0, n);
            BitmapCanvas &b = l->findDrawing(n)->layer(ArtLayer::Colour).bitmap;
            b.setImage(solidImage(40, 40, qRgba(255, 255, 255, 255)));
            b.origin = QPointF(0, 0);
            b.scale = 1.0;
            LayerEffect e = LayerEffect::create(type);
            e.params["centerX"] = 0.0;
            e.params["centerY"] = 0.0;
            e.params["amount"] = 60.0;
            e.params["angle"] = 60.0;
            e.params["quality"] = 2;
            QCOMPARE(applyFilterToCels(doc, { l->uid }, 0, 0, e).drawings, 1);
            const BitmapCanvas &nb = l->findDrawing(n)->layer(ArtLayer::Colour).bitmap;
            QVERIFY2(nb.bounds().width() > 40 && nb.bounds().height() > 40, "bitmap must grow");
            // Content now exists beyond the old right / bottom edge.
            const QPointF past = type == LayerEffect::Type::RadialBlur ? QPointF(45, 20) : QPointF(20, 46);
            const QPointF px = nb.toPixel(past);
            QVERIFY(nb.bounds().contains(past));
            QVERIFY2(qAlpha(nb.image().pixel(int(px.x()), int(px.y()))) > 0,
                type == LayerEffect::Type::RadialBlur ? "radial" : "spin");
        }
    }

    void noChangeLeavesNoUndoEntry()
    {
        Document doc;
        Layer *l = doc.addLayer(LayerType::Drawing);
        doc.setCurrentLayer(l->uid);
        l->artMode.fill(ArtMode::Vector); // No bitmap art to filter
        const QString n = doc.createDrawing(l->uid, 0);
        doc.exposeDrawing(l->uid, 0, 3, n);
        const int count = doc.undoStack()->count();
        const int index = doc.undoStack()->index();
        LayerEffect e = LayerEffect::create(LayerEffect::Type::Levels);
        QCOMPARE(applyFilterToCels(doc, { l->uid }, -1, -1, e).drawings, 0); // No bitmaps
        CelTransform t;
        t.offset = QPointF(1, 1);
        QCOMPARE(transformCels(doc, { l->uid }, 10, 12, t).drawings, 0); // Empty range
        l->locked = true;
        QCOMPARE(transformCels(doc, { l->uid }, -1, -1, t).drawings, 0);
        QCOMPARE(applyFilterToCels(doc, { l->uid }, -1, -1, e).drawings, 0);
        QCOMPARE(doc.undoStack()->count(), count);
        QCOMPARE(doc.undoStack()->index(), index);
    }

    void matteThatContainsItsOwnerIsStableAndCycleSafe()
    {
        Document doc;
        smallCamera(doc);
        Layer *g = doc.addLayer(LayerType::Group);
        Layer *a = solidLayer(doc, QRectF(0, -20, 60, 40), Qt::white, g->uid);
        solidLayer(doc, QRectF(-60, -20, 40, 40), Qt::black, g->uid);
        LayerEffect e = LayerEffect::create(LayerEffect::Type::MatteTone);
        e.params["matte"] = layerRefToString(g->uid);
        e.params["color"] = QColor(128, 128, 128);
        a->effects = { e };
        doc.notifyLayersChanged();
        const QImage img = frame(doc);
        QVERIFY(near(at(img, 30, 0).red(), 128));
        QCOMPARE(at(img, -40, 0), QColor(0, 0, 0)); // The black sibling is untouched
        // Two layers using each other as matte terminate with a stable image.
        Layer *b = solidLayer(doc, QRectF(-50, 25, 20, 20), Qt::white);
        LayerEffect e2 = LayerEffect::create(LayerEffect::Type::MatteTone);
        e2.params["matte"] = layerRefToString(b->uid);
        a->effects = { e2 };
        LayerEffect e3 = e2;
        e3.params["matte"] = layerRefToString(a->uid);
        b->effects = { e3 };
        doc.notifyLayersChanged();
        const QImage one = frame(doc);
        QCOMPARE(frame(doc), one);
    }

    void radialBlurCentreFollowsTheRenderScale()
    {
        Document doc;
        smallCamera(doc);
        Layer *l = solidLayer(doc, QRectF(36, -4, 8, 8), Qt::white);
        LayerEffect e = LayerEffect::create(LayerEffect::Type::RadialBlur);
        e.params["amount"] = 50.0;
        e.params["quality"] = 2;
        e.params["centerX"] = 40.0;
        e.params["centerY"] = 0.0;
        l->effects = { e };
        doc.notifyLayersChanged();
        // Rendered at 2x: stage (x, y) is pixel (2x + 200, 2y + 100). The centre
        // sits on the square, so its middle stays opaque.
        QImage img = Renderer::renderFrame(doc.scene(), 0, 2.0, true).convertToFormat(QImage::Format_ARGB32);
        QCOMPARE(img.pixelColor(280, 100).alpha(), 255);
        l->effects[0].params["centerX"] = 0.0;
        img = Renderer::renderFrame(doc.scene(), 0, 2.0, true).convertToFormat(QImage::Format_ARGB32);
        QVERIFY(img.pixelColor(280, 100).alpha() < 255);
        QVERIFY(img.pixelColor(300, 100).alpha() > 0);
    }

    void commandsAreRegistered()
    {
        QStringList ids;
        for (const CommandInfo &c : CommandRegistry::commands())
            ids << c.id;
        QVERIFY(ids.contains(QStringLiteral("timeline.applyFilterToCels")));
        QVERIFY(ids.contains(QStringLiteral("timeline.transformCels")));
    }

    void paramEditorsBuildForEveryEffectAndReportEdits()
    {
        Document doc;
        Layer *a = doc.addLayer(LayerType::Drawing, QStringLiteral("a"));
        Layer *m = doc.addLayer(LayerType::Drawing, QStringLiteral("matte"));
        QVariantMap edits;
        for (LayerEffect::Type t : LayerEffect::allTypes()) {
            const LayerEffect e = LayerEffect::create(t);
            OptionsForm form;
            addEffectParamEditors(&form, LayerEffect::paramSpecs(t), e.params, &doc,
                [&](const QString &k, const QVariant &v) { edits[k] = v; });
            if (t == LayerEffect::Type::ToneCurve)
                QCOMPARE(form.findChildren<ResponseCurveEditor *>().size(), 4);
            if (t == LayerEffect::Type::MatteTone) {
                // The layer picker lists the scene's layers (and "none") and reports the uid.
                QVector<Uid> uids;
                doc.scene().forEachLayer([&](Layer *l) {
                    if (l != doc.scene().root.get())
                        uids << l->uid;
                });
                const auto combos = form.findChildren<QComboBox *>();
                QVERIFY(!combos.isEmpty());
                QComboBox *picker = combos.first(); // "matte" is the first spec
                QCOMPARE(picker->count(), int(uids.size()) + 1);
                QCOMPARE(picker->itemText(0), QObject::tr("(none)"));
                picker->setCurrentIndex(1);
                QCOMPARE(edits.value("matte").toString(), layerRefToString(uids.first()));
                QVERIFY(uids.contains(a->uid) && uids.contains(m->uid));
            }
        }
    }

    void newEffectsAreListedForTheUi()
    {
        const auto types = LayerEffect::allTypes();
        QVERIFY(types.contains(LayerEffect::Type::ToneCurve));
        QVERIFY(types.contains(LayerEffect::Type::ColourOverride));
        for (LayerEffect::Type t : types) {
            const LayerEffect e = LayerEffect::create(t);
            for (const ParamSpec &s : LayerEffect::paramSpecs(t))
                QVERIFY2(e.params.contains(s.key), qPrintable(LayerEffect::typeName(t) + "/" + s.key));
        }
        // Appended at the end: existing values keep their numbers.
        QCOMPARE(int(LayerEffect::Type::Posterize), 14);
        QCOMPARE(int(LayerEffect::Type::ToneCurve), 15);
        QCOMPARE(int(LayerEffect::Type::ColourOverride), 21);
    }
};

QTEST_MAIN(TestEffectsCsp)
#include "tst_effects_csp.moc"
