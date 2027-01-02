#include "core/Scene.h"
#include "core/Symbols.h"
#include "core/rig/Rig.h"

#include <QCoreApplication>
#include <QSet>

#include <atomic>

#include <cmath>

namespace wp {

Scene::Scene()
    : name(QCoreApplication::translate("wp", "Untitled"))
    , root(std::make_unique<Layer>(LayerType::Group, QStringLiteral("Root")))
{
    root->stage = this;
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
    return camera::pose(*this, rig.cameraAt(frame), frame);
}

QTransform Scene::shakeAt(double frame) const
{
    const CameraShake &s = cameraShake;
    if (!s.enabled || frame < s.startFrame || (s.endFrame >= 0 && frame > s.endFrame))
        return {};
    double strength = 1.0;
    if (s.decay > 0 && s.endFrame > s.startFrame)
        strength = std::pow(
            1.0 - (frame - s.startFrame) / double(s.endFrame - s.startFrame + 1), s.decay);
    const double t = frame / std::max(1.0, fps) * s.frequency;
    QTransform shake;
    shake.translate(valueNoise(s.seed, t) * s.amplitude * strength,
        valueNoise(s.seed + 17, t + 31.7) * s.amplitude * strength);
    shake.rotate(valueNoise(s.seed + 41, t + 7.3) * s.rotation * strength);
    return shake;
}

static Layer *findIn(const Layer *parent, Uid uid)
{
    for (const auto &child : parent->children) {
        if (child->uid == uid)
            return child.get();
        if (Layer *found = findIn(child.get(), uid))
            return found;
    }
    return nullptr;
}

Layer *Scene::findLayer(Uid uid) const
{
    // Called a lot (panels, commands): walk the tree directly and stop at
    // the first match instead of listing every layer.
    return uid && root ? findIn(root.get(), uid) : nullptr;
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
        if (l->isDrawingLayer() && !l->selectionStore)
            out.push_back(l);
    return out;
}

namespace {
std::atomic<bool> g_includeCorrections { false };
}

bool Scene::includeCorrectionsInOutput()
{
    return g_includeCorrections.load();
}

void Scene::setIncludeCorrectionsInOutput(bool on)
{
    g_includeCorrections.store(on);
}

QVector<Layer *> Scene::outputDrawingLayers() const
{
    QVector<Layer *> out;
    for (Layer *l : drawingLayers())
        if (!l->correction || includeCorrectionsInOutput())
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
    // One pass, no string building per candidate: scenes reach thousands of
    // layers, and imports add them one by one.
    bool baseUsed = false;
    QSet<int> numbers; // N of every "base N" already in use
    const QString prefix = base + QLatin1Char(' ');
    for (Layer *l : layersInOrder()) {
        if (l->name == base) {
            baseUsed = true;
        } else if (l->name.startsWith(prefix)) {
            bool ok = false;
            const int n = QStringView(l->name).mid(prefix.size()).toInt(&ok);
            if (ok && n >= 2 && QString::number(n).size() == l->name.size() - prefix.size())
                numbers.insert(n);
        }
    }
    if (!baseUsed)
        return base;
    int i = 2;
    while (numbers.contains(i))
        ++i;
    return prefix + QString::number(i);
}

namespace {
std::unique_ptr<Scene> copyScene(const Scene &src, const int *onlyFrame, bool others = true)
{
    auto c = std::make_unique<Scene>();
    c->name = src.name;
    c->width = src.width;
    c->height = src.height;
    c->fps = src.fps;
    c->frameCount = src.frameCount;
    c->backgroundColor = src.backgroundColor;
    c->palettes = src.palettes;
    c->camera = src.camera;
    c->cameraShake = src.cameraShake;
    c->rig = src.rig;
    c->guides = src.guides;
    c->timesheet = src.timesheet;
    c->sound = src.sound;
    c->cut = src.cut;
    c->layerSets = src.layerSets;
    c->colourModel = src.colourModel;
    c->marks = src.marks;
    c->nodes = src.nodes;
    c->history = src.history;
    c->timelineName = src.timelineName;
    c->root = onlyFrame ? src.root->cloneForFrame(*onlyFrame) : src.root->clone(false);
    c->root->stage = c.get();
    c->kind = src.kind;
    c->pageNotes = src.pageNotes;
    c->pageSeconds = src.pageSeconds;
    c->shotAction = src.shotAction;
    c->shotDialogue = src.shotDialogue;
    c->symbol = src.symbol;
    c->symbolId = src.symbolId;
    c->symbolFolder = src.symbolFolder;
    if (!others) {
        if (src.symbol)
            return c;
        // One page still needs what its instances show, whole: they count their
        // own frames.
        const Scene &book = src.book ? *src.book : src;
        for (const auto &[name, other] : book.otherTimelines)
            if (other->symbol && other.get() != &src)
                c->otherTimelines.emplace(name, copyScene(*other, nullptr, false));
        for (auto &[name, other] : c->otherTimelines)
            other->otherTimelines.clear();
        symbols::link(*c);
        return c;
    }
    c->pageOrder = src.pageOrder;
    for (const auto &[name, other] : src.otherTimelines)
        c->otherTimelines.emplace(name, copyScene(*other, other->symbol ? nullptr : onlyFrame));
    symbols::link(*c);
    return c;
}
} // namespace

int Scene::contentEnd() const
{
    int end = -1;
    forEachLayer([this, &end](Layer *l) {
        for (int f = std::min(int(l->exposure.size()), frameCount) - 1; f > end; --f)
            if (!l->exposure[f].isEmpty()) {
                end = f;
                break;
            }
        const QList<int> keys = rig::keys(*l);
        for (int k : keys)
            if (k > end && k < frameCount)
                end = k;
    });
    return end;
}

std::unique_ptr<Scene> Scene::snapshot() const
{
    return copyScene(*this, nullptr);
}

std::unique_ptr<Scene> Scene::snapshotForFrame(int frame) const
{
    return copyScene(*this, &frame);
}

std::unique_ptr<Scene> Scene::snapshotOfPage(int frame) const
{
    return copyScene(*this, &frame, false);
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
