#include "panels/layers/InstanceThumbnail.h"

#include "core/Layer.h"
#include "core/Scene.h"
#include "core/Symbols.h"
#include "render/Generators.h"
#include "render/Renderer.h"

#include <QColor>
#include <QPainter>

#include <algorithm>

namespace wp {

bool hasOwnThumbnail(const Layer &layer)
{
    return layer.type == LayerType::Instance || layer.type == LayerType::Generator;
}

QString thumbnailName(const Scene &scene, const Layer &layer, int frame)
{
    if (layer.type == LayerType::Generator)
        return QStringLiteral("@generator");
    if (layer.type != LayerType::Instance)
        return layer.drawingNameAt(frame);
    const Scene *symbol = symbols::find(scene, layer.instance.symbol);
    if (!symbol)
        return {};
    return QStringLiteral("@%1/%2")
        .arg(layer.instance.symbol)
        .arg(layer.instance.localFrame(frame, symbol->frameCount));
}

QImage ownThumbnail(
    const Scene &scene, const Layer &layer, int frame, const QSize &size, const QColor &paper)
{
    const bool made = layer.type == LayerType::Generator;
    const Scene *symbol = made ? nullptr : symbols::find(scene, layer.instance.symbol);
    if ((!symbol && !made) || size.isEmpty())
        return {};
    // Drawn small as the symbol's own stage, then cut to what is on it.
    const QRectF stage = made ? QRectF(0, 0, scene.width, scene.height) : symbol->cameraRect();
    const double scale = 320.0 / std::max({ 1.0, stage.width(), stage.height() });
    QImage whole((stage.size() * scale).toSize().expandedTo(QSize(1, 1)),
        QImage::Format_ARGB32_Premultiplied);
    whole.fill(Qt::transparent);
    {
        QPainter p(&whole);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(scale, scale);
        if (made) {
            // As the camera sees it, wherever the camera has gone to.
            const QTransform camera = scene.cameraMatrixAt(frame);
            const QRectF seen(-stage.width() / 2, -stage.height() / 2, stage.width(), stage.height());
            p.translate(-seen.topLeft());
            p.setTransform(camera.inverted(), true);
            renderGenerator(p, scene, layer, frame, camera.map(QPolygonF(seen)));
        } else {
            p.translate(-stage.topLeft());
            Renderer::Options options;
            options.palettes = &scene.palettes;
            Renderer::drawLayer(p, *symbol, *symbol->root,
                layer.instance.localFrame(frame, symbol->frameCount), options);
        }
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
