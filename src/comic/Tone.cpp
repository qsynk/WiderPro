#include "comic/Tone.h"

#include "core/Document.h"
#include "core/Scene.h"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <vector>

namespace wp::comic {

namespace {

    QString words(const char *text) { return QCoreApplication::translate("wp::Comic", text); }
    constexpr double kPi = std::numbers::pi;

    // The dot screen is where cos(u) + cos(v) is above a threshold: round dots
    // when light, round holes when dark. The table gives the threshold that
    // inks exactly a wanted share of the cell.
    const std::vector<double> &dotThresholds()
    {
        static const std::vector<double> table = [] {
            constexpr int n = 512;
            std::vector<double> values;
            values.reserve(n * n);
            for (int y = 0; y < n; ++y)
                for (int x = 0; x < n; ++x)
                    values.push_back(
                        std::cos(2 * kPi * (x + 0.5) / n) + std::cos(2 * kPi * (y + 0.5) / n));
            std::sort(values.begin(), values.end(), std::greater<>());
            std::vector<double> out(257);
            for (int i = 0; i <= 256; ++i)
                out[size_t(i)] = values[std::min(values.size() - 1, values.size() * size_t(i) / 256)];
            return out;
        }();
        return table;
    }

    double clamp01(double v) { return std::clamp(v, 0.0, 1.0); }

    // A fixed number per grain, the same on every computer.
    double grain(long long x, long long y)
    {
        uint64_t h = uint64_t(x) * 0x9E3779B97F4A7C15ull ^ (uint64_t(y) * 0xC2B2AE3D27D4EB4Full + 0x165667B19E3779F9ull);
        h ^= h >> 31;
        h *= 0xBF58476D1CE4E5B9ull;
        h ^= h >> 29;
        return double(h >> 11) / 9007199254740992.0;
    }

    // The share of a pixel that is inked. (u, v) is the pixel's middle in
    // cells, `pixel` its width in cells.
    double inked(Tone::Pattern pattern, double u, double v, double density, double pixel)
    {
        if (density <= 0.002)
            return 0;
        if (density >= 0.998)
            return 1;
        const auto band = [pixel](double at, double width) {
            const double off = std::abs(at - std::floor(at) - 0.5);
            return clamp01(0.5 + (width / 2 - off) / std::max(1e-6, pixel));
        };
        switch (pattern) {
        case Tone::Pattern::Dots: {
            const double cu = std::cos(2 * kPi * (u - 0.5)), cv = std::cos(2 * kPi * (v - 0.5));
            const double f = cu + cv;
            const double threshold = dotThresholds()[size_t(density * 256 + 0.5)];
            const double slope = 2 * kPi * std::sqrt(std::max(0.08, 2 - cu * cu - cv * cv));
            return clamp01(0.5 + (f - threshold) / (slope * std::max(1e-6, pixel)));
        }
        case Tone::Pattern::Lines:
            return band(v, density);
        case Tone::Pattern::Crosses: {
            const double width = 1 - std::sqrt(1 - density);
            return 1 - (1 - band(u, width)) * (1 - band(v, width));
        }
        case Tone::Pattern::Sand: {
            // Grains a third of a cell wide, looked at in four places.
            double sum = 0;
            for (int i = 0; i < 4; ++i) {
                const double du = ((i & 1) ? 0.25 : -0.25) * pixel, dv = ((i & 2) ? 0.25 : -0.25) * pixel;
                sum += grain((long long)std::floor((u + du) * 3), (long long)std::floor((v + dv) * 3)) < density;
            }
            return sum / 4;
        }
        }
        return density;
    }

    const char *const kIds[] = { "dots", "lines", "crosses", "sand" };

} // namespace

QStringList Tone::patternIds()
{
    return { kIds[0], kIds[1], kIds[2], kIds[3] };
}

QStringList Tone::patternNames()
{
    return { words("Dots"), words("Lines"), words("Crosses"), words("Sand") };
}

QJsonObject Tone::toJson() const
{
    return { { "pattern", patternIds().value(int(pattern)) }, { "lpi", lpi }, { "dpi", dpi }, { "angle", angle },
        { "density", density }, { "colour", colour.name() } };
}

Tone Tone::fromJson(const QJsonObject &o)
{
    Tone t;
    t.pattern = Pattern(std::max(0, int(patternIds().indexOf(o.value("pattern").toString()))));
    t.lpi = std::clamp(o.value("lpi").toDouble(t.lpi), 5.0, 200.0);
    t.dpi = std::clamp(o.value("dpi").toDouble(t.dpi), 36.0, 2400.0);
    t.angle = std::clamp(o.value("angle").toDouble(t.angle), -360.0, 360.0);
    t.density = std::clamp(o.value("density").toDouble(t.density), -1.0, 100.0);
    const QColor c(o.value("colour").toString());
    if (c.isValid())
        t.colour = c;
    return t;
}

std::optional<Tone> toneOf(const Layer &layer)
{
    const QJsonValue v = layer.comic.value(QStringLiteral("tone"));
    return v.isObject() ? std::optional<Tone>(Tone::fromJson(v.toObject())) : std::nullopt;
}

void applyTone(QImage &image, const Tone &tone, const QTransform &stageToPixel)
{
    bool ok = false;
    const QTransform back = stageToPixel.inverted(&ok);
    if (!ok || image.isNull())
        return;
    if (image.format() != QImage::Format_ARGB32_Premultiplied)
        image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const double a = tone.angle * kPi / 180, cell = tone.cell();
    const double ca = std::cos(a) / cell, sa = std::sin(a) / cell;
    // One pixel in cells.
    const double pixel = std::sqrt(std::abs(back.determinant())) / cell;
    // Where cells are too small for the pixels to show them, the pattern
    // becomes the flat grey it looks like from afar: no moiré.
    const double flat = clamp01((pixel - 0.3) / 0.25);
    const int red = tone.colour.red(), green = tone.colour.green(), blue = tone.colour.blue();
    for (int y = 0; y < image.height(); ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const QRgb p = row[x];
            const int alpha = qAlpha(p);
            if (!alpha)
                continue;
            const double shown = alpha / 255.0;
            double density, cover;
            if (tone.density < 0) {
                // Darkness of the paint, as much as there is of it.
                density = shown - (qRed(p) * 0.299 + qGreen(p) * 0.587 + qBlue(p) * 0.114) / 255.0;
                cover = 1;
            } else {
                density = tone.density / 100;
                cover = shown;
            }
            density = clamp01(density);
            double ink = density;
            if (flat < 1) {
                const QPointF at = back.map(QPointF(x + 0.5, y + 0.5));
                const double u = at.x() * ca + at.y() * sa, v = at.y() * ca - at.x() * sa;
                ink = inked(tone.pattern, u, v, density, pixel);
                ink += (density - ink) * flat;
            }
            const int out = int(clamp01(ink * cover) * 255 + 0.5);
            row[x] = qRgba((red * out + 127) / 255, (green * out + 127) / 255, (blue * out + 127) / 255, out);
        }
    }
}

void setTone(Document &doc, Uid layer, const std::optional<Tone> &tone, const QString &mergeKey)
{
    const Layer *l = doc.layer(layer);
    if (!l || !l->isDrawingLayer())
        return;
    doc.modifyLayer(
        layer, words("Screentone"),
        [&tone](Layer &at) {
            if (tone)
                at.comic.insert(QStringLiteral("tone"), tone->toJson());
            else
                at.comic.remove(QStringLiteral("tone"));
        },
        mergeKey);
}

Uid addToneLayer(Document &doc, const Tone &tone, double grey)
{
    const Layer *current = doc.currentLayer();
    const Layer *parent = current && current->parent && !current->parent->isEffectivelyLocked() ? current->parent
                                                                                               : doc.rootLayer();
    const int index = current && current->parent == parent ? current->indexInParent() : 0;
    auto layer = std::make_unique<Layer>(LayerType::Drawing, doc.scene().uniqueLayerName(words("Screentone")));
    layer->uid = newUid();
    layer->comic = { { QStringLiteral("tone"), tone.toJson() } };
    Drawing d;
    d.name = QStringLiteral("1");
    const SelectionMask &chosen = doc.selection();
    if (!chosen.isEmpty()) {
        const int value = int((100 - std::clamp(grey, 0.0, 100.0)) * 2.55 + 0.5);
        const QRect area
            = (chosen.outsideSelected ? doc.scene().cameraRect() : chosen.bounds()).toAlignedRect();
        QImage paint(area.size(), QImage::Format_ARGB32_Premultiplied);
        if (!paint.isNull()) {
            for (int y = 0; y < paint.height(); ++y) {
                QRgb *row = reinterpret_cast<QRgb *>(paint.scanLine(y));
                for (int x = 0; x < paint.width(); ++x) {
                    const int a = chosen.valueAt(QPointF(area.left() + x + 0.5, area.top() + y + 0.5));
                    const int v = value * a / 255;
                    row[x] = qRgba(v, v, v, a);
                }
            }
            BitmapCanvas &bitmap = d.layer(ArtLayer::Line).bitmap;
            bitmap.setImage(paint);
            bitmap.origin = area.topLeft();
        }
    }
    layer->drawings[d.name] = d;
    layer->resizeExposure(doc.scene().frameCount);
    for (QString &cell : layer->exposure)
        cell = d.name;
    layer->followLength = true;
    Layer *added = doc.insertLayer(std::move(layer), parent->uid, index, words("Screentone Layer"));
    if (!added)
        return 0;
    const Uid uid = added->uid;
    doc.setCurrentLayer(uid);
    return uid;
}

} // namespace wp::comic
