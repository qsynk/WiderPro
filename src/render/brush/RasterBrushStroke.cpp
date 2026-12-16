// Raster brush engine.
//
// CONTRACT STUB: plain round dabs (hardness, size, flow x opacity, erase).
// The full engine (coverage buffer with opacity ceiling, image tips, paper
// texture, scatter/jitter, smudge, blur, behind) replaces this file.

#include "render/brush/RasterBrushStroke.h"

#include <QLineF>
#include <QPainter>
#include <QRadialGradient>

#include <algorithm>
#include <cmath>

namespace wp {

struct RasterBrushStroke::Impl {
    BrushPreset preset;
    QColor color;
    double units = 1.0;
    BitmapCanvas *canvas = nullptr;
    PenSample last;
    double carry = 0.0; // Distance walked since the last dab (drawing units)
    double distance = 0.0; // Stroke length so far (stage pixels)
    quint32 random = 12345u;
    QRectF changed;
    bool active = false;

    double nextRandom()
    {
        random = random * 1664525u + 1013904223u;
        return double(random >> 8) / double(1u << 24);
    }

    PenState penState(const PenSample &s)
    {
        PenState pen;
        pen.pressure = std::clamp(s.pressure, 0.0, 1.0);
        pen.tiltAltitude = PenState::altitudeFromTilt(s.tiltX, s.tiltY);
        pen.tiltDirection = PenState::directionFromTilt(s.tiltX, s.tiltY);
        pen.random = nextRandom();
        pen.fade = std::clamp(distance / std::max(1.0, preset.fadeLength), 0.0, 1.0);
        return pen;
    }

    void dab(const PenSample &s)
    {
        const BrushDab d = evaluateDab(preset, penState(s), s.pos, distance);
        const double size = std::max(0.3, d.size * units);
        const double r = size / 2.0;
        const QRectF area(s.pos - QPointF(r + 1, r + 1), QSizeF(size + 2, size + 2));
        canvas->ensureCovers(area);
        changed |= area;
        QPainter p(&canvas->image);
        p.setRenderHint(QPainter::Antialiasing, true);
        if (preset.blend == BrushBlend::Erase)
            p.setCompositionMode(QPainter::CompositionMode_DestinationOut);
        QColor c = preset.blend == BrushBlend::Erase ? QColor(Qt::black) : color;
        c.setAlphaF(float(std::clamp(c.alphaF() * d.flow * d.opacity, 0.0, 1.0)));
        const QPointF px = canvas->toPixel(s.pos);
        const double pr = std::max(0.5, r / canvas->scale);
        QRadialGradient g(px, pr);
        QColor edge = c;
        edge.setAlpha(0);
        g.setColorAt(0.0, c);
        g.setColorAt(std::clamp(preset.tip.hardness, 0.0, 0.99), c);
        g.setColorAt(1.0, edge);
        p.setPen(Qt::NoPen);
        p.setBrush(g);
        p.drawEllipse(px, pr, pr);
    }
};

RasterBrushStroke::RasterBrushStroke(
    const BrushPreset &preset, const QColor &color, double unitsPerStagePixel)
    : d(std::make_unique<Impl>())
{
    d->preset = preset;
    d->color = color;
    d->units = std::max(1e-6, unitsPerStagePixel);
}

RasterBrushStroke::~RasterBrushStroke() = default;

void RasterBrushStroke::setRandomSeed(quint32 seed)
{
    d->random = seed ? seed : 1u;
}

void RasterBrushStroke::begin(BitmapCanvas &canvas, const PenSample &first)
{
    d->canvas = &canvas;
    d->active = true;
    d->last = first;
    d->carry = 0.0;
    d->distance = 0.0;
    d->dab(first);
}

void RasterBrushStroke::add(const PenSample &sample)
{
    if (!d->active)
        return;
    const QLineF seg(d->last.pos, sample.pos);
    const double length = seg.length();
    if (length <= 0) {
        d->last = sample;
        return;
    }
    double t = 0.0;
    for (;;) {
        // Spacing follows the size at the current point of the segment.
        PenSample at = sample;
        const double f = std::clamp(t / length, 0.0, 1.0);
        at.pressure = d->last.pressure + (sample.pressure - d->last.pressure) * f;
        const double size = std::max(0.3,
            evaluateDab(d->preset, d->penState(at), at.pos, d->distance).size * d->units);
        const double step = std::max(0.25 * d->units, size * d->preset.spacing);
        const double next = t + (step - d->carry);
        if (next > length) {
            d->carry += length - t;
            break;
        }
        t = next;
        d->carry = 0.0;
        at.pos = seg.pointAt(t / length);
        d->distance += step / d->units;
        d->dab(at);
    }
    d->last = sample;
}

void RasterBrushStroke::end()
{
    d->active = false;
}

bool RasterBrushStroke::isActive() const
{
    return d->active;
}

QRectF RasterBrushStroke::takeChangedRect()
{
    const QRectF r = d->changed;
    d->changed = QRectF();
    return r;
}

} // namespace wp
