#include "app/CelReferences.h"

#include "io/ProjectIO.h"
#include "io/episode/Episode.h"
#include "render/Renderer.h"

#include <QFileInfo>
#include <QImageReader>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace wp::references {
namespace {
    constexpr int maxSide = 2048;
    bool valid(const QImage &image)
    {
        return !image.isNull() && image.width() <= maxSide && image.height() <= maxSide;
    }
}

QImage capture(const Scene &scene, const Layer *layer, int frame)
{
    if (frame < 0 || frame >= scene.frameCount || scene.width <= 0 || scene.height <= 0)
        return { };
    const double scale = std::min(1., double(maxSide) / std::max(scene.width, scene.height));
    QImage image(std::max(1, qRound(scene.width * scale)),
        std::max(1, qRound(scene.height * scale)), QImage::Format_ARGB32_Premultiplied);
    if (image.isNull())
        return { };
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.setTransform(scene.cameraToOutput(frame, scale));
    Renderer::Options opt;
    opt.drawBackground = false;
    opt.ignoreVisibility = layer != nullptr;
    Renderer::drawLayer(p, scene, layer ? *layer : *scene.root, frame, opt);
    p.end();
    return image;
}

QString readImage(const QString &path, QImage *out)
{
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const auto size = reader.size();
    if (!size.isValid() || size.isEmpty() || qint64(size.width()) * size.height() > (64LL << 20))
        return QObject::tr("The reference image is unreadable or too large.");
    if (std::max(size.width(), size.height()) > maxSide)
        reader.setScaledSize(size.scaled(maxSide, maxSide, Qt::KeepAspectRatio));
    const auto img = reader.read().convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (!valid(img))
        return QObject::tr("Could not read the reference image.");
    *out = img;
    return { };
}

QString loadNeighbours(Document &doc, const QString &episodePath)
{
    io::Episode ep;
    QString error;
    if (!io::loadEpisode(episodePath, &ep, &error))
        return error;
    const auto dir = QFileInfo(episodePath).absolutePath();
    const auto here = QFileInfo(doc.filePath()).canonicalFilePath();
    int index = -1;
    for (int i = 0; i < ep.cuts.size() && !here.isEmpty(); ++i) {
        const auto file = io::resolveCutPath(dir, ep.cuts[i].file);
        if (QFileInfo(file).canonicalFilePath() == here) {
            index = i;
            break;
        }
    }
    if (index < 0)
        return QObject::tr("The current saved project is not in this episode.");
    if (ep.cuts.size() == 1)
        return QObject::tr("There are no neighbouring cuts in this episode.");
    auto settings = doc.onionSkin();
    settings.previousCut = { };
    settings.nextCut = { };
    for (int delta : { -1, 1 }) {
        const int i = index + delta;
        if (i < 0 || i >= ep.cuts.size())
            continue;
        const auto path = io::resolveCutPath(dir, ep.cuts[i].file);
        if (!QFileInfo(path).isFile())
            return QObject::tr("Missing neighbouring cut %1").arg(path);
        auto scene = io::loadScene(path, &error);
        if (!scene)
            return error.isEmpty() ? QObject::tr("Could not read %1").arg(path) : error;
        auto &img = delta < 0 ? settings.previousCut : settings.nextCut;
        img = capture(*scene, nullptr, delta < 0 ? scene->frameCount - 1 : 0);
        if (img.isNull())
            return QObject::tr("Could not render %1").arg(path);
    }
    settings.enabled = true;
    if (!settings.previousCut.isNull())
        settings.previous = std::max(1, settings.previous);
    if (!settings.nextCut.isNull())
        settings.next = std::max(1, settings.next);
    doc.setOnionSkin(settings);
    return { };
}

QString apply(Document &doc, const QVector<CelReference> &refs)
{
    QString error;
    if (!doc.canEditCurrentLayer(&error))
        return error;
    if (!doc.currentDrawing() || doc.editingMask())
        return QObject::tr("Select a drawing first.");
    if (refs.size() > 8)
        return QObject::tr("A cel can have up to eight references.");
    for (const auto &ref : refs)
        if (!valid(ref.image) || !std::isfinite(ref.opacity) || ref.opacity < 0 || ref.opacity > 1)
            return QObject::tr("Invalid cel reference.");
    auto drawing = *doc.currentDrawing();
    drawing.references = refs;
    doc.setDrawing(doc.currentLayerUid(), drawing, QObject::tr("Edit Cel References"));
    if (!refs.isEmpty() && !doc.viewOptions().lightTable) {
        auto view = doc.viewOptions();
        view.lightTable = true;
        doc.setViewOptions(view);
    }
    return { };
}

void paint(QPainter &p, const Document &doc)
{
    const auto &s = doc.scene();
    const int frame = doc.currentFrame();
    const auto &onion = doc.onionSkin();
    const auto *layer = doc.currentLayer();
    const auto *d = layer && doc.viewOptions().lightTable
        ? layer->drawingAt(layer->sourceFrame(frame))
        : nullptr;
    if ((!d || d->references.isEmpty())
        && (!onion.enabled || (onion.previousCut.isNull() && onion.nextCut.isNull())))
        return;
    p.save();
    p.setTransform(s.cameraMatrixAt(frame) * p.transform());
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    auto draw = [&](const QImage &img, double alpha) {
        if (img.isNull() || alpha <= 0)
            return;
        const auto size = QSizeF(img.size()).scaled(s.cameraRect().size(), Qt::KeepAspectRatio);
        QRectF rect(QPointF(), size);
        rect.moveCenter(s.cameraRect().center());
        p.setOpacity(std::clamp(alpha, 0., 1.));
        p.drawImage(rect, img);
    };
    if (d)
        for (const auto &ref : d->references)
            if (ref.visible)
                draw(ref.image, ref.opacity);
    if (onion.enabled && !onion.cycle) {
        auto edge
            = [&](const QImage &img, int distance, int count, const QVector<double> &opacities) {
                  if (distance <= count)
                      draw(img, opacities.value(distance - 1, onion.opacity / distance));
              };
        edge(onion.previousCut, frame + 1, onion.previous, onion.previousOpacities);
        edge(onion.nextCut, s.frameCount - frame, onion.next, onion.nextOpacities);
    }
    p.restore();
}
} // namespace wp::references
