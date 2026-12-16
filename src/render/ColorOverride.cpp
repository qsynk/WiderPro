#include "render/ColorOverride.h"

#include "core/EffectParams.h"

#include <algorithm>
#include <cstdlib>

namespace wp {

ColorOverrideMap ColorOverrideMap::of(const Layer &layer, const PaletteList &palettes)
{
    ColorOverrideMap map;
    for (const LayerEffect &e : layer.effects) {
        if (!e.enabled || e.type != LayerEffect::Type::ColourOverride)
            continue;
        map.tolerance = std::max(
            map.tolerance, std::clamp(int(e.params.value(QStringLiteral("tolerance")).toDouble()), 0, 64));
        for (const ColorOverridePair &p : colorOverridesFromVariant(e.params.value(QStringLiteral("pairs")))) {
            Target t;
            t.toId = p.toId;
            t.color = p.toColor;
            if (p.toId == p.from)
                continue;
            map.byId[p.from] = t;
            // Bitmap pixels are matched by colour: only solid source swatches can.
            const Swatch *src = palettes.resolve(p.from);
            if (!src || src->type != Swatch::Type::Solid)
                continue;
            QColor to = p.toId ? palettes.colorOf(p.toId) : p.toColor;
            map.bitmap.push_back({ src->color.rgb(), to });
        }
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
