#include "tools/inkpaint/GradientOps.h"

#include "render/PaintMath.h"
#include "tools/ToolSupport.h"
#include "tools/select/SelectionSupport.h"

#include <QLineF>

#include <algorithm>
#include <array>
#include <cmath>

namespace wp::paint {

bool isFill(Mode m)
{
    return m == Mode::Linear || m == Mode::Radial || m == Mode::Freeform;
}
QGradientStops stopsFor(const Document &doc, QColor end)
{
    const auto &palettes = doc.scene().palettes;
    const auto *s = palettes.resolve(doc.currentColor());
    if (s && s->type != Swatch::Type::Solid && s->stops.size() >= 2)
        return s->stops;
    return { { 0, palettes.colorOf(doc.currentColor()) }, { 1, end } };
}

namespace {
    constexpr int steps = 4096;
    using Ramp = std::array<QRgb, steps + 1>;

    void buildRamp(const Gradient &g, Ramp &out)
    {
        auto stops = g.stops;
        std::stable_sort(
            stops.begin(), stops.end(), [](auto &a, auto &b) { return a.first < b.first; });
        int index = 0;
        for (int i = 0; i <= steps; ++i) {
            const double t = double(i) / steps;
            while (index + 1 < stops.size() && stops[index + 1].first <= t)
                ++index;
            const auto &a = stops.at(index);
            QColor color = a.second;
            if (t > a.first && index + 1 < stops.size()) {
                const auto &b = stops.at(index + 1);
                color = interpolate(
                    a.second, b.second, (t - a.first) / (b.first - a.first), g.perceptual);
            }
            out[i] = qPremultiply(color.rgba());
        }
    }

    QRgb freeform(const Gradient &g, QPointF p, double noise)
    {
        double total = 0, r = 0, green = 0, b = 0, a = 0;
        for (const auto &pin : g.pins) {
            const auto d = p - pin.first;
            const double weight = 1. / std::max(1.e-6, QPointF::dotProduct(d, d));
            const auto &c = pin.second;
            const double w = weight * c.alphaF();
            r += w * c.red();
            green += w * c.green();
            b += w * c.blue();
            a += w;
            total += weight;
        }
        if (!(a > 0))
            return 0;
        const int alpha = std::clamp(qRound(255 * a / total), 0, 255);
        auto channel = [&](double v) { return std::clamp(qRound(v / total + noise), 0, alpha); };
        return qRgba(channel(r), channel(green), channel(b), alpha);
    }

    QRgb over(QRgb src, QRgb dst)
    {
        const int inv = 255 - qAlpha(src);
        if (inv == 0)
            return src;
        if (inv == 255)
            return dst;
        const auto mix = [&](int s, int d) { return s + (inv * d + 127) / 255; };
        return qRgba(mix(qRed(src), qRed(dst)), mix(qGreen(src), qGreen(dst)),
            mix(qBlue(src), qBlue(dst)), mix(qAlpha(src), qAlpha(dst)));
    }

    QRgb adjust(QRgb px, const Gradient &g, const Ramp &ramp)
    {
        const int alpha = qAlpha(px);
        if (!alpha)
            return 0;
        if (g.mode == Mode::Invert)
            return qRgba(alpha - qRed(px), alpha - qGreen(px), alpha - qBlue(px), alpha);
        const auto rgb = qUnpremultiply(px);
        const int value = (54 * qRed(rgb) + 183 * qGreen(rgb) + 19 * qBlue(rgb) + 128) >> 8;
        if (g.mode == Mode::Threshold) {
            const int v = value >= g.threshold ? alpha : 0;
            return qRgba(v, v, v, alpha);
        }
        const auto mapped = ramp[(steps * value + 127) / 255];
        auto mul = [&](int v) { return (v * alpha + 127) / 255; };
        return qRgba(
            mul(qRed(mapped)), mul(qGreen(mapped)), mul(qBlue(mapped)), mul(qAlpha(mapped)));
    }
}

QString apply(Document &doc, const Gradient &g, const Continue &progress)
{
    QString error;
    if (!doc.canEditCurrentLayer(&error))
        return error;
    if (doc.editingMask() || sel::currentArtMode(&doc) != ArtMode::Bitmap)
        return QObject::tr("Choose a bitmap art layer.");
    const bool fill = isFill(g.mode);
    const auto delta = g.to - g.from;
    const double length2 = QPointF::dotProduct(delta, delta);
    if ((g.mode == Mode::Linear || g.mode == Mode::Radial) && !(length2 > 1.e-8))
        return QObject::tr("Drag between two different points.");
    if (g.mode == Mode::Freeform && (g.pins.size() < 2 || g.pins.size() > 64))
        return QObject::tr("Place between two and 64 colour points.");
    Ramp ramp { };
    if (g.mode == Mode::Linear || g.mode == Mode::Radial || g.mode == Mode::Map) {
        if (g.stops.size() < 2)
            return QObject::tr("Choose at least two gradient stops.");
        buildRamp(g, ramp);
    }
    const auto serial = doc.editSerial();
    const auto uid = doc.currentLayerUid(), sub = doc.currentSubLayer();
    const auto art = doc.currentArtLayer();
    const int frame = doc.currentFrame();
    BitmapCanvas result;
    if (auto *drawing = doc.currentDrawing())
        result = sel::currentArt(&doc, *drawing).bitmap;
    const auto toStage = sel::currentLocalToStage(&doc);
    const auto camera = doc.scene().cameraMatrixAt(frame);
    if (!toStage.isInvertible() || !camera.isInvertible())
        return QObject::tr("The layer or camera transform cannot be inverted.");
    const auto toCamera = toStage * camera.inverted();
    const auto box = doc.scene().cameraRect();
    const bool bounded = doc.hasSelection() && !doc.selection().outsideSelected;
    QRect region = result.image.rect();
    if (fill) {
        const QRectF local = bounded ? toStage.inverted().mapRect(doc.selection().bounds())
                                     : toCamera.inverted().mapRect(box);
        if (!result.ensureCovers(local) || !result.bounds().contains(local))
            return QObject::tr("The gradient exceeds the bitmap size limit.");
        const auto tl = result.toPixel(local.topLeft()), br = result.toPixel(local.bottomRight());
        region = QRectF(tl, br).toAlignedRect().intersected(result.image.rect());
    }
    if (result.isNull() || region.isEmpty())
        return QObject::tr("There is no bitmap artwork to adjust.");
    // Work on a detached copy. A cancelled operation never creates a drawing.
    const double len = std::sqrt(length2);
    bool changed = false;
    for (int y = region.top(); y <= region.bottom(); ++y) {
        if (progress && ((y - region.top()) % 16 == 0)
            && !progress(100 * (y - region.top()) / region.height()))
            return { };
        auto *row = reinterpret_cast<QRgb *>(result.image.scanLine(y));
        if (!row)
            return QObject::tr("Unable to allocate the working image.");
        for (int x = region.left(); x <= region.right(); ++x) {
            QRgb value;
            if (fill) {
                const QPointF local = result.toLocal({ x + .5, y + .5 });
                if (!bounded && !box.contains(toCamera.map(local)))
                    continue;
                const auto p = toStage.map(local);
                quint32 h = quint32(x) * 0x632be5abu ^ quint32(y) * 0x85157af5u;
                h = (h ^ (h >> 16)) * 0x9e3779b9u;
                const double noise = g.dither ? double(h >> 16) / 65535. - .5 : 0.;
                if (g.mode == Mode::Freeform)
                    value = freeform(g, p, noise);
                else {
                    const auto d = p - g.from;
                    const double t = g.mode == Mode::Linear
                        ? QPointF::dotProduct(d, delta) / length2
                        : std::hypot(d.x(), d.y()) / len;
                    value = ramp[qRound(std::clamp(t + noise / 255., 0., 1.) * steps)];
                }
                value = over(value, row[x]);
            } else
                value = adjust(row[x], g, ramp);
            if (value != row[x]) {
                row[x] = value;
                changed = true;
            }
        }
    }
    if (!changed || (progress && !progress(100)))
        return { };
    if (serial != doc.editSerial() || uid != doc.currentLayerUid() || frame != doc.currentFrame()
        || sub != doc.currentSubLayer() || art != doc.currentArtLayer() || doc.editingMask())
        return QObject::tr("The drawing changed during processing. Please try again.");
    DrawingEdit edit(&doc);
    if (!edit.begin(&error, fill))
        return error;
    edit.art().bitmap = std::move(result);
    const auto title = g.mode == Mode::Map ? QObject::tr("Gradient Map")
        : g.mode == Mode::Threshold        ? QObject::tr("Binarization")
        : g.mode == Mode::Invert           ? QObject::tr("Invert Colours")
                                           : QObject::tr("Gradient");
    edit.commit(title);
    return { };
}
} // namespace wp::paint
