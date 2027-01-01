#include "agent/Marks.h"

#include "geom/BrushVectorStroke.h"
#include "geom/StrokeGeometry.h"
#include "render/Renderer.h"
#include "render/brush/PencilLine.h"
#include "render/brush/RasterBrushStroke.h"

#include <QElapsedTimer>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace wp::agent {

namespace {

    // The pencil at no pressure, as in the desktop tool.
    constexpr double kThinnest = 0.3;
    // Brushes that react to speed get a calm hand when no timing is given.
    constexpr double kPixelsPerMs = 0.6;

    QColor withOpacity(QColor c, double opacity)
    {
        c.setAlphaF(float(c.alphaF() * opacity));
        return c;
    }

    QPainter::CompositionMode composition(Style::Mode mode, bool lockAlpha)
    {
        if (mode == Style::Mode::Erase)
            return QPainter::CompositionMode_DestinationOut;
        if (mode == Style::Mode::Behind)
            return QPainter::CompositionMode_DestinationOver;
        return lockAlpha ? QPainter::CompositionMode_SourceAtop : QPainter::CompositionMode_SourceOver;
    }

    QTransform toPixels(const BitmapCanvas &canvas)
    {
        return QTransform::fromTranslate(-canvas.origin.x(), -canvas.origin.y())
            * QTransform::fromScale(1 / canvas.scale, 1 / canvas.scale);
    }

} // namespace

bool Style::operator==(const Style &o) const
{
    return ink == o.ink && width == o.width && thinnest == o.thinnest && opacity == o.opacity && mode == o.mode && cap == o.cap
        && join == o.join && filled == o.filled && evenOdd == o.evenOdd && outline == o.outline
        && outlineWidth == o.outlineWidth && soft == o.soft && radial == o.radial && from == o.from
        && to == o.to && stops == o.stops && brush == o.brush && clip == o.clip;
}

QPainterPath Mark::path() const
{
    QPainterPath out;
    for (qsizetype i = 0; i < verbs.size(); ++i) {
        const QPointF p = points.value(i);
        switch (QPainterPath::ElementType(verbs[i])) {
        case QPainterPath::MoveToElement:
            out.moveTo(p);
            break;
        case QPainterPath::LineToElement:
            out.lineTo(p);
            break;
        case QPainterPath::CurveToElement:
            out.cubicTo(p, points.value(i + 1), points.value(i + 2));
            i += 2;
            break;
        case QPainterPath::CurveToDataElement:
            break;
        }
    }
    out.setFillRule(style.evenOdd ? Qt::OddEvenFill : Qt::WindingFill);
    return out;
}

void Mark::setPath(const QPainterPath &path)
{
    kind = Kind::Shape;
    points.clear();
    verbs.clear();
    for (int i = 0; i < path.elementCount(); ++i) {
        points << QPointF(path.elementAt(i));
        verbs << quint8(path.elementAt(i).type);
    }
}

int Mark::sampleCount() const
{
    return kind == Kind::Curve ? 1 + 24 * int((points.size() - 1) / 3) : int(points.size());
}

// ---- Marker ------------------------------------------------------------------------

struct Marker::Brush {
    std::unique_ptr<RasterBrushStroke> stroke;
    QVector<PenSample> samples;
    qsizetype next = 1;
    QRectF bounds;
    QImage clip; // Alpha, pixels of the canvas at `clipOrigin`
    QPointF clipOrigin;
};

Marker::Marker(const Place &place, ColourId colour, const QColor &defaultInk)
    : m_place(place)
    , m_colour(std::move(colour))
    , m_ink(defaultInk)
{
}

Marker::~Marker() = default;

QVector<StrokePoint> Marker::samples(const Mark &mark) const
{
    const QTransform t = m_place.toStage * m_place.toLocal;
    QVector<StrokePoint> out;
    const auto add = [&out](const QPointF &p, double pressure) {
        StrokePoint s;
        s.pos = p;
        s.pressure = float(pressure);
        out << s;
    };
    const auto &p = mark.points;
    if (mark.kind == Mark::Kind::Curve) {
        add(t.map(p.first()), mark.pressure.value(0, 1));
        for (qsizetype i = 0; i + 3 < p.size(); i += 3) {
            const QPointF a = t.map(p[i]), b = t.map(p[i + 1]), c = t.map(p[i + 2]), d = t.map(p[i + 3]);
            // About one sample for every six pixels.
            const double length = (QLineF(a, b).length() + QLineF(b, c).length() + QLineF(c, d).length())
                * m_place.stageScale;
            const int n = std::clamp(int(length / 6), 8, 64);
            for (int k = 1; k <= n; ++k) {
                const double u = double(k) / n, v = 1 - u;
                add(a * (v * v * v) + b * (3 * v * v * u) + c * (3 * v * u * u) + d * (u * u * u),
                    v * mark.pressure.value(i, 1) + u * mark.pressure.value(i + 3, 1));
            }
        }
        return out;
    }
    for (qsizetype i = 0; i < p.size(); ++i)
        add(t.map(p[i]), mark.pressure.value(i, 1));
    return out;
}

// The curve that a vector line draws through its points, as close samples: a
// bitmap line and a brush then have the same shape as the vector line.
static QVector<StrokePoint> along(const QVector<StrokePoint> &points, double stageScale)
{
    if (points.size() < 3)
        return points;
    const QPainterPath path = geom::centerlinePath(points, false, true);
    if (path.elementCount() != 1 + 3 * (points.size() - 1))
        return points;
    QVector<StrokePoint> out { points.first() };
    for (qsizetype i = 1; i < points.size(); ++i) {
        const int e = int(3 * (i - 1));
        const QPointF a = path.elementAt(e), b = path.elementAt(e + 1), c = path.elementAt(e + 2),
                      d = path.elementAt(e + 3);
        const int n = std::clamp(int(QLineF(a, d).length() * stageScale / 6), 1, 48);
        for (int k = 1; k <= n; ++k) {
            const double u = double(k) / n, v = 1 - u;
            StrokePoint s;
            s.pos = a * (v * v * v) + b * (3 * v * v * u) + c * (3 * v * u * u) + d * (u * u * u);
            s.pressure = float(v * points[i - 1].pressure + u * points[i].pressure);
            out << s;
        }
    }
    return out;
}

void Marker::viaLayer(ArtContent &art, const Style &style, const QRectF &area,
    const std::function<void(QPainter &)> &paint)
{
    BitmapCanvas &canvas = art.bitmap;
    const double soft = style.soft / m_place.stageScale;
    const QRectF wide = area.adjusted(-soft - 2, -soft - 2, soft + 2, soft + 2);
    if (!canvas.ensureCovers(wide) || canvas.isNull())
        return;
    const QTransform px = toPixels(canvas);
    const QRect part = px.mapRect(wide).toAlignedRect() & canvas.image.rect();
    if (part.isEmpty())
        return;
    QImage layer(part.size(), QImage::Format_ARGB32_Premultiplied);
    if (layer.isNull())
        return;
    layer.fill(Qt::transparent);
    const QTransform inLayer = px * QTransform::fromTranslate(-part.x(), -part.y());
    {
        QPainter p(&layer);
        p.setRenderHint(QPainter::Antialiasing);
        p.setTransform(inLayer);
        paint(p);
    }
    if (soft > 0)
        Renderer::boxBlur(layer, std::clamp(int(std::lround(soft / canvas.scale / 3)), 1, 200));
    if (style.clip) {
        QImage mask(part.size(), QImage::Format_ARGB32_Premultiplied);
        mask.fill(Qt::transparent);
        QPainter m(&mask);
        m.setRenderHint(QPainter::Antialiasing);
        m.setTransform(m_place.toStage * m_place.toLocal * inLayer);
        m.fillPath(*style.clip, Qt::black);
        m.end();
        QPainter p(&layer);
        p.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        p.drawImage(0, 0, mask);
    }
    QPainter p(&canvas.image);
    p.setCompositionMode(composition(style.mode, m_place.lockAlpha));
    p.setOpacity(style.opacity);
    p.drawImage(part.topLeft(), layer);
}

void Marker::drawLine(ArtContent &art, const Mark &mark)
{
    const Style &style = mark.style;
    const QColor ink = style.ink.isValid() ? style.ink : m_ink;
    const double width = style.width / m_place.stageScale;
    QVector<StrokePoint> points = samples(mark);
    if (points.isEmpty())
        return;
    // Of the full width, at no pressure.
    const double thin = style.thinnest < 0 ? kThinnest : std::min(1.0, style.thinnest / style.width);
    if (m_place.mode == ArtMode::Vector) {
        VectorStroke s;
        if (style.brush) {
            BrushPreset preset = *style.brush;
            preset.size = style.width;
            preset.opacity *= style.opacity;
            QVector<PenSample> pen;
            for (const StrokePoint &p : along(points, m_place.stageScale)) {
                PenSample q;
                q.pos = p.pos;
                q.pressure = p.pressure;
                pen << q;
            }
            s = geom::buildBrushVectorStroke(preset, pen, m_colour(ink), 1 / m_place.stageScale);
        } else {
            points = geom::simplifyPoints(points, 0.15 / std::max(0.05, m_place.stageScale));
            s.type = StrokeType::Pencil;
            s.points = points;
            s.color = m_colour(ink);
            s.width = float(width);
            s.minWidth = float(width * thin);
            s.cap = style.cap;
            s.join = style.join;
            s.opacity = float(style.opacity);
        }
        s.uid = newUid();
        m_placed << Placed { s.uid, false, s.bounds() };
        if (style.mode == Style::Mode::Behind)
            art.strokes.prepend(s);
        else
            art.strokes.append(s);
        return;
    }
    points = along(points, m_place.stageScale);
    const auto widthAt = [&](const StrokePoint &p) {
        return std::max(0.5, width * (thin + (1 - thin) * std::clamp(double(p.pressure), 0.0, 1.0)));
    };
    QRectF area(points.first().pos, QSizeF(0, 0));
    for (const StrokePoint &p : std::as_const(points))
        area |= QRectF(p.pos, QSizeF(1e-6, 1e-6));
    area.adjust(-width, -width, width, width);
    m_placed << Placed { 0, false, area };
    const bool plain = style.opacity >= 1 && ink.alpha() == 255 && !style.clip && style.soft <= 0;
    if (plain) {
        const auto mode = composition(style.mode, m_place.lockAlpha);
        for (qsizetype i = 0; i < points.size(); ++i) {
            const StrokePoint &a = points[std::max<qsizetype>(0, i - 1)], &b = points[i];
            if (i > 0 || points.size() == 1)
                paintPencilPiece(art.bitmap, a.pos, widthAt(a), b.pos, widthAt(b), ink, mode);
        }
        return;
    }
    // The pieces overlap, so what is not opaque is drawn opaque first.
    Style over = style;
    over.opacity *= ink.alphaF();
    QColor solid = ink;
    solid.setAlpha(255);
    BitmapCanvas own;
    own.scale = art.bitmap.isNull() ? 1 / m_place.pixelsPerUnit : art.bitmap.scale;
    own.origin = art.bitmap.origin;
    for (qsizetype i = 0; i < points.size(); ++i) {
        const StrokePoint &a = points[std::max<qsizetype>(0, i - 1)], &b = points[i];
        if (i > 0 || points.size() == 1)
            paintPencilPiece(own, a.pos, widthAt(a), b.pos, widthAt(b), solid);
    }
    viaLayer(art, over, area, [&own](QPainter &p) { p.drawImage(own.bounds(), own.image); });
}

void Marker::drawShape(ArtContent &art, const Mark &mark)
{
    const Style &style = mark.style;
    const QTransform t = m_place.toStage * m_place.toLocal;
    const QPainterPath path = t.map(mark.path());
    const QRectF box = path.boundingRect();
    const QColor ink = withOpacity(style.ink.isValid() ? style.ink : m_ink, style.opacity);
    FillGradient ramp;
    if (!style.stops.isEmpty()) {
        QGradientStops stops = style.stops;
        for (auto &stop : stops)
            stop.second = withOpacity(stop.second, style.opacity);
        ramp = FillGradient::across(box, style.radial, t.map(style.from), t.map(style.to), stops);
    }
    const double lineWidth = style.outlineWidth / m_place.stageScale;
    if (m_place.mode == ArtMode::Vector) {
        if (style.filled) {
            FillRegion f;
            f.uid = newUid();
            f.path = path;
            f.color = m_colour(ramp.isNull() ? ink : ramp.stops.first().second);
            f.gradient = ramp;
            m_placed << Placed { f.uid, true, box };
            if (style.mode == Style::Mode::Behind)
                art.fills.prepend(f);
            else
                art.fills.append(f);
        }
        if (style.outline.isValid()) {
            // One line for each part of the path, close enough to look curved.
            const QTransform fine = QTransform::fromScale(8 * m_place.stageScale, 8 * m_place.stageScale);
            for (const QPolygonF &part : path.toSubpathPolygons(fine)) {
                VectorStroke s;
                s.uid = newUid();
                s.type = StrokeType::Pencil;
                s.smooth = false;
                s.closed = part.size() > 2 && part.isClosed();
                for (const QPointF &p : part) {
                    StrokePoint q;
                    q.pos = p / (8 * m_place.stageScale);
                    s.points << q;
                }
                if (s.closed)
                    s.points.removeLast();
                s.color = m_colour(style.outline);
                s.opacity = float(style.opacity);
                s.width = s.minWidth = float(lineWidth);
                s.cap = style.cap;
                s.join = style.join;
                m_placed << Placed { s.uid, false, s.bounds() };
                art.strokes.append(s);
            }
        }
        return;
    }
    const auto paint = [&](QPainter &p, const QBrush &fill, const QColor &outline) {
        p.setPen(Qt::NoPen);
        if (style.filled) {
            // A shape that meets another exactly must not leave a hair line.
            if (style.soft <= 0 && fill.isOpaque()) {
                QPen edge(fill, 0.7);
                edge.setCosmetic(true);
                p.setPen(edge);
            }
            p.setBrush(fill);
            p.drawPath(path);
            p.setPen(Qt::NoPen);
        }
        if (style.outline.isValid())
            p.strokePath(path, QPen(outline, lineWidth, Qt::SolidLine, style.cap, style.join));
    };
    const double pad = style.outline.isValid() ? lineWidth * 2 : 1;
    const QRectF area = box.adjusted(-pad, -pad, pad, pad);
    m_placed << Placed { 0, style.filled, area };
    if (style.soft <= 0 && !style.clip) {
        if (!art.bitmap.ensureCovers(area) || art.bitmap.isNull())
            return;
        QPainter p(&art.bitmap.image);
        p.setRenderHint(QPainter::Antialiasing);
        p.setCompositionMode(composition(style.mode, m_place.lockAlpha));
        p.setTransform(toPixels(art.bitmap));
        paint(p, ramp.isNull() ? QBrush(ink) : ramp.brush(box), withOpacity(style.outline, style.opacity));
        return;
    }
    const FillGradient full = style.stops.isEmpty()
        ? FillGradient()
        : FillGradient::across(box, style.radial, t.map(style.from), t.map(style.to), style.stops);
    viaLayer(art, style, area, [&](QPainter &p) {
        paint(p, full.isNull() ? QBrush(style.ink.isValid() ? style.ink : m_ink) : full.brush(box),
            style.outline);
    });
}

void Marker::start(ArtContent &art, const Mark &mark)
{
    m_brush.reset();
    if (mark.kind == Mark::Kind::Shape)
        return drawShape(art, mark);
    if (!mark.style.brush || m_place.mode == ArtMode::Vector)
        return drawLine(art, mark);

    const Style &style = mark.style;
    BrushPreset preset = *style.brush;
    preset.size = style.width;
    preset.opacity *= style.opacity;
    if (style.mode == Style::Mode::Erase)
        preset.blend = BrushBlend::Erase;
    else if (style.mode == Style::Mode::Behind)
        preset.blend = BrushBlend::Behind;
    auto brush = std::make_unique<Brush>();
    double way = 0;
    const QVector<StrokePoint> points = along(samples(mark), m_place.stageScale);
    if (points.isEmpty())
        return;
    brush->bounds = QRectF(points.first().pos, QSizeF(0, 0));
    for (qsizetype i = 0; i < points.size(); ++i) {
        if (i > 0)
            way += QLineF(points[i - 1].pos, points[i].pos).length() * m_place.stageScale;
        PenSample s;
        s.pos = points[i].pos;
        s.pressure = points[i].pressure;
        s.timeMs = mark.duration > 0 && points.size() > 1
            ? mark.duration * i / (points.size() - 1)
            : qint64(way / kPixelsPerMs);
        brush->samples << s;
        brush->bounds |= QRectF(s.pos, QSizeF(1e-6, 1e-6));
    }
    const double reach = preset.size / m_place.stageScale * (0.5 + preset.scatter);
    brush->bounds.adjust(-reach, -reach, reach, reach);
    brush->stroke = std::make_unique<RasterBrushStroke>(
        preset, style.ink.isValid() ? style.ink : m_ink, 1 / m_place.stageScale);
    brush->stroke->setLockAlpha(m_place.lockAlpha);
    if (style.clip) {
        const QPainterPath clip = (m_place.toStage * m_place.toLocal).map(*style.clip);
        const QRectF box = clip.boundingRect() & brush->bounds;
        if (box.isEmpty())
            return; // Nothing of it is inside
        const double scale = art.bitmap.isNull() ? 1 / m_place.pixelsPerUnit : art.bitmap.scale;
        brush->clip = QImage((box.size() / scale).toSize() + QSize(2, 2), QImage::Format_Alpha8);
        brush->clip.fill(0);
        brush->clipOrigin = box.topLeft();
        QPainter p(&brush->clip);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(1 / scale, 1 / scale);
        p.translate(-box.topLeft());
        p.fillPath(clip, Qt::black);
        p.end();
        brush->stroke->setClip([img = brush->clip, from = brush->clipOrigin, scale](const QPointF &at) {
            const QPointF px = (at - from) / scale;
            const int x = int(std::floor(px.x())), y = int(std::floor(px.y()));
            return img.valid(x, y) ? img.constScanLine(y)[x] / 255.0 : 0.0;
        });
    }
    m_placed << Placed { 0, false, brush->bounds };
    brush->stroke->begin(art.bitmap, brush->samples.first());
    m_brush = std::move(brush);
}

bool Marker::step(ArtContent &, int ms)
{
    if (!m_brush)
        return true;
    QElapsedTimer timer;
    timer.start();
    while (m_brush->next < m_brush->samples.size()) {
        m_brush->stroke->add(m_brush->samples[m_brush->next++]);
        if (ms >= 0 && timer.elapsed() >= ms)
            return false;
    }
    m_brush->stroke->end();
    m_brush.reset();
    return true;
}

void Marker::draw(ArtContent &art, const Mark &mark)
{
    start(art, mark);
    step(art, -1);
}

} // namespace wp::agent
