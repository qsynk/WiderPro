#include "render/brush/BrushPreview.h"

#include "render/brush/RasterBrushStroke.h"

#include <QLinearGradient>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

constexpr double kPi = 3.14159265358979323846;

// What smudge/blur/erase presets act on, so their effect shows.
void paintBackdrop(QImage &image, BrushBlend blend, const QColor &color, int dprInt)
{
    QPainter p(&image);
    const QRectF r(0, 0, image.width(), image.height());
    if (blend == BrushBlend::Erase) {
        QColor fill = color;
        fill.setAlpha(255);
        p.fillRect(r, fill);
        return;
    }
    // Light gradient with a few bars of contrast to drag or soften.
    QLinearGradient g(r.topLeft(), r.topRight());
    g.setColorAt(0.0, QColor(238, 190, 170));
    g.setColorAt(0.5, QColor(190, 214, 236));
    g.setColorAt(1.0, QColor(236, 226, 160));
    p.fillRect(r, g);
    p.fillRect(QRectF(r.width() * 0.28, 0, r.width() * 0.07 + dprInt, r.height()), QColor(70, 78, 110));
    p.fillRect(QRectF(r.width() * 0.62, 0, r.width() * 0.07 + dprInt, r.height()), QColor(250, 250, 250));
}

} // namespace

QImage renderBrushPreview(
    const BrushPreset &preset, const QSize &size, const QColor &color, qreal dpr)
{
    const QSize px(std::max(1, int(size.width() * dpr)), std::max(1, int(size.height() * dpr)));
    BitmapCanvas canvas;
    canvas.setImage(QImage(px, QImage::Format_ARGB32_Premultiplied));
    canvas.edit().fill(Qt::transparent);
    canvas.origin = QPointF(0, 0);
    canvas.scale = 1.0 / dpr; // Drawing units = logical pixels

    const bool effect = preset.blend == BrushBlend::Smudge || preset.blend == BrushBlend::Blur
        || preset.blend == BrushBlend::Erase;
    if (effect)
        paintBackdrop(canvas.edit(), preset.blend, color, int(std::ceil(dpr)));
    const QImage blank = canvas.image();

    // Fit the brush to the strip: big brushes are shown smaller.
    const double fit = std::min(1.0, size.height() * 0.55 / std::max(0.1, preset.size));
    const BrushPreset &shown = preset;
    RasterBrushStroke stroke(shown, color, fit);
    stroke.setRandomSeed(7);

    const int steps = 96;
    const double w = size.width(), h = size.height();
    auto sampleAt = [&](int i) {
        const double t = double(i) / steps;
        PenSample s;
        const double span = effect ? 0.1 : 0.08;
        s.pos = QPointF(w * (span + (1 - 2 * span) * t), h * (0.5 - 0.22 * std::sin(t * 2 * kPi)));
        // Rises quickly, holds, falls: a believable pen stroke.
        const double e = std::sin(t * kPi);
        s.pressure = effect ? 0.85 : std::clamp(std::pow(e, 0.7), 0.0, 1.0);
        s.tiltX = 25.0;
        s.tiltY = -25.0 * std::cos(t * 2 * kPi);
        s.timeMs = qint64(i * 8);
        return s;
    };
    stroke.begin(canvas, sampleAt(0));
    for (int i = 1; i <= steps; ++i)
        stroke.add(sampleAt(i));
    stroke.end();

    // The canvas may have grown past the strip: cut it back.
    QImage out = blank;
    if (canvas.size() == blank.size() && canvas.origin == QPointF(0, 0)) {
        out = canvas.image();
    } else {
        const QPoint offset = canvas.toPixel(QPointF(0, 0)).toPoint();
        QImage cut = blank;
        QPainter p(&cut);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.drawImage(QPoint(0, 0), canvas.image(), QRect(offset, px));
        out = cut;
    }
    out.setDevicePixelRatio(dpr);
    return out;
}

} // namespace wp
