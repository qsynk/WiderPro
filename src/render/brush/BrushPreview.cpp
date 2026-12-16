#include "render/brush/BrushPreview.h"

#include "render/brush/RasterBrushStroke.h"

#include <algorithm>
#include <cmath>

namespace wp {

QImage renderBrushPreview(
    const BrushPreset &preset, const QSize &size, const QColor &color, qreal dpr)
{
    const QSize px(std::max(1, int(size.width() * dpr)), std::max(1, int(size.height() * dpr)));
    BitmapCanvas canvas;
    canvas.image = QImage(px, QImage::Format_ARGB32_Premultiplied);
    canvas.image.fill(Qt::transparent);
    canvas.origin = QPointF(0, 0);
    canvas.scale = 1.0 / dpr; // Drawing units = logical pixels
    const QImage blank = canvas.image;

    // Fit the brush to the strip: big brushes are shown smaller.
    const double fit = std::min(1.0, size.height() * 0.55 / std::max(0.1, preset.size));
    BrushPreset shown = preset;
    if (shown.blend == BrushBlend::Smudge || shown.blend == BrushBlend::Blur
        || shown.blend == BrushBlend::Erase)
        shown.blend = BrushBlend::Normal; // Show the tip's shape, not its effect
    RasterBrushStroke stroke(shown, color, fit);
    stroke.setRandomSeed(7);

    const int steps = 64;
    const double w = size.width(), h = size.height();
    auto sampleAt = [&](int i) {
        const double t = double(i) / steps;
        PenSample s;
        s.pos = QPointF(w * (0.08 + 0.84 * t), h * (0.5 - 0.22 * std::sin(t * 6.283185307179586)));
        s.pressure = std::sin(t * 3.141592653589793); // Up, then down
        s.timeMs = qint64(i * 8);
        return s;
    };
    stroke.begin(canvas, sampleAt(0));
    for (int i = 1; i <= steps; ++i)
        stroke.add(sampleAt(i));
    stroke.end();

    // The canvas may have grown past the strip: cut it back.
    QImage out = blank;
    if (canvas.image.size() == blank.size() && canvas.origin == QPointF(0, 0)) {
        out = canvas.image;
    } else {
        const QPoint offset = (canvas.toPixel(QPointF(0, 0))).toPoint();
        out = canvas.image.copy(QRect(offset, px));
    }
    out.setDevicePixelRatio(dpr);
    return out;
}

} // namespace wp
