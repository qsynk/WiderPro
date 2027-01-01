// Brushes that come along for backgrounds and comics: plants, sky, stone,
// weather, hair and cloth, tones and strokes. Made from the shapes and grains
// of core/BrushShapes.

#include "core/BrushLibrary.h"
#include "core/BrushShapes.h"

#include <QColor>
#include <QCoreApplication>

#include <initializer_list>

namespace wp {

namespace {

    BrushDynamic follows(PenInput input, double minimum)
    {
        BrushDynamic d;
        d.input = input;
        d.minimum = minimum;
        return d;
    }

    struct Maker {
        QVector<BrushPreset> all;

        BrushPreset &add(const char *id, const char *name, const char *group,
            std::initializer_list<const char *> shapes, double size, double spacing)
        {
            BrushPreset p;
            p.id = QStringLiteral("builtin.") + QLatin1String(id);
            p.name = QCoreApplication::translate("wp::Brush", name);
            p.group = QLatin1String(group);
            p.builtin = true;
            p.size = size;
            p.spacing = spacing;
            p.stabilizerAmount = 0.1;
            for (const char *shape : shapes) {
                const QImage img = brushShape(QLatin1String(shape));
                if (p.tip.shape == BrushTip::Shape::Round) {
                    p.tip.shape = BrushTip::Shape::Image;
                    p.tip.image = img;
                } else {
                    p.tip.moreImages.push_back(img);
                }
            }
            all.push_back(p);
            return all.last();
        }
    };

} // namespace

QVector<BrushGroup> natureBrushGroups()
{
    return { { QStringLiteral("nature"), QCoreApplication::translate("wp::Brush", "Nature"),
                 QStringLiteral("tools/brush") },
        { QStringLiteral("comic"), QCoreApplication::translate("wp::Brush", "Tones & strokes"),
            QStringLiteral("tools/brush") } };
}

QVector<BrushPreset> natureBrushPresets()
{
    Maker make;
    const auto pressure = [](double minimum) { return follows(PenInput::Pressure, minimum); };

    // ---- Nature --------------------------------------------------------------
    {
        BrushPreset &p = make.add("leaves", QT_TRANSLATE_NOOP("wp::Brush", "Leaves"), "nature", { "leaf" }, 34, 0.42);
        p.sizeDynamic = pressure(0.4);
        p.scatter = 0.9;
        p.scatterAlong = true;
        p.count = 2;
        p.sizeJitter = 0.45;
        p.tip.angleJitter = 180;
        p.tip.flipXByChance = true;
        p.hueJitter = 0.03;
        p.valueJitter = 0.18;
        p.secondColor = qRgb(214, 196, 72);
        p.secondJitter = 0.45;
    }
    {
        BrushPreset &p = make.add("maple-leaves", QT_TRANSLATE_NOOP("wp::Brush", "Maple leaves"), "nature",
            { "maple" }, 40, 0.8);
        p.sizeDynamic = pressure(0.4);
        p.scatter = 1.1;
        p.scatterAlong = true;
        p.sizeJitter = 0.5;
        p.tip.angleJitter = 180;
        p.tip.roundnessDynamic = follows(PenInput::Random, 0.45);
        p.hueJitter = 0.04;
        p.valueJitter = 0.12;
        p.secondColor = qRgb(226, 140, 40);
        p.secondJitter = 0.5;
    }
    {
        BrushPreset &p = make.add("bush", QT_TRANSLATE_NOOP("wp::Brush", "Bush"), "nature",
            { "leaves", "leaves", "leaf" }, 90, 0.2);
        p.sizeDynamic = pressure(0.35);
        p.scatter = 0.32;
        p.scatterAlong = true;
        p.count = 2;
        p.sizeJitter = 0.35;
        p.tip.angleJitter = 180;
        p.tip.flipXByChance = true;
        p.hueJitter = 0.02;
        p.valueJitter = 0.28;
        p.secondColor = qRgb(188, 200, 96);
        p.secondJitter = 0.4;
    }
    {
        BrushPreset &p = make.add("tree-crown", QT_TRANSLATE_NOOP("wp::Brush", "Tree crown"), "nature",
            { "leaves" }, 150, 0.14);
        p.sizeDynamic = pressure(0.35);
        p.scatter = 0.4;
        p.scatterAlong = true;
        p.count = 3;
        p.countJitter = 0.4;
        p.sizeJitter = 0.45;
        p.tip.angleJitter = 180;
        p.tip.flipXByChance = true;
        p.valueJitter = 0.24;
        p.secondColor = qRgb(36, 62, 48);
        p.secondJitter = 0.55;
    }
    {
        BrushPreset &p = make.add("pine", QT_TRANSLATE_NOOP("wp::Brush", "Pine"), "nature", { "needles" }, 60, 0.2);
        p.sizeDynamic = pressure(0.25);
        p.scatter = 0.12;
        p.count = 2;
        p.sizeJitter = 0.35;
        p.tip.angleJitter = 24;
        p.tip.flipXByChance = true;
        p.valueJitter = 0.22;
    }
    {
        BrushPreset &p = make.add("grass", QT_TRANSLATE_NOOP("wp::Brush", "Grass"), "nature", { "grass" }, 48, 0.16);
        p.sizeDynamic = pressure(0.3);
        p.scatter = 0.1;
        p.sizeJitter = 0.5;
        p.tip.angleJitter = 9;
        p.tip.flipXByChance = true;
        p.hueJitter = 0.02;
        p.valueJitter = 0.22;
    }
    {
        BrushPreset &p = make.add("flowers", QT_TRANSLATE_NOOP("wp::Brush", "Flowers"), "nature", { "flower" }, 30, 0.95);
        p.sizeDynamic = pressure(0.45);
        p.scatter = 1.2;
        p.scatterAlong = true;
        p.sizeJitter = 0.5;
        p.tip.angleJitter = 180;
        p.tip.roundnessDynamic = follows(PenInput::Random, 0.6);
        p.hueJitter = 0.06;
        p.secondColor = qRgb(255, 244, 230);
        p.secondJitter = 0.6;
    }
    {
        BrushPreset &p = make.add("petals", QT_TRANSLATE_NOOP("wp::Brush", "Falling petals"), "nature", { "petal" }, 28, 0.9);
        p.sizeDynamic = pressure(0.5);
        p.scatter = 2.0;
        p.scatterAlong = true;
        p.sizeJitter = 0.55;
        p.tip.angleJitter = 180;
        p.tip.roundnessDynamic = follows(PenInput::Random, 0.3);
        p.valueJitter = 0.08;
        p.secondColor = qRgb(255, 236, 240);
        p.secondJitter = 0.5;
    }
    {
        BrushPreset &p = make.add("clouds", QT_TRANSLATE_NOOP("wp::Brush", "Clouds"), "nature", { "cloud" }, 130, 0.14);
        p.sizeDynamic = pressure(0.4);
        p.flow = 0.45;
        p.flowDynamic = pressure(0.25);
        p.scatter = 0.18;
        p.sizeJitter = 0.3;
        p.tip.angleJitter = 20;
        p.tip.flipXByChance = true;
    }
    {
        BrushPreset &p = make.add("smoke", QT_TRANSLATE_NOOP("wp::Brush", "Smoke"), "nature", { "smoke" }, 90, 0.1);
        p.sizeDynamic = pressure(0.3);
        p.flow = 0.22;
        p.opacity = 0.85;
        p.scatter = 0.22;
        p.sizeJitter = 0.3;
        p.tip.angleJitter = 180;
    }
    {
        BrushPreset &p = make.add("rocks", QT_TRANSLATE_NOOP("wp::Brush", "Rocks"), "nature", { "rock" }, 56, 0.65);
        p.sizeDynamic = pressure(0.35);
        p.scatter = 0.3;
        p.sizeJitter = 0.55;
        p.tip.angleJitter = 10;
        p.tip.flipXByChance = true;
    }
    {
        BrushPreset &p = make.add("rain", QT_TRANSLATE_NOOP("wp::Brush", "Rain"), "nature", { "streak" }, 70, 0.45);
        p.sizeDynamic = pressure(0.5);
        p.tip.angle = 72;
        p.scatter = 1.5;
        p.scatterAlong = true;
        p.count = 2;
        p.sizeJitter = 0.55;
        p.opacityJitter = 0.6;
        p.opacity = 0.85;
    }

    // ---- Tones, strokes, hair and cloth --------------------------------------
    {
        BrushPreset &p = make.add("sparkle-dust", QT_TRANSLATE_NOOP("wp::Brush", "Sparkle dust"), "comic",
            { "sparkle", "soft", "soft" }, 30, 0.5);
        p.sizeDynamic = pressure(0.4);
        p.scatter = 1.6;
        p.scatterAlong = true;
        p.count = 2;
        p.countJitter = 0.5;
        p.sizeJitter = 0.85;
    }
    {
        BrushPreset &p = make.add("bokeh", QT_TRANSLATE_NOOP("wp::Brush", "Light dots"), "comic", { "hard" }, 42, 0.8);
        p.sizeDynamic = pressure(0.4);
        p.scatter = 1.5;
        p.scatterAlong = true;
        p.sizeJitter = 0.65;
        p.opacity = 0.55;
        p.opacityJitter = 0.65;
    }
    {
        BrushPreset &p = make.add("speed-strokes", QT_TRANSLATE_NOOP("wp::Brush", "Speed strokes"), "comic",
            { "streak" }, 130, 0.55);
        p.sizeDynamic = pressure(0.3);
        p.tip.angleInput = PenInput::StrokeDirection;
        p.scatter = 0.55;
        p.count = 2;
        p.sizeJitter = 0.65;
    }
    {
        BrushPreset &p = make.add("splash", QT_TRANSLATE_NOOP("wp::Brush", "Splash"), "comic", { "splash" }, 90, 1.0);
        p.sizeDynamic = pressure(0.35);
        p.scatter = 0.35;
        p.sizeJitter = 0.55;
        p.tip.angleJitter = 180;
        p.tip.flipXByChance = true;
    }
    {
        BrushPreset &p = make.add("hatching", QT_TRANSLATE_NOOP("wp::Brush", "Hatching"), "comic", { "hatch" }, 44, 0.42);
        p.sizeDynamic = pressure(0.4);
        p.tip.angleJitter = 5;
        p.sizeJitter = 0.2;
    }
    {
        BrushPreset &p = make.add("tone-dots", QT_TRANSLATE_NOOP("wp::Brush", "Screen tone"), "comic", {}, 60, 0.08);
        p.tip.hardness = 1.0;
        p.texture.image = brushGrain(QStringLiteral("dots"));
        p.texture.mode = BrushTexture::Mode::Subtract;
        p.antialias = true;
    }
    {
        BrushPreset &p = make.add("tone-fade", QT_TRANSLATE_NOOP("wp::Brush", "Fading tone"), "comic", {}, 140, 0.06);
        p.tip.hardness = 0.0;
        p.texture.image = brushGrain(QStringLiteral("dots"));
        p.texture.mode = BrushTexture::Mode::Hard;
        p.flow = 0.25;
        p.flowDynamic = pressure(0.2);
    }
    {
        BrushPreset &p = make.add("hair", QT_TRANSLATE_NOOP("wp::Brush", "Hair strands"), "comic", { "strands" }, 30, 0.04);
        p.sizeDynamic = pressure(0.1);
        p.tip.angle = 90;
        p.tip.angleInput = PenInput::StrokeDirection;
        p.taperStart = 24;
        p.valueJitter = 0.1;
        p.stabilizerAmount = 0.35;
    }
    {
        BrushPreset &p = make.add("cloth", QT_TRANSLATE_NOOP("wp::Brush", "Cloth"), "comic", {}, 70, 0.08);
        p.tip.hardness = 0.85;
        p.sizeDynamic = pressure(0.6);
        p.texture.image = brushGrain(QStringLiteral("fabric"));
        p.texture.strength = 0.85;
        p.texture.contrast = 0.35;
    }
    return make.all;
}

} // namespace wp
