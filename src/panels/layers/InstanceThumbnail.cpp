#include "panels/layers/InstanceThumbnail.h"

#include "core/Layer.h"
#include "core/Scene.h"
#include "core/Symbols.h"
#include "render/Renderer.h"

#include <QColor>
#include <QPainter>

#include <algorithm>

namespace wp {

QString thumbnailName(const Scene &scene, const Layer &layer, int frame)
{
    if (layer.type != LayerType::Instance)
        return layer.drawingNameAt(frame);
    const Scene *symbol = symbols::find(scene, layer.instance.symbol);
    if (!symbol)
        return {};
    return QStringLiteral("@%1/%2")
        .arg(layer.instance.symbol)
        .arg(layer.instance.localFrame(frame, symbol->frameCount));
}

QImage instanceThumbnail(
    const Scene &scene, const Layer &layer, int frame, const QSize &size, const QColor &paper)
{
    const Scene *symbol = symbols::find(scene, layer.instance.symbol);
    if (!symbol || size.isEmpty())
        return {};
    // Drawn small as the symbol's own stage, then cut to what is on it.
    const QRectF stage = symbol->cameraRect();
    const double scale = 320.0 / std::max({ 1.0, stage.width(), stage.height() });
    QImage whole((stage.size() * scale).toSize().expandedTo(QSize(1, 1)),
        QImage::Format_ARGB32_Premultiplied);
    whole.fill(Qt::transparent);
    {
        QPainter p(&whole);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(scale, scale);
        p.translate(-stage.topLeft());
        Renderer::Options options;
        options.palettes = &scene.palettes;
        Renderer::drawLayer(p, *symbol, *symbol->root,
            layer.instance.localFrame(frame, symbol->frameCount), options);
    }
    QRect used;
    for (int y = 0; y < whole.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(whole.constScanLine(y));
        for (int x = 0; x < whole.width(); ++x)
            if (qAlpha(line[x]))
                used |= QRect(x, y, 1, 1);
    }
    if (used.isEmpty())
        return {};
    QImage out(size, QImage::Format_ARGB32_Premultiplied);
    out.fill(paper);
    QPainter p(&out);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const QSizeF fit = QSizeF(used.size()).scaled(QSizeF(size) - QSizeF(2, 2), Qt::KeepAspectRatio);
    p.drawImage(QRectF(QPointF((size.width() - fit.width()) / 2, (size.height() - fit.height()) / 2), fit),
        whole, QRectF(used));
    return out;
}

} // namespace wp
