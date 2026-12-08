#include "core/Scene.h"

#include <QCoreApplication>
#include <QSet>

#include <cmath>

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
    const QTransform cam = cameraMatrixAt(frame);
    QTransform t = cam.inverted();
    t *= QTransform::fromTranslate(width / 2.0, height / 2.0);
    t *= QTransform::fromScale(outputScale, outputScale);
    return t;
}

namespace {

    // Smooth 1D value noise in [-1, 1].
    double valueNoise(int seed, double t)
    {
        auto hash = [seed](int i) {
            quint32 h = quint32(i) * 374761393u + quint32(seed) * 668265263u;
            h = (h ^ (h >> 13)) * 1274126177u;
            h ^= h >> 16;
            return double(h & 0xffffff) / double(0xffffff) * 2.0 - 1.0;
        };
        const int i = int(std::floor(t));
        const double f = t - i;
        const double u = f * f * (3.0 - 2.0 * f);
        return hash(i) * (1.0 - u) + hash(i + 1) * u;
    }

} // namespace

QTransform Scene::cameraMatrixAt(double frame) const
{
    const QTransform cam = camera.matrixAt(frame);
    const CameraShake &s = cameraShake;
    if (!s.enabled || frame < s.startFrame || (s.endFrame >= 0 && frame > s.endFrame))
        return cam;
    double strength = 1.0;
    if (s.decay > 0 && s.endFrame > s.startFrame)
        strength = std::pow(
            1.0 - (frame - s.startFrame) / double(s.endFrame - s.startFrame + 1), s.decay);
    const double t = frame / std::max(1.0, fps) * s.frequency;
    QTransform shake;
    shake.translate(valueNoise(s.seed, t) * s.amplitude * strength,
        valueNoise(s.seed + 17, t + 31.7) * s.amplitude * strength);
    shake.rotate(valueNoise(s.seed + 41, t + 7.3) * s.rotation * strength);
    return shake * cam;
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
