// Brushes with several shapes, several stamps to a step, a second colour and a
// grain of their own.

#include "core/BrushLibrary.h"
#include "render/brush/RasterBrushStroke.h"

#include <QTest>

#include <cmath>

using namespace wp;

namespace {

BitmapCanvas blankCanvas(int w = 400, int h = 120)
{
    BitmapCanvas c;
    c.setImage(QImage(w, h, QImage::Format_ARGB32_Premultiplied));
    c.edit().fill(Qt::transparent);
    return c;
}

BrushPreset stampPen()
{
    BrushPreset p = BrushPreset::defaultPen();
    p.sizeDynamic = BrushDynamic();
    p.tip.hardness = 1.0;
    p.size = 20;
    p.spacing = 2.0;
    return p;
}

// A tip with paint only in its left or its upper half.
QImage half(bool left)
{
    QImage img(32, 32, QImage::Format_Grayscale8);
    img.fill(0);
    for (int y = 0; y < (left ? 32 : 16); ++y)
        for (int x = 0; x < (left ? 16 : 32); ++x)
            img.scanLine(y)[x] = 255;
    return img;
}

void line(const BrushPreset &preset, BitmapCanvas &c, const QColor &color = Qt::black,
    quint32 seed = 3)
{
    RasterBrushStroke stroke(preset, color, 1.0);
    stroke.setRandomSeed(seed);
    PenSample s;
    s.pos = { 30, 60 };
    stroke.begin(c, s);
    for (int x = 34; x <= 370; x += 4) {
        s.pos = { double(x), 60 };
        s.timeMs += 5;
        stroke.add(s);
    }
    stroke.end();
}

int painted(const QImage &img)
{
    int n = 0;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x)
            n += qAlpha(img.pixel(x, y)) > 40;
    return n;
}

int alpha(const BitmapCanvas &c, int x, int y) { return qAlpha(c.image().pixel(x, y)); }

} // namespace

class TestBrushShapes : public QObject {
    Q_OBJECT

private slots:
    void shapesTakeTurns()
    {
        BrushPreset p = stampPen();
        p.tip.shape = BrushTip::Shape::Image;
        p.tip.image = half(true);
        p.tip.moreImages = { half(false) };
        p.tip.pick = BrushTip::Pick::InOrder;
        BitmapCanvas c = blankCanvas();
        line(p, c);
        // Stamps 40 apart: left half, upper half, left half...
        QVERIFY(alpha(c, 25, 66) > 200); // First: left, also below the middle
        QVERIFY(alpha(c, 35, 66) < 20);
        QVERIFY(alpha(c, 75, 54) > 200); // Second: upper, also right of the middle
        QVERIFY(alpha(c, 65, 66) < 20);
        QVERIFY(alpha(c, 105, 66) > 200); // Third: left again
    }

    void moreStampsAndScatterFillAWiderBand()
    {
        BrushPreset p = stampPen();
        BitmapCanvas one = blankCanvas();
        line(p, one);
        p.count = 6;
        p.scatter = 1.5;
        p.scatterAlong = true;
        BitmapCanvas many = blankCanvas();
        line(p, many);
        QVERIFY(painted(many.image()) > painted(one.image()) * 3);
        // The same chance gives the same picture.
        BitmapCanvas again = blankCanvas();
        line(p, again);
        QCOMPARE(again.image(), many.image());
    }

    void aSecondColourMixesIn()
    {
        BrushPreset p = stampPen();
        p.secondColor = qRgb(0, 0, 255);
        p.secondMix = 0.5;
        BitmapCanvas c = blankCanvas();
        line(p, c, QColor(255, 0, 0));
        const QColor got = c.image().pixelColor(30, 60);
        QVERIFY(std::abs(got.red() - 128) < 3);
        QVERIFY(std::abs(got.blue() - 128) < 3);
        // By chance: stamps differ among themselves.
        p.secondMix = 0;
        p.secondJitter = 1.0;
        BitmapCanvas d = blankCanvas();
        line(p, d, QColor(255, 0, 0));
        QVERIFY(d.image().pixelColor(30, 60) != d.image().pixelColor(70, 60));
    }

    void grainModesAndContrast()
    {
        BrushPreset p = stampPen(); // Stamps apart, so nothing builds up
        QImage grain(8, 8, QImage::Format_Grayscale8);
        grain.fill(128);
        p.texture.image = grain;
        BitmapCanvas multiply = blankCanvas();
        line(p, multiply);
        p.texture.mode = BrushTexture::Mode::Hard;
        p.texture.strength = 1.0;
        BitmapCanvas hard = blankCanvas();
        line(p, hard);
        QVERIFY(alpha(hard, 190, 60) > alpha(multiply, 190, 60) + 60);
        p.texture.mode = BrushTexture::Mode::Multiply;
        p.texture.contrast = -1.0; // All grain becomes the same middle grey
        BitmapCanvas flat = blankCanvas();
        line(p, flat);
        QCOMPARE(alpha(flat, 190, 60), alpha(multiply, 190, 60));
    }

    void aMovingGrainTravelsWithTheStroke()
    {
        QImage grain(64, 64, QImage::Format_Grayscale8);
        grain.fill(0);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 32; ++x)
                grain.scanLine(y)[x] = 255;
        BrushPreset p = stampPen();
        p.texture.image = grain;
        BitmapCanvas fixed = blankCanvas();
        line(p, fixed);
        p.texture.moving = true;
        BitmapCanvas moving = blankCanvas();
        line(p, moving);
        // Fixed to the page, stamps at 30 and 70 are cut differently; moving
        // with the stroke, every stamp is cut the same way.
        auto slice = [](const BitmapCanvas &c, int at) { return c.image().copy(at - 10, 50, 20, 20); };
        QVERIFY(slice(fixed, 30) != slice(fixed, 70));
        QCOMPARE(slice(moving, 30), slice(moving, 70));
    }

    void theBrushesThatComeAlongPaint()
    {
        auto *lib = BrushLibrary::instance();
        const auto nature = lib->presets("nature");
        const auto comic = lib->presets("comic");
        QVERIFY(nature.size() + comic.size() >= 20);
        for (const BrushPreset *p : nature + comic) {
            BitmapCanvas c = blankCanvas();
            line(*p, c);
            QVERIFY2(painted(c.image()) > 100, qPrintable(p->id));
            const auto back = BrushPreset::fromJson(p->toJson());
            QVERIFY(back);
            QCOMPARE(back->tip.imageCount(), p->tip.imageCount());
        }
    }

    void newSettingsSurviveTheFile()
    {
        BrushPreset p = stampPen();
        p.tip.shape = BrushTip::Shape::Image;
        p.tip.image = half(true);
        p.tip.moreImages = { half(false), half(true) };
        p.tip.pick = BrushTip::Pick::Pressure;
        p.tip.flipXByChance = true;
        p.count = 4;
        p.countJitter = 0.5;
        p.sizeJitter = 0.25;
        p.opacityJitter = 0.125;
        p.secondColor = qRgb(10, 20, 30);
        p.secondMix = 0.25;
        p.scatterAlong = true;
        p.scatterDynamic.input = PenInput::Pressure;
        p.texture.image = half(false);
        p.texture.mode = BrushTexture::Mode::Subtract;
        p.texture.contrast = 0.5;
        p.texture.moving = true;
        const auto back = BrushPreset::fromJson(p.toJson());
        QVERIFY(back);
        QCOMPARE(back->toJson(), p.toJson());
        QCOMPARE(back->tip.moreImages.size(), 2);
        QCOMPARE(back->count, 4);
        QCOMPARE(back->secondColor, qRgb(10, 20, 30));
        // A plain brush writes nothing new.
        const QJsonObject plain = BrushPreset::defaultPen().toJson();
        QVERIFY(!plain.contains("count"));
        QVERIFY(!plain.contains("secondColor"));
    }
};

QTEST_MAIN(TestBrushShapes)
#include "tst_brush_shapes.moc"
