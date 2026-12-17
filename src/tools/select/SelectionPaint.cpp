#include "tools/select/SelectionPaint.h"

#include <QPainter>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <memory>

namespace wp::selops {

SelectionMask colourGamut(const QImage &image, QPoint seed, int tolerance, QPointF origin)
{
    if (image.isNull() || !image.rect().contains(seed))
        return { };
    const auto source = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QImage alpha(source.size(), QImage::Format_Alpha8);
    if (source.isNull() || alpha.isNull())
        return { };
    const QRgb ref = source.pixel(seed);
    const int limit = std::clamp(tolerance, 0, 255);
    for (int y = 0; y < source.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(source.constScanLine(y));
        auto *dst = alpha.scanLine(y);
        for (int x = 0; x < source.width(); ++x) {
            const QRgb p = row[x];
            dst[x] = std::abs(qRed(p) - qRed(ref)) <= limit
                    && std::abs(qGreen(p) - qGreen(ref)) <= limit
                    && std::abs(qBlue(p) - qBlue(ref)) <= limit
                    && std::abs(qAlpha(p) - qAlpha(ref)) <= limit
                ? 255
                : 0;
        }
    }
    return SelectionMask { alpha, origin }.trimmed();
}

bool selectGamut(Document &doc, QPointF point, Refer refer, int tolerance, SelectionMask::Op op)
{
    const auto area = workArea(doc.scene());
    if (!area.contains(point))
        return false;
    const auto origin = areaOrigin(area);
    const auto image = renderRefer(doc, refer, area);
    const auto mask = colourGamut(
        image, QPoint(qFloor(point.x()), qFloor(point.y())) - origin, tolerance, origin);
    if (mask.isEmpty())
        return false;
    doc.setSelection(doc.selection().combine(mask, op), QObject::tr("Select Colour Gamut"));
    return true;
}

BitmapCanvas selectionOutline(const SelectionMask &mask, double width, Alignment side, QColor color)
{
    if (mask.isEmpty() || !(width >= 1 && width <= 500) || !color.isValid() || !color.alpha())
        return { };
    const auto path = mask.outline();
    if (path.isEmpty())
        return { };
    const auto bounds = path.boundingRect().adjusted(-width - 1, -width - 1, width + 1, width + 1);
    if (bounds.width() > 32766 || bounds.height() > 32766
        || bounds.width() * bounds.height() > 64 * 1024 * 1024)
        return { };
    const QRect area = bounds.toAlignedRect();
    if (qint64(area.width()) * area.height() > 64 * 1024 * 1024)
        return { };
    QImage image(area.size(), QImage::Format_ARGB32_Premultiplied);
    if (image.isNull())
        return { };
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(-area.topLeft());
    if (side != Alignment::Centre) {
        QPainterPath clip = path;
        // An inverted selection encloses the unselected holes. Select All
        // instead uses its finite display rectangle as the border.
        const bool holes = mask.outsideSelected && !mask.alpha.isNull()
            && mask.alpha.sizeInBytes() > 0 &&
            [&] {
                for (int y = 0; y < mask.alpha.height(); ++y) {
                    const auto *row = mask.alpha.constScanLine(y);
                    if (std::any_of(row, row + mask.alpha.width(), [](uchar v) { return v < 128; }))
                        return true;
                }
                return false;
            }();
        if ((side == Alignment::Outside) != holes) {
            clip.setFillRule(Qt::OddEvenFill);
            clip.addRect(QRectF(area));
        }
        p.setClipPath(clip);
    }
    p.setPen(QPen(color, side == Alignment::Centre ? width : width * 2, Qt::SolidLine, Qt::RoundCap,
        Qt::RoundJoin));
    p.drawPath(path);
    p.end();
    return { image, area.topLeft(), 1 };
}

bool addOutline(Document &doc, double width, Alignment side)
{
    const auto color = doc.scene().palettes.colorOf(doc.currentColor());
    const auto result = selectionOutline(doc.selection(), width, side, color);
    if (result.isNull())
        return false;
    const auto name = QObject::tr("Outline Selection");
    auto layer = std::make_unique<Layer>(LayerType::Drawing, doc.scene().uniqueLayerName(name));
    auto &d = layer->drawings[QStringLiteral("1")];
    d.name = QStringLiteral("1");
    d.layer(ArtLayer::Line).bitmap = result;
    layer->exposure.resize(doc.scene().frameCount);
    layer->exposure[doc.currentFrame()] = d.name;
    return doc.insertLayer(std::move(layer), doc.rootLayer()->uid, 0, name) != nullptr;
}

} // namespace wp::selops
