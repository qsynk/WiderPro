#include "tools/inkpaint/ColourFill.h"

#include "geom/FillAlgorithm.h"
#include "widerpro_rs.h"

#include <QPainter>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace wp::paintops {
QImage colourRegion(const QImage &image, QPoint seed, int tolerance, int gap,
    const RegionOptions &options, const QTransform &pixelToStage)
{
    if (image.isNull() || !image.rect().contains(seed))
        return { };
    const auto w = std::size_t(image.width());
    const auto n = w * std::size_t(image.height());
    if (n > 64 * 1024 * 1024)
        return { };
    const auto packed = image.bytesPerLine() == image.width() * 4 ? image : image.copy();
    std::vector<std::uint8_t> bytes(n);
    const auto flags
        = (options.darkest ? 1u : 0u) | (options.similar ? 2u : 0u) | (options.outside ? 4u : 0u);
    if (!wp_colour_fill(reinterpret_cast<const std::uint32_t *>(packed.constBits()), n, w,
            std::size_t(seed.y()) * w + std::size_t(seed.x()),
            std::uint8_t(std::clamp(tolerance, 0, 255)), std::size_t(std::clamp(gap, 0, 256)),
            flags, bytes.data()))
        return { };
    QImage mask(image.size(), QImage::Format_Grayscale8);
    if (mask.isNull())
        return { };
    for (int y = 0; y < image.height(); ++y) {
        auto *row = mask.scanLine(y);
        std::memcpy(row, bytes.data() + std::size_t(y) * w, w);
        if (!gap)
            continue;
        for (int x = 0; x < image.width(); ++x) {
            if (row[x] != 2)
                continue;
            row[x] = 0;
            if (options.helpers && options.helpers->size() < 4096)
                options.helpers->append(pixelToStage.map(QLineF(x, y + 0.5, x + 1, y + 0.5)));
        }
    }
    return mask;
}
}

namespace wp::paintops {
// The outside of an unbounded drawing has no natural limit. Sample the
// camera quadrilateral and convert the mask back to editable fill rings.
QPainterPath exteriorPath(const QVector<QPainterPath> &shapes, const QVector<QPolygonF> &thin,
    const QPolygonF &frame, double gap, const RegionOptions &options, const QTransform &toStage)
{
    if (frame.size() < 4)
        return { };
    const double w = QLineF(frame[0], frame[1]).length();
    const double h = QLineF(frame[1], frame[2]).length();
    if (!(w > 0 && h > 0 && std::isfinite(w) && std::isfinite(h)))
        return { };
    const double scale = std::min(2., 4096. / std::max(w, h));
    const int width = std::max(1, qRound(w * scale)), height = std::max(1, qRound(h * scale));
    const QPolygonF corners { QPointF(0, 0), QPointF(width, 0), QPointF(width, height),
        QPointF(0, height) };
    QTransform fromLocal;
    if (!QTransform::quadToQuad(frame.mid(0, 4), corners, fromLocal))
        return { };
    QImage image(width, height, QImage::Format_ARGB32_Premultiplied);
    if (image.isNull())
        return { };
    image.fill(Qt::transparent);
    {
        QPainter painter(&image);
        painter.setTransform(fromLocal);
        for (const auto &path : shapes)
            painter.fillPath(path, Qt::black);
        painter.setPen(QPen(Qt::black, 1.5 / scale));
        for (const auto &line : thin)
            painter.drawPolyline(line);
    }
    QPoint seed(-1, -1);
    for (int y = 0; y < height && seed.x() < 0; ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < width; ++x)
            if (!row[x]) {
                seed = { x, y };
                break;
            }
    }
    const auto local = fromLocal.inverted();
    const auto mask = colourRegion(
        image, seed, 0, qRound(std::clamp(scale * gap, 0., 256.)), options, local * toStage);
    if (mask.isNull())
        return { };
    QPainterPath result;
    for (const auto &poly : geom::traceMask(mask)) {
        result.addPolygon(local.map(poly));
        result.closeSubpath();
    }
    return result;
}
}
