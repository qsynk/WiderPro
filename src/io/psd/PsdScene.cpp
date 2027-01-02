#include "render/LayerBlend.h"

#include "comic/Tone.h"
#include "io/psd/PsdScene.h"

#include "core/Document.h"
#include "io/export/ExportWriters.h"
#include "render/ColorOverride.h"
#include "render/Renderer.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace wp::io {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::io::Psd", s);
}

struct Node {
    const psd::PsdLayer *l = nullptr; // null for synthesised groups
    bool group = false;
    std::vector<Node> kids; // File order: bottom to top
};

std::vector<Node> buildTree(const QVector<psd::PsdLayer> &layers)
{
    std::vector<Node> roots;
    std::vector<Node> stack;
    auto append = [&](Node n) {
        if (stack.empty())
            roots.push_back(std::move(n));
        else
            stack.back().kids.push_back(std::move(n));
    };
    for (const psd::PsdLayer &l : layers) {
        switch (l.kind) {
        case psd::LayerKind::GroupEnd: {
            Node g;
            g.group = true;
            stack.push_back(std::move(g));
            break;
        }
        case psd::LayerKind::GroupOpen:
        case psd::LayerKind::GroupClosed: {
            Node g;
            if (!stack.empty()) {
                g = std::move(stack.back());
                stack.pop_back();
            }
            g.group = true;
            g.l = &l;
            append(std::move(g));
            break;
        }
        case psd::LayerKind::Normal: {
            Node n;
            n.l = &l;
            append(std::move(n));
            break;
        }
        }
    }
    while (!stack.empty()) { // Unbalanced dividers
        Node g = std::move(stack.back());
        stack.pop_back();
        append(std::move(g));
    }
    return roots;
}

bool nodeVisible(const Node &n)
{
    return !n.l || n.l->visible;
}

struct Flat {
    QImage img; // ARGB32_Premultiplied
    QPoint pos;
    bool isNull() const { return img.isNull(); }
};

void collectBounds(const std::vector<Node> &nodes, QRect *acc)
{
    for (const Node &n : nodes) {
        if (!nodeVisible(n))
            continue;
        if (n.group) {
            collectBounds(n.kids, acc);
        } else if (n.l && !n.l->image.isNull() && n.l->opacity > 0) {
            *acc = acc->isNull() ? n.l->rect() : acc->united(n.l->rect());
        }
    }
}

void paintNodes(QPainter &p, const std::vector<Node> &nodes, const QPoint &origin, double factor)
{
    for (const Node &n : nodes) {
        if (!nodeVisible(n))
            continue;
        const double op = factor * (n.l ? n.l->opacity / 255.0 : 1.0);
        if (n.group) {
            paintNodes(p, n.kids, origin, op);
        } else if (n.l && !n.l->image.isNull()) {
            p.save();
            p.setOpacity(op);
            const auto mode = blendModeFromPsdKey(n.l->blendKey);
            if (mode > BlendMode::Add) {
                QImage src(p.device()->width(), p.device()->height(), QImage::Format_ARGB32_Premultiplied);
                src.fill(Qt::transparent);
                QPainter(&src).drawImage(n.l->pos - origin, n.l->image);
                compositeLayer(p, std::move(src), mode);
            } else {
                p.setCompositionMode(toCompositionMode(mode));
                p.drawImage(n.l->pos - origin,
                    n.l->image.convertToFormat(QImage::Format_ARGB32_Premultiplied));
            }
            p.restore();
        }
    }
}

// Composites nodes (visible only, with opacity and blend modes) into one image.
Flat compose(const std::vector<Node> &nodes)
{
    QRect bounds;
    collectBounds(nodes, &bounds);
    Flat f;
    if (bounds.isEmpty())
        return f;
    f.img = QImage(bounds.size(), QImage::Format_ARGB32_Premultiplied);
    if (f.img.isNull())
        return {};
    f.img.fill(Qt::transparent);
    f.pos = bounds.topLeft();
    QPainter p(&f.img);
    paintNodes(p, nodes, bounds.topLeft(), 1.0);
    p.end();
    return f;
}

struct ImportContext {
    ArtLayer art = ArtLayer::Colour;
    double scale = 1.0;
    QPointF centre; // PSD canvas centre
    int frameCount = 1;
    PsdImportReport *report = nullptr;
    int baseOffset = 0;
};

void applyProps(Layer &layer, const psd::PsdLayer &src)
{
    layer.visible = src.visible;
    layer.blend = blendModeFromPsdKey(src.blendKey);
    layer.transform.channel(Channel::Opacity).setBaseValue(src.opacity * 100.0 / 255.0);
}

void putDrawing(Layer &layer, const QString &name, const Flat &flat, const ImportContext &ctx)
{
    Drawing d;
    d.name = name;
    BitmapCanvas &bm = d.layer(ctx.art).bitmap;
    bm.setImage(flat.img);
    bm.scale = ctx.scale;
    bm.origin = (QPointF(flat.pos) - ctx.centre) * ctx.scale;
    layer.drawings[name] = d;
}

std::unique_ptr<Layer> newDrawingLayer(const QString &name, const ImportContext &ctx)
{
    auto layer = std::make_unique<Layer>(LayerType::Drawing, name);
    layer->artMode[int(ctx.art)] = ArtMode::Bitmap;
    layer->resizeExposure(ctx.frameCount);
    return layer;
}

void holdWholeScene(Layer &layer, const QString &name, int frameCount)
{
    layer.exposure = QVector<QString>(frameCount, name);
}

std::unique_ptr<Layer> buildLayer(const Node &n, const ImportContext &ctx)
{
    if (n.group) {
        auto g = std::make_unique<Layer>(LayerType::Group, n.l ? n.l->name : tr("Group"));
        if (n.l)
            applyProps(*g, *n.l);
        for (size_t i = n.kids.size(); i-- > 0;)
            if (auto child = buildLayer(n.kids[i], ctx))
                g->addChild(std::move(child));
        if (ctx.report)
            ++ctx.report->groups;
        return g;
    }
    if (!n.l)
        return nullptr;
    if (n.l->image.isNull()) {
        if (ctx.report)
            ctx.report->warnings << tr("Layer \"%1\" has no pixels and was skipped.").arg(n.l->name);
        return nullptr;
    }
    auto layer = newDrawingLayer(n.l->name, ctx);
    Flat f;
    f.img = n.l->image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    f.pos = n.l->pos;
    putDrawing(*layer, QStringLiteral("1"), f, ctx);
    holdWholeScene(*layer, QStringLiteral("1"), ctx.frameCount);
    applyProps(*layer, *n.l);
    if (ctx.report) {
        ++ctx.report->layers;
        ++ctx.report->drawings;
    }
    return layer;
}

// A top-level group as an animation cel: each child layer is one drawing.
std::unique_ptr<Layer> buildCel(const Node &n, const ImportContext &ctx)
{
    auto layer = newDrawingLayer(n.l ? n.l->name : tr("Cel"), ctx);
    int index = 0;
    for (const Node &kid : n.kids) {
        if (!nodeVisible(kid))
            continue;
        Flat f = kid.group ? compose(kid.kids) : compose(std::vector<Node> { kid });
        if (f.isNull())
            continue;
        ++index;
        const QString name = QString::number(index);
        putDrawing(*layer, name, f, ctx);
        if (index <= ctx.frameCount)
            layer->exposure[index - 1] = name;
        if (ctx.report)
            ++ctx.report->drawings;
    }
    if (index == 0) {
        if (ctx.report)
            ctx.report->warnings << tr("Group \"%1\" has no visible layers.").arg(layer->name);
        return nullptr;
    }
    if (n.l) {
        layer->visible = n.l->visible;
        layer->blend = blendModeFromPsdKey(n.l->blendKey);
        layer->transform.channel(Channel::Opacity).setBaseValue(n.l->opacity * 100.0 / 255.0);
    }
    if (ctx.report) {
        ++ctx.report->layers;
        if (index > ctx.frameCount)
            ctx.report->warnings
                << tr("\"%1\" has %2 drawings but the scene has %3 frames.")
                       .arg(layer->name)
                       .arg(index)
                       .arg(ctx.frameCount);
    }
    return layer;
}

int visibleChildCount(const Node &n)
{
    int c = 0;
    for (const Node &k : n.kids)
        if (nodeVisible(k) && (k.group || (k.l && !k.l->image.isNull())))
            ++c;
    return c;
}

} // namespace

BlendMode blendModeFromPsdKey(const QByteArray &key)
{
    if (key == "lbrn")
        return BlendMode::LinearBurn;
    if (key == "fsub")
        return BlendMode::Subtract;
    if (key == "fdiv")
        return BlendMode::Divide;
    if (key == "vLit")
        return BlendMode::VividLight;
    if (key == "lLit")
        return BlendMode::LinearLight;
    if (key == "pLit")
        return BlendMode::PinLight;
    if (key == "hMix")
        return BlendMode::HardMix;
    if (key == "hue ")
        return BlendMode::Hue;
    if (key == "sat ")
        return BlendMode::Saturation;
    if (key == "colr")
        return BlendMode::Color;
    if (key == "lum ")
        return BlendMode::Brightness;
    if (key == "dkCl")
        return BlendMode::DarkerColor;
    if (key == "lgCl")
        return BlendMode::LighterColor;
    if (key == "pass")
        return BlendMode::PassThrough;
    if (key == "mul ")
        return BlendMode::Multiply;
    if (key == "scrn")
        return BlendMode::Screen;
    if (key == "over")
        return BlendMode::Overlay;
    if (key == "dark")
        return BlendMode::Darken;
    if (key == "lite")
        return BlendMode::Lighten;
    if (key == "div ")
        return BlendMode::ColorDodge;
    if (key == "idiv")
        return BlendMode::ColorBurn;
    if (key == "hLit")
        return BlendMode::HardLight;
    if (key == "sLit")
        return BlendMode::SoftLight;
    if (key == "diff")
        return BlendMode::Difference;
    if (key == "smud")
        return BlendMode::Exclusion;
    if (key == "lddg")
        return BlendMode::Add;
    return BlendMode::Normal;
}

QByteArray psdKeyFromBlendMode(BlendMode mode)
{
    switch (mode) {
    case BlendMode::LinearBurn:
        return "lbrn";
    case BlendMode::Subtract:
        return "fsub";
    case BlendMode::Divide:
        return "fdiv";
    case BlendMode::VividLight:
        return "vLit";
    case BlendMode::LinearLight:
        return "lLit";
    case BlendMode::PinLight:
        return "pLit";
    case BlendMode::HardMix:
        return "hMix";
    case BlendMode::Hue:
        return "hue ";
    case BlendMode::Saturation:
        return "sat ";
    case BlendMode::Color:
        return "colr";
    case BlendMode::Brightness:
        return "lum ";
    case BlendMode::DarkerColor:
        return "dkCl";
    case BlendMode::LighterColor:
        return "lgCl";
    case BlendMode::PassThrough:
        return "pass";
    case BlendMode::AddGlow:
        return "lddg";
    case BlendMode::GlowDodge:
        return "div ";
    case BlendMode::Multiply:
        return "mul ";
    case BlendMode::Screen:
        return "scrn";
    case BlendMode::Overlay:
        return "over";
    case BlendMode::Darken:
        return "dark";
    case BlendMode::Lighten:
        return "lite";
    case BlendMode::ColorDodge:
        return "div ";
    case BlendMode::ColorBurn:
        return "idiv";
    case BlendMode::HardLight:
        return "hLit";
    case BlendMode::SoftLight:
        return "sLit";
    case BlendMode::Difference:
        return "diff";
    case BlendMode::Exclusion:
        return "smud";
    case BlendMode::Add:
        return "lddg";
    case BlendMode::Normal:
        break;
    }
    return "norm";
}

bool importPsdDocument(Document *doc, const psd::PsdDocument &psd, const QString &baseName,
    const PsdImportOptions &options, PsdImportReport *report, QString *error)
{
    if (!doc || psd.width <= 0 || psd.height <= 0) {
        if (error)
            *error = tr("Nothing to import.");
        return false;
    }
    PsdImportReport localReport;
    PsdImportReport *rep = report ? report : &localReport;
    *rep = PsdImportReport();

    const std::vector<Node> roots = buildTree(psd.layers);
    const Scene &scene = doc->scene();

    int frameCount = scene.frameCount;
    if (options.mode == PsdImportMode::AnimationCels && options.extendScene)
        for (const Node &n : roots)
            if (n.group)
                frameCount = std::max(frameCount, visibleChildCount(n));

    ImportContext ctx;
    ctx.art = options.artLayer;
    ctx.centre = QPointF(psd.width / 2.0, psd.height / 2.0);
    ctx.report = rep;
    int sceneW = scene.width, sceneH = scene.height;
    if (options.resizeScene) {
        sceneW = psd.width;
        sceneH = psd.height;
        ctx.scale = 1.0;
    } else {
        ctx.scale = std::min(double(sceneW) / psd.width, double(sceneH) / psd.height);
    }
    ctx.frameCount = frameCount;

    std::vector<std::unique_ptr<Layer>> built; // File order (bottom to top)
    switch (options.mode) {
    case PsdImportMode::Layers:
        for (const Node &n : roots)
            if (auto l = buildLayer(n, ctx))
                built.push_back(std::move(l));
        break;
    case PsdImportMode::AnimationCels:
        for (const Node &n : roots) {
            std::unique_ptr<Layer> l = n.group ? buildCel(n, ctx) : buildLayer(n, ctx);
            if (l)
                built.push_back(std::move(l));
        }
        break;
    case PsdImportMode::Flatten: {
        Flat f = compose(roots);
        if (f.isNull() && !psd.merged.isNull()) {
            f.img = psd.merged.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            f.pos = QPoint(0, 0);
        }
        if (!f.isNull()) {
            auto layer = newDrawingLayer(baseName.isEmpty() ? tr("Photoshop Image") : baseName, ctx);
            putDrawing(*layer, QStringLiteral("1"), f, ctx);
            holdWholeScene(*layer, QStringLiteral("1"), ctx.frameCount);
            ++rep->layers;
            ++rep->drawings;
            built.push_back(std::move(layer));
        }
        break;
    }
    }
    if (built.empty()) {
        if (error)
            *error = tr("The document has no layers with pixels.");
        return false;
    }
    doc->beginMacro(QObject::tr("Import Photoshop Document"));
    if (sceneW != scene.width || sceneH != scene.height || frameCount != scene.frameCount)
        doc->setSceneSettings(sceneW, sceneH, scene.fps, frameCount, scene.backgroundColor);
    for (auto &l : built)
        doc->insertLayer(std::move(l), 0, 0, QObject::tr("Import Layer"));
    doc->endMacro();
    return true;
}

bool importPsdFile(Document *doc, const QString &path, const PsdImportOptions &options,
    PsdImportReport *report, QString *error)
{
    psd::PsdDocument psd;
    if (!psd::readPsdFile(path, &psd, error))
        return false;
    return importPsdDocument(doc, psd, QFileInfo(path).completeBaseName(), options, report, error);
}

// ---- Export -----------------------------------------------------------------

namespace {

QImage cropToAlpha(const QImage &src, QPoint *topLeft)
{
    int minX = src.width(), minY = src.height(), maxX = -1, maxY = -1;
    for (int y = 0; y < src.height(); ++y) {
        const quint16 *line = reinterpret_cast<const quint16 *>(src.constScanLine(y));
        for (int x = 0; x < src.width(); ++x) {
            if (line[x * 4 + 3] == 0)
                continue;
            minX = std::min(minX, x);
            maxX = std::max(maxX, x);
            minY = std::min(minY, y);
            maxY = std::max(maxY, y);
        }
    }
    if (maxX < 0)
        return {};
    *topLeft = QPoint(minX, minY);
    return src.copy(minX, minY, maxX - minX + 1, maxY - minY + 1);
}

int opacityByte(double o)
{
    return std::clamp(int(std::lround(o * 255.0)), 0, 255);
}

void emitLayer(const Scene &scene, const Layer &layer, int frame, double scale,
    QVector<psd::PsdLayer> *out)
{
    if (layer.draft || layer.selectionStore
        || (layer.correction && !Scene::includeCorrectionsInOutput()))
        return; // Not part of the output (see Renderer skippedInOutput)
    if (layer.isContainer()) {
        psd::PsdLayer end;
        end.kind = psd::LayerKind::GroupEnd;
        end.name = QStringLiteral("</Layer group>");
        out->push_back(end);
        for (size_t i = layer.children.size(); i-- > 0;) // back to front
            emitLayer(scene, *layer.children[i], frame, scale, out);
        psd::PsdLayer g;
        g.kind = psd::LayerKind::GroupOpen;
        g.name = layer.name;
        g.visible = layer.visible;
        g.opacity = opacityByte(layer.transform.opacityAt(frame));
        g.blendKey = psdKeyFromBlendMode(layer.blend);
        out->push_back(g);
        return;
    }
    if (!layer.isDrawingLayer() && layer.type != LayerType::Instance)
        return;
    psd::PsdLayer l;
    l.name = layer.name;
    l.visible = layer.visible;
    l.opacity = opacityByte(layer.transform.opacityAt(frame));
    l.blendKey = psdKeyFromBlendMode(layer.blend);
    l.clipping = layer.clipToBelow;
    // A symbol's instance goes out as the picture it shows.
    if (layer.type == LayerType::Instance) {
        QImage img(std::max(1, int(std::lround(scene.width * scale))),
            std::max(1, int(std::lround(scene.height * scale))), QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.setTransform(scene.cameraToOutput(frame, scale));
        Renderer::Options options;
        options.output = true;
        options.ignoreVisibility = true;
        const QImage content = Renderer::renderIsolated(p, scene, layer, frame, options);
        QPoint tl;
        const QImage cropped = content.isNull() ? QImage()
            : cropToAlpha(content.convertToFormat(QImage::Format_RGBA64), &tl);
        if (!cropped.isNull()) {
            l.image = cropped;
            l.pos = tl;
        }
    } else if (const Drawing *d = layer.drawingAt(frame)) {
        const QSize size(std::max(1, int(std::lround(scene.width * scale))),
            std::max(1, int(std::lround(scene.height * scale))));
        QImage img(size, QImage::Format_RGBA64_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.setTransform(layer.worldTransform(frame) * scene.cameraToOutput(frame, scale));
        DrawingStyle style;
        const ColorOverrideMap overrides = ColorOverrideMap::of(layer, scene.palettes);
        if (!overrides.isEmpty())
            style.colorOverride = &overrides;
        Renderer::drawCel(p, layer, *d, scene.palettes, style, true);
        p.end();
        if (layer.monochrome) {
            img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            thresholdMonochrome(img);
        }
        if (const auto tone = comic::toneOf(layer))
            comic::applyTone(img, *tone, scene.cameraToOutput(frame, scale));
        // The file format here has no layer masks: bake the mask into the pixels.
        Renderer::applyLayerMask(img, layer, frame, scene.cameraToOutput(frame, scale));
        QPoint tl;
        const QImage cropped = cropToAlpha(img.convertToFormat(QImage::Format_RGBA64), &tl);
        if (!cropped.isNull()) {
            l.image = cropped;
            l.pos = tl;
        }
    }
    out->push_back(l);
}

} // namespace

psd::PsdDocument buildLayeredFrame(const Scene &scene, int frame, int depth, double scale)
{
    psd::PsdDocument doc;
    doc.width = std::max(1, int(std::lround(scene.width * scale)));
    doc.height = std::max(1, int(std::lround(scene.height * scale)));
    doc.depth = depth == 16 ? 16 : 8;
    // Layers are listed bottom to top; the scene tree is front to back.
    for (size_t i = scene.root->children.size(); i-- > 0;)
        emitLayer(scene, *scene.root->children[i], frame, scale, &doc.layers);
    doc.merged = renderFrame16(scene, frame, scale, false);
    return doc;
}

bool exportLayeredPsd(const Scene &scene, int frame, int depth, bool large, double scale,
    const QString &path, QString *error)
{
    psd::PsdDocument doc = buildLayeredFrame(scene, frame, depth, scale);
    doc.large = large;
    return psd::writePsdFile(doc, path, error);
}

} // namespace wp::io
