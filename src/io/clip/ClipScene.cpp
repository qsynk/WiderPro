#include "io/clip/ClipScene.h"

#include "core/Document.h"

#include <QCoreApplication>
#include <QFileInfo>

#include <algorithm>
#include <vector>

namespace wp::io {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::io::Clip", s);
}

struct Ctx {
    double scale = 1.0;
    QPointF centre;
    int frameCount = 1;
    ClipImportReport *report = nullptr;
};

void applyProps(Layer &layer, const clip::ClipLayer &src, ClipImportReport *rep)
{
    layer.visible = src.visible;
    layer.locked = src.locked;
    layer.draft = src.draft;
    layer.reference = src.reference;
    layer.clipToBelow = src.clipToBelow;
    bool exact = true;
    layer.blend = BlendMode(clip::blendModeFromClip(src.composite, &exact));
    if (!exact && rep)
        rep->warnings << tr("Layer \"%1\": blend mode %2 is not supported and became Normal.")
                             .arg(src.name)
                             .arg(src.composite);
    layer.transform.channel(Channel::Opacity).setBaseValue(src.opacity * 100.0 / 256.0);
}

std::unique_ptr<Layer> buildLayer(const clip::ClipLayer &src, const Ctx &ctx)
{
    ClipImportReport *rep = ctx.report;
    if (src.folder) {
        auto g = std::make_unique<Layer>(LayerType::Group, src.name);
        applyProps(*g, src, rep);
        for (const clip::ClipLayer &child : src.children)
            g->addChild(buildLayer(child, ctx)); // Top to bottom = front to back
        if (rep)
            ++rep->groups;
        return g;
    }
    auto layer = std::make_unique<Layer>(LayerType::Drawing, src.name);
    layer->artMode[int(ArtLayer::Colour)] = ArtMode::Bitmap;
    layer->resizeExposure(ctx.frameCount);
    const QString dn = QStringLiteral("1");
    Drawing d;
    d.name = dn;
    if (!src.image.isNull()) {
        BitmapCanvas &bm = d.layer(ArtLayer::Colour).bitmap;
        bm.setImage(src.image);
        bm.scale = ctx.scale;
        bm.origin = (QPointF(src.pos) - ctx.centre) * ctx.scale;
    }
    layer->drawings[dn] = d;
    layer->exposure = QVector<QString>(ctx.frameCount, dn);
    applyProps(*layer, src, rep);
    if (src.placeholder) {
        // Keep why it is empty visible in the timeline.
        layer->cellNotes[0] = tr("Clip Studio %1 (not imported)").arg(src.note);
        if (rep)
            ++rep->placeholders;
    }
    if (rep)
        ++rep->layers;
    return layer;
}

struct Built {
    std::vector<std::unique_ptr<Layer>> layers; // Front to back
    int sceneW = 0, sceneH = 0, frames = 0;
    double fps = 0;
};

bool build(const clip::ClipDocument &clip, const ClipImportOptions &opt, const Scene *cur, Built *out,
    ClipImportReport *rep, QString *error)
{
    if (clip.width <= 0 || clip.height <= 0) {
        if (error)
            *error = tr("Nothing to import.");
        return false;
    }
    Ctx ctx;
    ctx.report = rep;
    ctx.centre = QPointF(clip.width / 2.0, clip.height / 2.0);
    out->sceneW = cur ? cur->width : clip.width;
    out->sceneH = cur ? cur->height : clip.height;
    out->fps = cur ? cur->fps : 24.0;
    int frames = cur ? cur->frameCount : 24;
    if (opt.resizeScene || !cur) {
        out->sceneW = clip.width;
        out->sceneH = clip.height;
    } else {
        ctx.scale = std::min(double(out->sceneW) / clip.width, double(out->sceneH) / clip.height);
    }
    if (clip.fps > 0)
        out->fps = clip.fps;
    if (clip.frameCount > 0)
        frames = std::max(frames, clip.frameCount);
    ctx.frameCount = frames;
    out->frames = frames;
    for (const clip::ClipLayer &c : clip.root.children)
        out->layers.push_back(buildLayer(c, ctx));
    if (out->layers.empty()) {
        if (error)
            *error = tr("The document has no layers.");
        return false;
    }
    if (rep)
        rep->warnings = clip.warnings + rep->warnings;
    return true;
}

} // namespace

bool importClipDocument(Document *doc, const clip::ClipDocument &clip, const ClipImportOptions &options,
    ClipImportReport *report, QString *error)
{
    if (!doc) {
        if (error)
            *error = tr("Nothing to import.");
        return false;
    }
    ClipImportReport local;
    ClipImportReport *rep = report ? report : &local;
    *rep = ClipImportReport();
    Built b;
    const Scene &scene = doc->scene();
    if (!build(clip, options, &scene, &b, rep, error))
        return false;
    doc->beginMacro(QObject::tr("Import Clip Studio Document"));
    if (b.sceneW != scene.width || b.sceneH != scene.height || b.frames != scene.frameCount
        || (clip.fps > 0 && b.fps != scene.fps))
        doc->setSceneSettings(b.sceneW, b.sceneH, b.fps, b.frames, scene.backgroundColor);
    // Layers are in front-to-back order: insert from the back so the front one ends up on top.
    for (size_t i = b.layers.size(); i-- > 0;)
        doc->insertLayer(std::move(b.layers[i]), 0, 0, QObject::tr("Import Layer"));
    doc->endMacro();
    return true;
}

bool importClipFile(Document *doc, const QString &path, const ClipImportOptions &options,
    ClipImportReport *report, QString *error)
{
    clip::ClipDocument clip;
    if (!clip::readClipFile(path, &clip, error))
        return false;
    return importClipDocument(doc, clip, options, report, error);
}

std::unique_ptr<Scene> sceneFromClipFile(const QString &path, ClipImportReport *report, QString *error)
{
    clip::ClipDocument clip;
    if (!clip::readClipFile(path, &clip, error))
        return nullptr;
    return sceneFromClipDocument(clip, path, report, error);
}

std::unique_ptr<Scene> sceneFromClipDocument(const clip::ClipDocument &clip, const QString &path,
    ClipImportReport *report, QString *error)
{
    ClipImportReport local;
    ClipImportReport *rep = report ? report : &local;
    *rep = ClipImportReport();
    Built b;
    if (!build(clip, ClipImportOptions(), nullptr, &b, rep, error))
        return nullptr;
    auto scene = Scene::createDefault();
    scene->root->takeChild(0);
    scene->name = QFileInfo(path).completeBaseName();
    scene->width = b.sceneW;
    scene->height = b.sceneH;
    scene->fps = b.fps;
    scene->setFrameCount(b.frames);
    for (auto &l : b.layers)
        scene->root->addChild(std::move(l));
    return scene;
}

} // namespace wp::io
