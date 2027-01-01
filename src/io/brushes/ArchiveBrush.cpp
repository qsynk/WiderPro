// A brush saved as a keyed archive of settings beside a shape picture and a
// grain picture. The settings are mapped as far as they have counterparts;
// the names come from public knowledge of the format and are all optional.

#include "io/brushes/BrushImport.h"
#include "io/brushes/Plist.h"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {
    QString tr(const char *text) { return QCoreApplication::translate("wp::ArchiveBrush", text); }
}

BrushImport readArchiveBrush(
    const QByteArray &settings, const QByteArray &shape, const QByteArray &grain, const QString &fallbackName)
{
    BrushImport out;
    const QVariantMap a = readArchivedObject(settings, &out.error);
    if (a.isEmpty()) {
        if (out.error.isEmpty())
            out.error = tr("The brush has no readable settings.");
        return out;
    }
    auto has = [&a](const char *key) { return a.contains(QLatin1String(key)); };
    auto value = [&a](const char *key, double plain = 0.0) {
        bool ok = false;
        const double v = a.value(QLatin1String(key)).toDouble(&ok);
        return ok && std::isfinite(v) ? v : plain;
    };
    auto fraction = [&value](const char *key, double plain = 0.0) {
        return std::clamp(value(key, plain), 0.0, 1.0);
    };

    BrushPreset p = BrushPreset::defaultPen();
    p.id.clear();
    p.sizeDynamic = BrushDynamic();
    p.name = a.value(QStringLiteral("name")).toString().trimmed().left(100);
    if (p.name.isEmpty())
        p.name = fallbackName;

    // Sizes are stored as a share of a large canvas, or in pixels in older files.
    double size = value("maxSize", value("paintSize", 0.0));
    if (size > 0 && size <= 16)
        size *= 60;
    p.size = size > 0 ? std::clamp(size, 1.0, 1000.0) : 40.0;
    p.spacing = std::clamp(value("plotSpacing", 0.12), 0.01, 4.0);
    if (has("plotJitter")) {
        p.scatter = std::clamp(value("plotJitter"), 0.0, 4.0);
        p.scatterAlong = p.scatter > 0;
    }
    p.tip.angleJitter = fraction("shapeScatter") * 180.0;
    if (value("shapeRotation") > 0.5)
        p.tip.angleInput = PenInput::StrokeDirection;
    else if (value("shapeRotation") != 0)
        out.note(tr("Partly following the stroke has no counterpart; the shape keeps its angle."));
    if (has("shapeRandomise") && a.value(QStringLiteral("shapeRandomise")).toBool())
        p.tip.angleJitter = 180;
    p.tip.angle = std::clamp(value("shapeAngle"), -180.0, 180.0);
    p.tip.roundness = std::clamp(value("shapeRoundness", 1.0), 0.05, 1.0);
    p.tip.flipXByChance = a.value(QStringLiteral("shapeFlipXJitter")).toBool();
    p.tip.flipYByChance = a.value(QStringLiteral("shapeFlipYJitter")).toBool();
    const double count = value("shapeCount", 1);
    // Newer files give 1..16, some a share of 16.
    p.count = std::clamp(int(std::lround(count > 0 && count < 1 ? count * 16 : count)), 1, 16);
    p.countJitter = fraction("shapeCountJitter");

    p.opacity = std::clamp(value("maxOpacity", value("paintOpacity", 1.0)), 0.01, 1.0);
    p.flow = std::clamp(value("dynamicsGlazedFlow", value("paintFlow", 1.0)), 0.01, 1.0);

    // How the pen's pressure, speed, tilt and chance act.
    auto follows = [&](BrushDynamic &d, PenInput input, double amount) {
        if (d.enabled() || std::abs(amount) < 0.01)
            return;
        d.input = input;
        d.minimum = std::clamp(1.0 - std::abs(amount), 0.0, 1.0);
        if (amount < 0) // Less with more pressure
            d.curve = ResponseCurve({ { 0, 1 }, { 1, 0 } });
    };
    follows(p.sizeDynamic, PenInput::Pressure, value("dynamicsPressureSize"));
    follows(p.sizeDynamic, PenInput::Velocity, -value("dynamicsSpeedSize"));
    follows(p.sizeDynamic, PenInput::TiltAltitude, -value("dynamicsTiltSize"));
    follows(p.opacityDynamic, PenInput::Pressure, value("dynamicsPressureOpacity"));
    follows(p.opacityDynamic, PenInput::Velocity, -value("dynamicsSpeedOpacity"));
    follows(p.opacityDynamic, PenInput::TiltAltitude, -value("dynamicsTiltOpacity"));
    follows(p.flowDynamic, PenInput::Pressure, value("dynamicsPressureFlow"));
    follows(p.scatterDynamic, PenInput::Pressure, value("dynamicsPressureScatter"));
    p.sizeJitter = fraction("dynamicsJitterSize");
    p.opacityJitter = fraction("dynamicsJitterOpacity");
    p.hueJitter = std::clamp(value("dynamicsJitterHue") * 0.5, 0.0, 0.5);
    p.saturationJitter = fraction("dynamicsJitterSaturation");
    p.valueJitter = fraction("dynamicsJitterBrightness", value("dynamicsJitterLightness"));

    p.taperStart = std::clamp(value("pencilTaperStartLength", value("taperStartLength")), 0.0, 1.0) * p.size * 4;
    p.taperEnd = std::clamp(value("pencilTaperEndLength", value("taperEndLength")), 0.0, 1.0) * p.size * 4;
    p.smoothing = fraction("plotSmoothing", value("smoothing", p.smoothing));
    const double steady = fraction("streamLineAmount", value("streamline"));
    p.stabilizerAmount = steady;
    p.stabilizerMode = steady > 0 ? 1 : 0;

    const QImage tip = decodeBrushPicture(shape);
    if (!tip.isNull()) {
        p.tip.shape = BrushTip::Shape::Image;
        p.tip.image = tip;
    } else {
        p.tip.hardness = 0.8;
        if (!a.value(QStringLiteral("bundledShapePath")).toString().isEmpty() || !shape.isEmpty())
            out.note(tr("A shape that comes with the other program is not in the file; a round tip is used."));
    }
    const QImage paper = decodeBrushPicture(grain);
    if (!paper.isNull()) {
        p.texture.image = paper;
        p.texture.scale = std::clamp(1.0 / std::max(0.05, value("textureScale", 1.0)), 0.1, 10.0);
        p.texture.strength = std::clamp(value("grainDepth", value("textureDepth", 0.5)), 0.0, 1.0);
        p.texture.contrast = std::clamp(value("textureContrast"), -1.0, 1.0);
        p.texture.moving = value("textureMovement") > 0.5;
    } else if (!a.value(QStringLiteral("bundledGrainPath")).toString().isEmpty() || !grain.isEmpty()) {
        out.note(tr("A grain that comes with the other program is not in the file; the brush has none."));
    }
    if (std::abs(value("dynamicsMix")) > 0.01 || value("dynamicsLoad", 0) > 0.01 || value("wetEdges") > 0.01) {
        p.mixing = std::clamp(value("dynamicsMix", 0.3), 0.05, 1.0);
        out.note(tr("Wet paint is only approximated by colour mixing."));
    }
    if (std::abs(value("burntEdges")) > 0.01)
        out.note(tr("Darkened edges have no counterpart."));
    out.note(tr("Size and pen reactions are mapped approximately."));
    out.brushes.push_back(p);
    return out;
}

} // namespace wp
