#include "tools/StayInside.h"

#include "render/Renderer.h"
#include "tools/SelectionOps.h"
#include "tools/inkpaint/FillOps.h"

#include <QPainter>

#include <cmath>

namespace wp::stayinside {

Region regionAt(const Document &doc, Refer refer, const QPointF &startStage)
{
    Region out;
    const QRectF area = selops::workArea(doc.scene());
    const QPoint origin = selops::areaOrigin(area);
    QImage img;
    if (refer == Refer::Reference) {
        img = selops::renderRefer(doc, selops::Refer::Reference, area);
    } else {
        const Layer *current = doc.currentLayer();
        const QSize size(int(std::ceil(area.right())) - origin.x(), int(std::ceil(area.bottom())) - origin.y());
        if (size.isEmpty() || qint64(size.width()) * size.height() > 100'000'000)
            return out;
        img = QImage(size, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        Renderer::Options o;
        o.drawBackground = false;
        o.filter = [current](const Layer &l) { return &l != current && !l.draft; };
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.translate(-origin);
        Renderer::drawStage(p, doc.scene(), doc.currentFrame(), o);
    }
    if (img.isNull())
        return out;
    const QPoint seed(int(std::floor(startStage.x())) - origin.x(),
        int(std::floor(startStage.y())) - origin.y());
    if (!img.rect().contains(seed) || qAlpha(img.pixel(seed)) >= 8)
        return out; // Starting on a line or outside the work area: no limit
    const fillops::ReferRegion r
        = fillops::referRegion(img, QPointF(origin), startStage, 32, 0, 0, 0);
    if (!r.error.isEmpty() || r.mask.isEmpty())
        return out;
    out.restrict = true;
    out.mask = r.mask;
    return out;
}

std::function<double(const QPointF &)> coverage(const Region &region, const QTransform &localToStage,
    std::function<double(const QPointF &)> other)
{
    if (!region.restrict)
        return other;
    const SelectionMask mask = region.mask;
    return [mask, localToStage, other](const QPointF &local) {
        double c = mask.coverageAt(localToStage.map(local));
        if (other && c > 0)
            c *= other(local);
        return c;
    };
}

} // namespace wp::stayinside
