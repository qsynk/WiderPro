#include "panels/colourmodel/ColourModelOps.h"

#include <QCoreApplication>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

namespace wp::colourmodel {

namespace {

// "Redmean" weighted distance, on a 0..255-like scale.
double colourDistance(const QColor &a, const QColor &b)
{
    const double rm = (a.red() + b.red()) / 2.0;
    const double dr = a.red() - b.red(), dg = a.green() - b.green(), db = a.blue() - b.blue();
    return std::sqrt((2.0 + rm / 256.0) * dr * dr + 4.0 * dg * dg
               + (2.0 + (255.0 - rm) / 256.0) * db * db)
        / 3.0;
}

} // namespace

ColorId nearestSwatch(const PaletteList &palettes, const QColor &colour, double *distance)
{
    ColorId best = 0;
    double bestDist = 1e18;
    for (const Palette &p : palettes.palettes)
        for (const Swatch &s : p.swatches) {
            if (s.type != Swatch::Type::Solid || palettes.resolve(s.id) != &s)
                continue;
            const double d = colourDistance(s.color, colour);
            if (d < bestDist) {
                bestDist = d;
                best = s.id;
            }
        }
    if (distance)
        *distance = best ? bestDist : -1.0;
    return best;
}

QColor modelColourAt(const QImage &model, const QPointF &imagePos)
{
    const int x = int(std::floor(imagePos.x())), y = int(std::floor(imagePos.y()));
    if (model.isNull() || x < 0 || y < 0 || x >= model.width() || y >= model.height())
        return {};
    const QColor c = model.pixelColor(x, y);
    return c.alpha() < 128 ? QColor() : QColor(c.red(), c.green(), c.blue());
}

ColorId pickFromModel(Document &doc, const QPointF &imagePos, double *distance)
{
    const QColor c = modelColourAt(doc.scene().colourModel.image, imagePos);
    if (!c.isValid())
        return 0;
    const ColorId id = nearestSwatch(doc.scene().palettes, c, distance);
    if (id)
        doc.setCurrentColor(id);
    return id;
}

QVector<QColor> extractColours(const QImage &imageIn, Method method, int maxColours)
{
    QVector<QColor> out;
    if (imageIn.isNull())
        return out;
    const int cap = std::clamp(maxColours, 1, kMaxModelColours);
    // Sample at most ~40000 pixels, evenly.
    const QImage image = imageIn.convertToFormat(QImage::Format_ARGB32);
    // A 2D grid, so no column or row is skipped by a stride that divides the width.
    const qint64 total = qint64(image.width()) * image.height();
    const double step = std::max(1.0, std::sqrt(double(total) / 40000.0));
    std::vector<QRgb> px;
    for (double fy = 0; fy < image.height(); fy += step) {
        const QRgb *row = reinterpret_cast<const QRgb *>(image.constScanLine(int(fy)));
        for (double fx = 0; fx < image.width(); fx += step) {
            const QRgb p = row[int(fx)];
            if (qAlpha(p) >= 128)
                px.push_back(p);
        }
    }
    if (px.empty())
        return out;

    if (method == Method::UniqueColours) {
        // 4 bits per channel bins; each bin reports the mean of its pixels.
        struct Bin {
            qint64 n = 0, r = 0, g = 0, b = 0;
        };
        std::map<int, Bin> bins;
        for (QRgb p : px) {
            Bin &b = bins[((qRed(p) >> 4) << 8) | ((qGreen(p) >> 4) << 4) | (qBlue(p) >> 4)];
            ++b.n;
            b.r += qRed(p);
            b.g += qGreen(p);
            b.b += qBlue(p);
        }
        std::vector<Bin> list;
        for (const auto &kv : bins)
            list.push_back(kv.second);
        std::stable_sort(list.begin(), list.end(), [](const Bin &a, const Bin &b) { return a.n > b.n; });
        for (const Bin &b : list) {
            if (out.size() >= cap)
                break;
            out.push_back(QColor(int(b.r / b.n), int(b.g / b.n), int(b.b / b.n)));
        }
        return out;
    }

    // K-means with a deterministic farthest-point start.
    const int k = std::min<int>(cap, int(px.size()));
    std::vector<std::array<double, 3>> centres;
    auto rgb = [](QRgb p) { return std::array<double, 3> { double(qRed(p)), double(qGreen(p)), double(qBlue(p)) }; };
    auto dist2 = [](const std::array<double, 3> &a, const std::array<double, 3> &b) {
        const double x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
        return x * x + y * y + z * z;
    };
    centres.push_back(rgb(px[0]));
    while (int(centres.size()) < k) {
        double far = -1;
        size_t farIdx = 0;
        for (size_t i = 0; i < px.size(); ++i) {
            double nearest = 1e18;
            for (const auto &c : centres)
                nearest = std::min(nearest, dist2(rgb(px[i]), c));
            if (nearest > far) {
                far = nearest;
                farIdx = i;
            }
        }
        if (far <= 0)
            break; // Fewer distinct colours than clusters
        centres.push_back(rgb(px[farIdx]));
    }
    std::vector<int> assign(px.size(), 0);
    std::vector<qint64> count(centres.size());
    for (int iter = 0; iter < 10; ++iter) {
        std::vector<std::array<double, 3>> sum(centres.size(), { 0, 0, 0 });
        std::fill(count.begin(), count.end(), 0);
        for (size_t i = 0; i < px.size(); ++i) {
            const auto c = rgb(px[i]);
            double bd = 1e18;
            int bi = 0;
            for (size_t j = 0; j < centres.size(); ++j) {
                const double d = dist2(c, centres[j]);
                if (d < bd) {
                    bd = d;
                    bi = int(j);
                }
            }
            assign[i] = bi;
            ++count[size_t(bi)];
            for (int a = 0; a < 3; ++a)
                sum[size_t(bi)][size_t(a)] += c[size_t(a)];
        }
        for (size_t j = 0; j < centres.size(); ++j)
            if (count[j])
                for (int a = 0; a < 3; ++a)
                    centres[j][size_t(a)] = sum[j][size_t(a)] / double(count[j]);
    }
    std::vector<size_t> order(centres.size());
    for (size_t j = 0; j < order.size(); ++j)
        order[j] = j;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return count[a] > count[b]; });
    for (size_t j : order)
        if (count[j] > 0)
            out.push_back(QColor(int(std::lround(centres[j][0])), int(std::lround(centres[j][1])),
                int(std::lround(centres[j][2]))));
    return out;
}

Uid createPaletteFromModel(Document &doc, Method method, int maxColours, const QString &name)
{
    const QVector<QColor> colours
        = extractColours(doc.scene().colourModel.image, method, maxColours);
    if (colours.isEmpty())
        return 0;
    Palette p;
    p.uid = newUid();
    p.name = name.isEmpty() ? QCoreApplication::translate("wp::ColourModel", "Colour Model") : name;
    for (int i = 0; i < colours.size(); ++i)
        p.addSolid(QCoreApplication::translate("wp::ColourModel", "Model %1").arg(i + 1), colours[i]);
    const Uid uid = p.uid;
    doc.modifyPalettes(QCoreApplication::translate("wp::ColourModel", "Palette from Colour Model"),
        [p](PaletteList &pl) { pl.palettes.push_back(p); });
    return uid;
}

} // namespace wp::colourmodel
