#include "core/BrushPreset.h"
#include "panels/colour/ColourHistoryPanel.h"
#include "panels/PanelRegistry.h"
#include "io/ProjectIO.h"
#include "render/Effects.h"
#include "render/PaintMath.h"
#include "render/brush/RasterBrushStroke.h"
#include "tools/inkpaint/GradientOps.h"
#include "widgets/colour/ColourEditor.h"
#include "widgets/colour/EditorWheel.h"

#include <QComboBox>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTest>
#include <QUndoStack>

using namespace wp;

class TestPaintColour : public QObject {
    Q_OBJECT
    static void setup(Document &doc)
    {
        doc.setSceneSettings(64, 48, 24, 6, Qt::white);
        doc.setCurrentArtLayer(ArtLayer::Colour);
        doc.currentLayer()->artMode[int(ArtLayer::Colour)] = ArtMode::Bitmap;
    }
    static BitmapCanvas &bitmap(Document &doc)
    {
        return doc.currentDrawing()->layer(ArtLayer::Colour).bitmap;
    }
    static QColor pixel(Document &doc, double x, double y)
    {
        const auto &b = bitmap(doc);
        return b.image().pixelColor(b.toPixel({ x, y }).toPoint());
    }
    static paint::Gradient ramp()
    {
        paint::Gradient g;
        g.from = { -20, 0 };
        g.to = { 20, 0 };
        g.stops = { { 0, Qt::red }, { .5, Qt::green }, { 1, Qt::blue } };
        return g;
    }
private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }
    void colourHistory()
    {
        ColourHistory a;
        Document doc;
        AppContext context;
        context.doc = &doc;
        ColourHistoryPanel panel(context);
        a.clear();
        a.remember(Qt::blue);
        const QColor swatch(30, 60, 110, 128);
        a.remember(swatch);
        a.remember(Qt::blue);
        QCOMPARE(a.colours().size(), 2);
        QCOMPARE(a.colours().first(), QColor(Qt::blue));
        ColourHistory b;
        QCOMPARE(b.colours(), a.colours());
        QSignalSpy chosen(&b, &ColourHistory::chosen);
        QTest::mouseClick(&b, Qt::LeftButton, { }, QPoint(4, 5));
        QCOMPARE(chosen.size(), 1);
        QCOMPARE(chosen.first().first().value<QColor>(), QColor(Qt::blue));
        QCOMPARE(panel.colors(), a.colours());
        panel.recordColor(Qt::green);
        QCOMPARE(b.colours().first(), QColor(Qt::green));
        b.clear();
        QVERIFY(panel.colors().isEmpty());
        QVERIFY(ColourHistory().colours().isEmpty());
    }
    void wheel()
    {
        EditorWheel wheel;
        wheel.resize(200, 200);
        wheel.setColor(QColor(255, 0, 0, 140));
        wheel.setHarmony(EditorWheel::Harmony::Triad);
        QCOMPARE(wheel.hues(), QVector<double>({ 0, 120, 240 }));
        wheel.setHsl(true);
        QCOMPARE(wheel.color().rgba(), QColor(255, 0, 0, 140).rgba());
        wheel.setMask(EditorWheel::Mask::Warm);
        QVERIFY(!wheel.permitted(180, .8, .3));
        QTest::mouseClick(&wheel, Qt::LeftButton, { }, QPoint(100, 184));
        QVERIFY(wheel.permitted(wheel.hues().first(), 1, .5));
        QCOMPARE(wheel.color().alpha(), 140);
        wheel.setMask(EditorWheel::Mask::Pastel);
        QTest::mouseClick(&wheel, Qt::LeftButton, { }, QPoint(148, 148));
        QVERIFY(wheel.color().hslSaturationF() <= .551);
        QVERIFY(wheel.color().lightnessF() >= .719);
        QVERIFY(!wheel.grab().isNull());
    }
    void wheelEditsGradientStop()
    {
        ColourEditor editor;
        Swatch s;
        s.id = newUid();
        s.type = Swatch::Type::LinearGradient;
        s.stops = { { 0, QColor(255, 0, 0, 160) }, { 1, Qt::blue } };
        editor.setSwatch(s);
        auto *box = editor.findChild<QComboBox *>("colourPickerMode");
        QVERIFY(box);
        box->setCurrentIndex(2);
        auto *wheel = editor.findChild<EditorWheel *>();
        QVERIFY(wheel);
        QSignalSpy finish(&editor, &ColourEditor::interactionFinished);
        QTest::keyClick(wheel, Qt::Key_Right, Qt::ShiftModifier);
        QCOMPARE(finish.size(), 1);
        QCOMPARE(editor.color().alpha(), 160);
        QVERIFY(editor.color().green() > 0);
        QCOMPARE(editor.swatch().stops.last().second, QColor(Qt::blue));
        QCOMPARE(
            editor.findChild<ColourHistory *>()->colours().first().rgba(), editor.color().rgba());
        editor.findChild<ColourHistory *>()->clear();
        box->setCurrentIndex(0);
    }
    void linearAndSelection()
    {
        Document doc;
        setup(doc);
        auto g = ramp();
        const int before = doc.undoStack()->index();
        QVERIFY(paint::apply(doc, g, [](int done) { return done < 50; }).isEmpty());
        QVERIFY(!doc.currentDrawing());
        QCOMPARE(doc.undoStack()->index(), before);
        QVERIFY(paint::apply(doc, g).isEmpty());
        QVERIFY(doc.currentDrawing());
        QCOMPARE(pixel(doc, -25, 0), QColor(Qt::red));
        QVERIFY(pixel(doc, 0, 0).green() > 240);
        QCOMPARE(pixel(doc, 25, 0), QColor(Qt::blue));
        QCOMPARE(pixel(doc, 35, 0).alpha(), 0);
        doc.undoStack()->undo();
        QVERIFY(!doc.currentDrawing());
        SelectionMask mask;
        mask.origin = { -8, -8 };
        mask.alpha = QImage(16, 16, QImage::Format_Alpha8);
        mask.alpha.fill(128);
        doc.setSelection(mask, "Select");
        g.mode = paint::Mode::Radial;
        g.from = { .5, .5 }; // Centre of pixel (0, 0)
        g.to = { 6.5, .5 };
        g.dither = true;
        QVERIFY(paint::apply(doc, g).isEmpty());
        QCOMPARE(pixel(doc, 0, 0).alpha(), 128);
        QVERIFY(pixel(doc, 0, 0).red() > 200);
        QCOMPARE(pixel(doc, 7, 0).blue(), 255);
        QCOMPARE(pixel(doc, 12, 0).alpha(), 0);
    }
    void freeformAndLock()
    {
        Document doc;
        setup(doc);
        paint::Gradient g;
        g.mode = paint::Mode::Freeform;
        g.pins = { { { -9.5, .5 }, Qt::red }, { { 10.5, .5 }, Qt::blue },
            { { .5, 10.5 }, Qt::green } };
        QVERIFY(paint::apply(doc, g).isEmpty());
        QCOMPARE(pixel(doc, -10, 0), QColor(Qt::red));
        QCOMPARE(pixel(doc, 10, 0), QColor(Qt::blue));
        QCOMPARE(pixel(doc, 0, 10), QColor(Qt::green));
        doc.currentLayer()->locked = true;
        QVERIFY(!paint::apply(doc, g).isEmpty());
    }
    void adjustmentsRespectAlpha()
    {
        Document doc;
        setup(doc);
        doc.createDrawing(doc.currentLayerUid(), 0);
        auto &b = bitmap(doc);
        b.setImage(QImage(2, 1, QImage::Format_ARGB32_Premultiplied));
        b.edit().setPixelColor(0, 0, QColor(0, 0, 0, 128));
        b.edit().setPixelColor(1, 0, QColor(200, 200, 200));
        auto g = ramp();
        g.mode = paint::Mode::Invert;
        QVERIFY(paint::apply(doc, g).isEmpty());
        QCOMPARE(pixel(doc, 0, 0), QColor(255, 255, 255, 128));
        QCOMPARE(pixel(doc, 1, 0), QColor(55, 55, 55));
        g.mode = paint::Mode::Threshold;
        QVERIFY(paint::apply(doc, g).isEmpty());
        QCOMPARE(pixel(doc, 1, 0), QColor(Qt::black));
        g.mode = paint::Mode::Map;
        QVERIFY(paint::apply(doc, g).isEmpty());
        QCOMPARE(pixel(doc, 0, 0), QColor(0, 0, 255, 128));
        QCOMPARE(pixel(doc, 1, 0), QColor(Qt::red));
        doc.undoStack()->undo();
        QCOMPARE(pixel(doc, 1, 0), QColor(Qt::black));
    }
    void editableAdjustments()
    {
        using T = LayerEffect::Type;
        Document doc;
        auto *layer = doc.currentLayer();
        layer->effects = { LayerEffect::create(T::GradientMap),
            LayerEffect::create(T::Binarization), LayerEffect::create(T::InvertColours) };
        layer->effects[0].params["shadow"] = QColor(Qt::red);
        layer->effects[0].params["highlight"] = QColor(Qt::blue);
        layer->effects[1].params["threshold"] = 200;
        layer->effects[2].params["amount"] = .5;
        const auto scene = io::sceneFromJson(io::sceneToJson(doc.scene()));
        QVERIFY(scene && scene->findLayer(layer->uid));
        const auto fx = scene->findLayer(layer->uid)->effects;
        QCOMPARE(fx.size(), 3);
        for (int i = 0; i < fx.size(); ++i) {
            QCOMPARE(fx[i].type, layer->effects[i].type);
            QImage image(4, 1, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            image.setPixelColor(0, 0, QColor(0, 0, 0, 128));
            image.setPixelColor(1, 0, Qt::white);
            image.setPixelColor(2, 0, QColor(190, 190, 190));
            QVERIFY(applyExtendedEffect(image, fx[i], 1, 0));
            QCOMPARE(image.pixel(3, 0), 0u);
            QCOMPARE(qAlpha(image.pixel(0, 0)), 128);
            if (i == 0) {
                QCOMPARE(image.pixel(0, 0), qRgba(128, 0, 0, 128));
                QCOMPARE(image.pixel(1, 0), qRgb(0, 0, 255));
            } else if (i == 1) {
                QCOMPARE(image.pixel(2, 0), qRgb(0, 0, 0));
                QCOMPARE(image.pixel(1, 0), qRgb(255, 255, 255));
            } else {
                QCOMPARE(image.pixel(0, 0), qRgba(64, 64, 64, 128));
            }
        }
    }
    void mixing()
    {
        auto p = BrushPreset::defaultPen();
        p.mixing = 1;
        p.paintAmount = .25;
        p.paintDensity = .75;
        p.perceptualMix = true;
        p.inkMix = InkMixMode::Blend;
        p.size = 10;
        p.opacity = p.flow = 1;
        p.sizeDynamic = p.opacityDynamic = p.flowDynamic = BrushDynamic();
        p.tip.hardness = 1;
        auto saved = BrushPreset::fromJson(p.toJson());
        QVERIFY(saved);
        QCOMPARE(saved->paintDensity, .75);
        QCOMPARE(saved->paintAmount, .25);
        QVERIFY(saved->perceptualMix);
        QCOMPARE(saved->inkMix, InkMixMode::Blend);
        const auto mix = paint::interpolate(Qt::red, Qt::blue, .5, true);
        QVERIFY(mix.green() > 50);
        QCOMPARE(paint::interpolate(Qt::red, Qt::blue, .5, false).green(), 0);
        auto dab = [](const BrushPreset &preset, QColor back) {
            BitmapCanvas b;
            b.setImage(QImage(80, 80, QImage::Format_ARGB32_Premultiplied));
            b.edit().fill(back);
            RasterBrushStroke brush(preset, Qt::red, 1.);
            PenSample s;
            s.pressure = 1;
            s.pos = { 40, 40 };
            brush.begin(b, s);
            brush.end();
            return b.image().pixelColor(40, 40);
        };
        p.paintAmount = 1;
        const auto pixel = dab(p, Qt::transparent);
        QVERIFY(pixel.alpha() >= 190 && pixel.alpha() <= 192);
        p.paintDensity = 1;
        QCOMPARE(dab(p, Qt::blue), QColor(Qt::red));
        p.paintAmount = 0;
        QCOMPARE(dab(p, Qt::blue), QColor(Qt::blue));
        p.inkMix = InkMixMode::Running;
        QVERIFY(dab(p, Qt::blue).red() > 0);
    }
};
QTEST_MAIN(TestPaintColour)
#include "tst_paint_colour.moc"
