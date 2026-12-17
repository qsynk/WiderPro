#include "panels/CelPreview.h"

#include "render/Renderer.h"

#include <QBuffer>
#include <QObject>

namespace wp {
QString celPreview(const Scene &scene, const Layer *layer, int frame)
{
    if (!layer || !layer->isDrawingLayer() || frame < 0 || frame >= scene.frameCount)
        return { };
    const auto *drawing = layer->drawingAt(frame);
    if (!drawing)
        return { };
    const QImage img = Renderer::renderThumbnail(
        *layer, *drawing, scene.palettes, { 160, 108 }, QColor(240, 240, 240));
    QBuffer png;
    if (!png.open(QIODevice::WriteOnly) || !img.save(&png, "PNG"))
        return { };
    const int first = layer->exposureStart(frame);
    int last = frame;
    while (last + 1 < layer->exposure.size() && layer->exposure[last + 1] == drawing->name)
        ++last;
    const auto label = QObject::tr("%1 · %2 · Frames %3–%4")
                           .arg(layer->name, drawing->name)
                           .arg(first + 1)
                           .arg(last + 1);
    return QStringLiteral("<img src=\"data:image/png;base64,%1\"><br>%2")
        .arg(QString::fromLatin1(png.data().toBase64()), label.toHtmlEscaped());
}
} // namespace wp
