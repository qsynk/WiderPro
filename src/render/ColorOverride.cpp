#include "render/ColorOverride.h"

#include "core/EffectParams.h"

#include <algorithm>
#include <cstdlib>

namespace wp {

void ColorOverrideMap::addEffect(const LayerEffect &e, const PaletteList &palettes)
{
    if (!e.enabled || e.type != LayerEffect::Type::ColourOverride)
        return;
    tolerance = std::max(
        tolerance, std::clamp(int(e.params.value(QStringLiteral("tolerance")).toDouble()), 0, 64));
    for (const ColorOverridePair &p : colorOverridesFromVariant(e.params.value(QStringLiteral("pairs")))) {
        const Swatch *src = palettes.resolve(p.from);
        // Later pairs and effects win for both vectors and bitmaps: drop what an
        // earlier pair did for this source before adding the new mapping.
        if (src && src->type == Swatch::Type::Solid)
            bitmap.removeIf([&](const BitmapPair &b) { return b.from == src->color.rgb(); });
        if (p.toId == p.from) {
            byId.remove(p.from); // Mapped to itself: cancels an earlier mapping
            continue;
        }
        Target t;
        t.toId = p.toId;
        t.color = p.toColor;
        byId[p.from] = t;
        // Bitmap pixels are matched by colour: only solid source swatches can.
        if (!src || src->type != Swatch::Type::Solid)
            continue;
        QColor to = p.toId ? palettes.colorOf(p.toId) : p.toColor;
        bitmap.push_back({ src->color.rgb(), to });
    }
}

ColorOverrideMap ColorOverrideMap::of(const Layer &layer, const PaletteList &palettes)
{
    ColorOverrideMap map;
    for (const LayerEffect &e : layer.effects) {
        if (!e.hasActiveMask())
            map.addEffect(e, palettes);
    }
    return map;
}

QImage ColorOverrideMap::remapBitmap(const QImage &image) const
{
    if (bitmap.isEmpty() || image.isNull())
        return image;
    QImage out = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    out.detach();
    const int tol = tolerance;
    for (int y = 0; y < out.height(); ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            const QRgb px = row[x];
            const int a = qAlpha(px);
            if (a == 0)
                continue;
            const QRgb u = a == 255 ? px : qUnpremultiply(px);
            for (const BitmapPair &bp : bitmap) {
                if (std::abs(qRed(u) - qRed(bp.from)) > tol || std::abs(qGreen(u) - qGreen(bp.from)) > tol
                    || std::abs(qBlue(u) - qBlue(bp.from)) > tol)
                    continue;
                const int na = std::clamp(int(std::lround(a * bp.to.alphaF())), 0, 255);
                row[x] = qPremultiply(qRgba(bp.to.red(), bp.to.green(), bp.to.blue(), na));
                break;
            }
        }
    }
    return out;
}

} // namespace wp
