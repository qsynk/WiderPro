#include "core/Scene.h"

#include <QCoreApplication>
#include <QSet>

namespace wp {

Scene::Scene()
    : name(QCoreApplication::translate("wp", "Untitled"))
    , root(std::make_unique<Layer>(LayerType::Group, QStringLiteral("Root")))
{
}

Scene::~Scene() = default;

QTransform Scene::cameraToOutput(double frame, double outputScale) const
{
    // Inverse of the camera's transform, then shift the frame centre to the image centre.
    const QTransform cam = camera.matrixAt(frame);
    QTransform t = cam.inverted();
    t *= QTransform::fromTranslate(width / 2.0, height / 2.0);
    t *= QTransform::fromScale(outputScale, outputScale);
    return t;
}

Layer *Scene::findLayer(Uid uid) const
{
    if (!uid)
        return nullptr;
    Layer *found = nullptr;
    forEachLayer([&](Layer *l) {
        if (!found && l->uid == uid)
            found = l;
    });
    return found;
}

static void collect(Layer *parent, bool visibleRowsOnly, QVector<Layer *> &out)
{
    for (auto &child : parent->children) {
        out.push_back(child.get());
        if (!visibleRowsOnly || child->expanded)
            collect(child.get(), visibleRowsOnly, out);
    }
}

QVector<Layer *> Scene::layersInOrder(bool visibleRowsOnly) const
{
    QVector<Layer *> out;
    collect(root.get(), visibleRowsOnly, out);
    return out;
}

QVector<Layer *> Scene::drawingLayers() const
{
    QVector<Layer *> out;
    for (Layer *l : layersInOrder())
        if (l->isDrawingLayer())
            out.push_back(l);
    return out;
}

void Scene::forEachLayer(const std::function<void(Layer *)> &fn) const
{
    for (Layer *l : layersInOrder())
        fn(l);
}

void Scene::setFrameCount(int count)
{
    frameCount = std::max(1, count);
    root->resizeExposure(frameCount);
}

QString Scene::uniqueLayerName(const QString &base) const
{
    QSet<QString> used;
    for (Layer *l : layersInOrder())
        used.insert(l->name);
    if (!used.contains(base))
        return base;
    for (int i = 2;; ++i) {
        const QString candidate = QStringLiteral("%1 %2").arg(base).arg(i);
        if (!used.contains(candidate))
            return candidate;
    }
}

std::unique_ptr<Scene> Scene::createDefault()
{
    auto scene = std::make_unique<Scene>();
    scene->palettes.palettes.push_back(Palette::createDefault());
    auto layer
        = std::make_unique<Layer>(LayerType::Drawing, QCoreApplication::translate("wp", "Drawing"));
    scene->root->addChild(std::move(layer));
    scene->setFrameCount(scene->frameCount);
    return scene;
}

} // namespace wp
