#include "core/Layer.h"
#include "core/EffectParams.h"

#include <cmath>

#include <QCollator>
#include <QHash>
#include <QCoreApplication>

namespace wp {

QPainter::CompositionMode toCompositionMode(BlendMode mode)
{
    switch (mode) {
    case BlendMode::Normal:
        return QPainter::CompositionMode_SourceOver;
    case BlendMode::Multiply:
        return QPainter::CompositionMode_Multiply;
    case BlendMode::Screen:
        return QPainter::CompositionMode_Screen;
    case BlendMode::Overlay:
        return QPainter::CompositionMode_Overlay;
    case BlendMode::Darken:
        return QPainter::CompositionMode_Darken;
    case BlendMode::Lighten:
        return QPainter::CompositionMode_Lighten;
    case BlendMode::ColorDodge:
        return QPainter::CompositionMode_ColorDodge;
    case BlendMode::ColorBurn:
        return QPainter::CompositionMode_ColorBurn;
    case BlendMode::HardLight:
        return QPainter::CompositionMode_HardLight;
    case BlendMode::SoftLight:
        return QPainter::CompositionMode_SoftLight;
    case BlendMode::Difference:
        return QPainter::CompositionMode_Difference;
    case BlendMode::Exclusion:
        return QPainter::CompositionMode_Exclusion;
    case BlendMode::Add:
        return QPainter::CompositionMode_Plus;
    default: // Extended modes are handled by the image compositor.
        break;
    }
    return QPainter::CompositionMode_SourceOver;
}

QStringList blendModeNames()
{
    return {
        QCoreApplication::translate("wp", "Normal"),
        QCoreApplication::translate("wp", "Multiply"),
        QCoreApplication::translate("wp", "Screen"),
        QCoreApplication::translate("wp", "Overlay"),
        QCoreApplication::translate("wp", "Darken"),
        QCoreApplication::translate("wp", "Lighten"),
        QCoreApplication::translate("wp", "Colour Dodge"),
        QCoreApplication::translate("wp", "Colour Burn"),
        QCoreApplication::translate("wp", "Hard Light"),
        QCoreApplication::translate("wp", "Soft Light"),
        QCoreApplication::translate("wp", "Difference"),
        QCoreApplication::translate("wp", "Exclusion"),
        QCoreApplication::translate("wp", "Add"),
        QCoreApplication::translate("wp", "Linear Burn"),
        QCoreApplication::translate("wp", "Subtract"),
        QCoreApplication::translate("wp", "Divide"),
        QCoreApplication::translate("wp", "Glow Dodge"),
        QCoreApplication::translate("wp", "Add (Glow)"),
        QCoreApplication::translate("wp", "Vivid Light"),
        QCoreApplication::translate("wp", "Linear Light"),
        QCoreApplication::translate("wp", "Pin Light"),
        QCoreApplication::translate("wp", "Hard Mix"),
        QCoreApplication::translate("wp", "Hue"),
        QCoreApplication::translate("wp", "Saturation"),
        QCoreApplication::translate("wp", "Colour"),
        QCoreApplication::translate("wp", "Brightness"),
        QCoreApplication::translate("wp", "Darker Colour"),
        QCoreApplication::translate("wp", "Lighter Colour"),
        QCoreApplication::translate("wp", "Pass Through"),
    };
}

QString blendModeName(BlendMode mode)
{
    return blendModeNames().value(int(mode));
}

QString layerTypeName(LayerType type)
{
    switch (type) {
    case LayerType::Drawing:
        return QCoreApplication::translate("wp", "Drawing");
    case LayerType::Peg:
        return QCoreApplication::translate("wp", "Peg");
    case LayerType::Group:
        return QCoreApplication::translate("wp", "Group");
    case LayerType::Adjustment:
        return QCoreApplication::translate("wp", "Adjustment");
    case LayerType::Generator:
        return QCoreApplication::translate("wp", "Generator");
    }
    return {};
}

QString GeneratorSettings::typeName(Type t)
{
    switch (t) {
    case Type::Gradient:
        return QCoreApplication::translate("wp", "Gradient (Para)");
    case Type::Solid:
        return QCoreApplication::translate("wp", "Solid Colour");
    case Type::Noise:
        return QCoreApplication::translate("wp", "Noise");
    case Type::LightLeak:
        return QCoreApplication::translate("wp", "Light Leak");
    case Type::Particles:
        return QCoreApplication::translate("wp", "Particles");
    case Type::SpeedLines:
        return QCoreApplication::translate("wp", "Speed Lines");
    case Type::LensFlare:
        return QCoreApplication::translate("wp", "Lens Flare");
    }
    return {};
}

GeneratorSettings GeneratorSettings::create(Type t)
{
    GeneratorSettings g;
    g.type = t;
    switch (t) {
    case Type::Gradient:
        g.params = { { "color1", QColor(255, 214, 160, 150) },
            { "color2", QColor(255, 255, 255, 0) }, { "angle", 90.0 }, { "radial", false },
            { "centerX", 0.0 }, { "centerY", 0.0 }, { "radius", 900.0 } };
        break;
    case Type::Solid:
        g.params = { { "color", QColor(20, 24, 40) } };
        break;
    case Type::Noise:
        g.params = { { "scale", 120.0 }, { "contrast", 0.5 },
            { "color", QColor(255, 255, 255, 60) }, { "seed", 1 }, { "speed", 1.0 } };
        break;
    case Type::LightLeak:
        g.params = { { "color1", QColor(255, 120, 60) }, { "color2", QColor(255, 220, 120) },
            { "intensity", 0.6 }, { "speed", 1.0 }, { "seed", 7 } };
        break;
    case Type::Particles:
        g.params = { { "preset", "sparkles" }, { "count", 120 }, { "size", 6.0 }, { "speed", 1.0 },
            { "color", QColor(255, 245, 200) }, { "seed", 3 }, { "spread", 1.0 },
            { "gravity", 0.0 } };
        break;
    case Type::SpeedLines:
        g.params = { { "mode", "radial" }, { "count", 80 }, { "color", QColor(255, 255, 255, 200) },
            { "centerX", 0.0 }, { "centerY", 0.0 }, { "innerRadius", 300.0 }, { "thickness", 4.0 },
            { "seed", 5 } };
        break;
    case Type::LensFlare:
        g.params = { { "x", -400.0 }, { "y", -250.0 }, { "color", QColor(255, 230, 190) },
            { "intensity", 1.0 }, { "rays", 8 } };
        break;
    }
    return g;
}

QString LayerEffect::typeName(Type t)
{
    switch (t) {
    case Type::Blur:
        return QCoreApplication::translate("wp", "Blur");
    case Type::Glow:
        return QCoreApplication::translate("wp", "Glow");
    case Type::DropShadow:
        return QCoreApplication::translate("wp", "Drop Shadow");
    case Type::ColorAdjust:
        return QCoreApplication::translate("wp", "Colour Adjust");
    case Type::Tint:
        return QCoreApplication::translate("wp", "Tint");
    case Type::Diffusion:
        return QCoreApplication::translate("wp", "Diffusion");
    case Type::Bloom:
        return QCoreApplication::translate("wp", "Bloom");
    case Type::ChromaticAberration:
        return QCoreApplication::translate("wp", "Chromatic Aberration");
    case Type::FilmGrain:
        return QCoreApplication::translate("wp", "Film Grain");
    case Type::PaperTexture:
        return QCoreApplication::translate("wp", "Paper Texture");
    case Type::Vignette:
        return QCoreApplication::translate("wp", "Vignette");
    case Type::MotionBlur:
        return QCoreApplication::translate("wp", "Motion Blur");
    case Type::ColorGrade:
        return QCoreApplication::translate("wp", "Colour Grade");
    case Type::Outline:
        return QCoreApplication::translate("wp", "Outline");
    case Type::GradientMap:
        return QCoreApplication::translate("wp", "Gradient Map");
    case Type::Binarization:
        return QCoreApplication::translate("wp", "Binarization");
    case Type::LiquidShapes:
        return QCoreApplication::translate("wp", "Liquid Shapes");
    case Type::VolumeLight:
        return QCoreApplication::translate("wp", "Volume Light");
    case Type::InvertColours:
        return QCoreApplication::translate("wp", "Invert Colours");
    case Type::Posterize:
        return QCoreApplication::translate("wp", "Posterize");
    case Type::ToneCurve:
        return QCoreApplication::translate("wp", "Tone Curve");
    case Type::Levels:
        return QCoreApplication::translate("wp", "Levels");
    case Type::ColorBalance:
        return QCoreApplication::translate("wp", "Colour Balance");
    case Type::RadialBlur:
        return QCoreApplication::translate("wp", "Radial Blur");
    case Type::SpinBlur:
        return QCoreApplication::translate("wp", "Spin Blur");
    case Type::MatteTone:
        return QCoreApplication::translate("wp", "Matte Tone / Highlight");
    case Type::ColourOverride:
        return QCoreApplication::translate("wp", "Colour Override");
    }
    return {};
}

LayerEffect LayerEffect::create(Type t)
{
    LayerEffect e;
    e.type = t;
    switch (t) {
    case Type::Blur:
        e.params = { { "radius", 6.0 } };
        break;
    case Type::Glow:
        e.params = { { "radius", 12.0 }, { "intensity", 1.0 }, { "color", QColor(255, 240, 180) } };
        break;
    case Type::DropShadow:
        e.params = { { "offsetX", 8.0 }, { "offsetY", 8.0 }, { "radius", 6.0 },
            { "color", QColor(0, 0, 0, 120) } };
        break;
    case Type::ColorAdjust:
        e.params
            = { { "brightness", 0.0 }, { "contrast", 0.0 }, { "saturation", 0.0 }, { "hue", 0.0 } };
        break;
    case Type::Tint:
        e.params = { { "color", QColor(255, 140, 60) }, { "amount", 0.35 } };
        break;
    case Type::Diffusion:
        e.params
            = { { "radius", 18.0 }, { "intensity", 0.5 }, { "mode", 0 }, { "threshold", 0.0 } };
        break;
    case Type::Bloom:
        e.params = { { "threshold", 0.75 }, { "radius", 24.0 }, { "intensity", 1.0 },
            { "color", QColor(255, 255, 255) } };
        break;
    case Type::ChromaticAberration:
        e.params = { { "amount", 3.0 }, { "angle", 0.0 } };
        break;
    case Type::FilmGrain:
        e.params
            = { { "amount", 0.08 }, { "size", 1.0 }, { "monochrome", true }, { "animated", true } };
        break;
    case Type::PaperTexture:
        e.params = { { "amount", 0.15 }, { "scale", 1.0 }, { "seed", 11 },
            { "followZone", false }, { "zoneColor", QColor(Qt::black) }, { "tolerance", 12 },
            { "grain", 0 } };
        break;
    case Type::Vignette:
        e.params = { { "amount", 0.4 }, { "softness", 0.6 }, { "color", QColor(0, 0, 0) } };
        break;
    case Type::MotionBlur:
        e.params = { { "angle", 0.0 }, { "distance", 24.0 } };
        break;
    case Type::ColorGrade:
        e.params = { { "lift", QColor(0, 0, 0) }, { "gamma", QColor(128, 128, 128) },
            { "gain", QColor(255, 255, 255) }, { "saturation", 1.0 }, { "temperature", 0.0 },
            { "tint", 0.0 } };
        break;
    case Type::Outline:
        e.params = { { "width", 3.0 }, { "color", QColor(255, 255, 255) } };
        break;
    case Type::GradientMap:
        e.params = { { "shadow", QColor(Qt::black) }, { "highlight", QColor(Qt::white) } };
        break;
    case Type::Binarization:
        e.params = { { "threshold", 128 } };
        break;
    case Type::LiquidShapes:
        e.params = { { "radius", 16.0 }, { "threshold", .38 }, { "softness", .08 } };
        break;
    case Type::VolumeLight:
        e.params = { { "volume", 0 }, { "radius", 24.0 }, { "depth", 32.0 },
            { "strength", .8 }, { "lightColor", QColor(Qt::white) }, { "lightZ", 240.0 },
            { "fromX", -400.0 }, { "fromY", -180.0 }, { "toX", 400.0 }, { "toY", -180.0 },
            { "startFrame", 1 }, { "endFrame", 48 } };
        break;
    case Type::InvertColours:
        e.params = { { "amount", 1.0 } };
        break;
    case Type::Posterize:
        e.params = { { "levels", 6 } };
        break;
    case Type::ToneCurve: {
        const QVariantList identity { QVariantList { 0.0, 0.0 }, QVariantList { 1.0, 1.0 } };
        e.params = { { "master", identity }, { "red", identity }, { "green", identity },
            { "blue", identity } };
        break;
    }
    case Type::Levels:
        e.params = { { "channel", 0 }, { "inBlack", 0.0 }, { "inWhite", 255.0 }, { "gamma", 1.0 },
            { "outBlack", 0.0 }, { "outWhite", 255.0 } };
        break;
    case Type::ColorBalance:
        e.params = { { "shadowsCR", 0.0 }, { "shadowsMG", 0.0 }, { "shadowsYB", 0.0 },
            { "midtonesCR", 0.0 }, { "midtonesMG", 0.0 }, { "midtonesYB", 0.0 },
            { "highlightsCR", 0.0 }, { "highlightsMG", 0.0 }, { "highlightsYB", 0.0 },
            { "preserveLuminosity", true } };
        break;
    case Type::RadialBlur:
        e.params = { { "centerX", 0.0 }, { "centerY", 0.0 }, { "amount", 20.0 }, { "quality", 1 } };
        break;
    case Type::SpinBlur:
        e.params = { { "centerX", 0.0 }, { "centerY", 0.0 }, { "angle", 20.0 }, { "quality", 1 } };
        break;
    case Type::MatteTone:
        e.params = { { "matte", QString() }, { "mode", 0 }, { "color", QColor(90, 100, 160) },
            { "opacity", 1.0 }, { "softness", 0.0 } };
        break;
    case Type::ColourOverride:
        e.params = { { "pairs", QVariantList() }, { "tolerance", 0.0 } };
        break;
    }
    return e;
}

Layer::Layer(LayerType t, const QString &n)
    : uid(newUid())
    , name(n)
    , type(t)
{
}

Layer::~Layer() = default;

int Layer::indexInParent() const
{
    if (!parent)
        return -1;
    for (size_t i = 0; i < parent->children.size(); ++i)
        if (parent->children[i].get() == this)
            return int(i);
    return -1;
}

int Layer::depth() const
{
    int d = 0;
    for (const Layer *p = parent; p && p->parent; p = p->parent)
        ++d;
    return d;
}

bool Layer::isAncestorOf(const Layer *other) const
{
    for (const Layer *p = other ? other->parent : nullptr; p; p = p->parent)
        if (p == this)
            return true;
    return false;
}

bool Layer::isEffectivelyVisible() const
{
    for (const Layer *l = this; l; l = l->parent)
        if (!l->visible)
            return false;
    return true;
}

bool Layer::isEffectivelyLocked() const
{
    for (const Layer *l = this; l; l = l->parent)
        if (l->locked)
            return true;
    return false;
}

Layer *Layer::addChild(std::unique_ptr<Layer> child, int index)
{
    Layer *raw = child.get();
    raw->parent = this;
    if (index < 0 || index > int(children.size()))
        index = int(children.size());
    children.insert(children.begin() + index, std::move(child));
    return raw;
}

std::unique_ptr<Layer> Layer::takeChild(int index)
{
    if (index < 0 || index >= int(children.size()))
        return nullptr;
    std::unique_ptr<Layer> c = std::move(children[size_t(index)]);
    children.erase(children.begin() + index);
    c->parent = nullptr;
    return c;
}

QTransform Layer::worldTransform(double frame) const
{
    QTransform t = transform.matrixAt(frame);
    for (const Layer *p = parent; p; p = p->parent)
        t = t * p->transform.matrixAt(frame);
    return t;
}

double Layer::worldOpacity(double frame) const
{
    double o = 1.0;
    for (const Layer *l = this; l; l = l->parent)
        o *= l->transform.opacityAt(frame);
    return o;
}

int CelPlayback::sourceFrame(int frame, int count) const
{
    if (mode == Mode::Normal || frame < 0 || frame >= count)
        return frame;
    if (mode == Mode::Fixed)
        return std::clamp(offset, 0, count - 1);
    const int a = std::clamp(first, 0, count - 1);
    const int b = last < 0 ? count - 1 : std::clamp(last, a, count - 1);
    if (a == b)
        return a;
    const qint64 period = mode == Mode::PingPong ? 2LL * (b - a) : b - a + 1;
    const int t = int(((qint64(frame) + offset - a) % period + period) % period);
    if (mode == Mode::Reverse)
        return b - t;
    return t <= b - a ? a + t : b - (t - (b - a));
}

QString Layer::drawingNameAt(int frame) const
{
    if (frame < 0 || frame >= exposure.size())
        return {};
    return exposure[frame];
}

Drawing *Layer::drawingAt(int frame)
{
    return findDrawing(drawingNameAt(frame));
}

const Drawing *Layer::drawingAt(int frame) const
{
    return findDrawing(drawingNameAt(frame));
}

Drawing *Layer::findDrawing(const QString &n)
{
    if (n.isEmpty())
        return nullptr;
    auto it = drawings.find(n);
    return it == drawings.end() ? nullptr : &it->second;
}

const Drawing *Layer::findDrawing(const QString &n) const
{
    if (n.isEmpty())
        return nullptr;
    auto it = drawings.find(n);
    return it == drawings.end() ? nullptr : &it->second;
}

QStringList Layer::drawingNames() const
{
    QStringList names;
    names.reserve(int(drawings.size()));
    for (const auto &kv : drawings)
        names << kv.first;
    QCollator collator;
    collator.setNumericMode(true);
    std::sort(names.begin(), names.end(),
        [&](const QString &a, const QString &b) { return collator.compare(a, b) < 0; });
    return names;
}

QString Layer::nextDrawingName() const
{
    int highest = 0;
    for (const auto &kv : drawings) {
        bool ok = false;
        const int n = kv.first.toInt(&ok);
        if (ok)
            highest = std::max(highest, n);
    }
    QString candidate = QString::number(qint64(highest) + 1);
    while (drawings.count(candidate))
        candidate += QLatin1Char('_');
    return candidate;
}

int Layer::exposureStart(int frame) const
{
    if (frame < 0 || frame >= exposure.size())
        return frame;
    const QString &n = exposure[frame];
    int f = frame;
    while (f > 0 && exposure[f - 1] == n)
        --f;
    return f;
}

int Layer::exposureLength(int frame) const
{
    if (frame < 0 || frame >= exposure.size())
        return 0;
    const int start = exposureStart(frame);
    const QString &n = exposure[frame];
    int end = start;
    while (end + 1 < exposure.size() && exposure[end + 1] == n)
        ++end;
    return end - start + 1;
}

void Layer::resizeExposure(int frameCount)
{
    if (frameCount < 0)
        frameCount = 0;
    exposure.resize(frameCount);
    for (auto &child : children)
        child->resizeExposure(frameCount);
}

QList<int> Layer::drawingChangeFrames() const
{
    QList<int> frames;
    for (int f = 0; f < exposure.size(); ++f)
        if (!exposure[f].isEmpty() && (f == 0 || exposure[f - 1] != exposure[f]))
            frames << f;
    return frames;
}

namespace {

// `onlyFrame`: copy just the drawing each layer shows there (null = all).
std::unique_ptr<Layer> cloneTree(
    const Layer &src, bool newUids, QHash<Uid, Uid> &uidMap, const int *onlyFrame = nullptr)
{
    auto c = std::make_unique<Layer>(src.type, src.name);
    c->uid = newUids ? newUid() : src.uid;
    uidMap.insert(src.uid, c->uid);
    c->visible = src.visible;
    c->locked = src.locked;
    c->expanded = src.expanded;
    c->shy = src.shy;
    c->tagColor = src.tagColor;
    c->blend = src.blend;
    c->transform = src.transform;
    c->effects = src.effects;
    c->generator = src.generator;
    c->artMode = src.artMode;
    c->mask = src.mask;
    c->clipToBelow = src.clipToBelow;
    c->lockAlpha = src.lockAlpha;
    c->reference = src.reference;
    c->draft = src.draft;
    c->selectionStore = src.selectionStore;
    c->selectionOutside = src.selectionOutside;
    c->correction = src.correction;
    c->fileSource = src.fileSource;
    c->fileDrawing = src.fileDrawing;
    c->fileScale = src.fileScale;
    c->playback = src.playback;
    c->monochrome = src.monochrome;
    c->wrapAround = src.wrapAround;
    c->wrapTileWidth = src.wrapTileWidth;
    c->wrapTileHeight = src.wrapTileHeight;
    if (!onlyFrame) {
        c->drawings = src.drawings;
    } else if (const Drawing *shown = src.drawingAt(src.sourceFrame(*onlyFrame))) {
        c->drawings.emplace(shown->name, *shown);
    }
    c->exposure = src.exposure;
    c->subLayers = src.subLayers;
    c->cellNotes = src.cellNotes;
    c->charts = src.charts;
    for (const auto &child : src.children)
        c->addChild(cloneTree(*child, newUids, uidMap, onlyFrame));
    return c;
}

// A matte that points at a layer inside the copied subtree follows the copy.
void remapMattes(Layer &l, const QHash<Uid, Uid> &uidMap)
{
    for (LayerEffect &e : l.effects) {
        if (e.type != LayerEffect::Type::MatteTone)
            continue;
        const Uid old = layerRefFromString(e.params.value(QStringLiteral("matte")));
        const auto it = uidMap.constFind(old);
        if (old && it != uidMap.cend())
            e.params[QStringLiteral("matte")] = layerRefToString(it.value());
    }
    for (const auto &child : l.children)
        remapMattes(*child, uidMap);
}

} // namespace

std::unique_ptr<Layer> Layer::clone(bool newUids) const
{
    QHash<Uid, Uid> uidMap;
    std::unique_ptr<Layer> c = cloneTree(*this, newUids, uidMap);
    if (newUids)
        remapMattes(*c, uidMap);
    return c;
}

std::unique_ptr<Layer> Layer::cloneForFrame(int frame) const
{
    QHash<Uid, Uid> uidMap;
    return cloneTree(*this, false, uidMap, &frame);
}

const SubLayerDef *Layer::subLayer(Uid id) const
{
    for (const SubLayerDef &d : subLayers)
        if (d.uid == id)
            return &d;
    return nullptr;
}

SubLayerDef *Layer::subLayer(Uid id)
{
    for (SubLayerDef &d : subLayers)
        if (d.uid == id)
            return &d;
    return nullptr;
}

QString CorrectionInfo::roleName(Role r)
{
    switch (r) {
    case Role::AnimationDirector:
        return QCoreApplication::translate("wp", "Animation Director");
    case Role::EpisodeDirector:
        return QCoreApplication::translate("wp", "Episode Director");
    case Role::ChiefAnimator:
        return QCoreApplication::translate("wp", "Chief Animator");
    case Role::Custom:
        return QCoreApplication::translate("wp", "Custom");
    }
    return {};
}

QString CorrectionInfo::roleLabel() const
{
    return role == Role::Custom && !customRole.isEmpty() ? customRole : roleName(role);
}

QString SubLayerDef::roleName(Role r)
{
    switch (r) {
    case Role::Normal:
        return QCoreApplication::translate("wp", "Normal");
    case Role::Rough:
        return QCoreApplication::translate("wp", "Rough");
    case Role::ColourTrace:
        return QCoreApplication::translate("wp", "Colour Trace");
    case Role::Notes:
        return QCoreApplication::translate("wp", "Notes");
    case Role::ColorizeMask:
        return QCoreApplication::translate("wp", "Colorize Mask");
    }
    return {};
}

namespace {

    QString trp(const char *s)
    {
        return QCoreApplication::translate("wp::Params", s);
    }

    ParamSpec num(const char *key, const char *label, double min, double max, int decimals)
    {
        ParamSpec p;
        p.key = QString::fromLatin1(key);
        p.label = trp(label);
        p.kind = ParamSpec::Kind::Number;
        p.min = min;
        p.max = max;
        p.decimals = decimals;
        return p;
    }

    ParamSpec col(const char *key, const char *label)
    {
        ParamSpec p;
        p.key = QString::fromLatin1(key);
        p.label = trp(label);
        p.kind = ParamSpec::Kind::Color;
        return p;
    }

    ParamSpec flag(const char *key, const char *label)
    {
        ParamSpec p;
        p.key = QString::fromLatin1(key);
        p.label = trp(label);
        p.kind = ParamSpec::Kind::Bool;
        return p;
    }

    ParamSpec special(const char *key, const char *label, ParamSpec::Kind kind)
    {
        ParamSpec p;
        p.key = QString::fromLatin1(key);
        p.label = trp(label);
        p.kind = kind;
        return p;
    }

    ParamSpec choice(const char *key, const char *label, const QStringList &choices)
    {
        ParamSpec p;
        p.key = QString::fromLatin1(key);
        p.label = trp(label);
        p.kind = ParamSpec::Kind::Choice;
        p.choices = choices;
        return p;
    }

    // A choice whose values are stored as the (untranslated) strings themselves.
    ParamSpec choiceKeys(const char *key, const char *label, const QStringList &choices)
    {
        ParamSpec p = choice(key, label, choices);
        p.choicesAreKeys = true;
        return p;
    }

} // namespace

QVector<LayerEffect::Type> LayerEffect::allTypes()
{
    QVector<Type> out;
    for (int i = 0; i <= int(Type::LiquidShapes); ++i)
        out << Type(i);
    return out;
}

bool LayerEffect::isImageEffect(Type t)
{
    return t != Type::MatteTone && t != Type::ColourOverride;
}

QVector<ParamSpec> LayerEffect::paramSpecs(Type t)
{
    switch (t) {
    case Type::Blur:
        return { num("radius", "Radius", 0, 200, 1) };
    case Type::Glow:
        return { num("radius", "Radius", 0, 200, 1), num("intensity", "Intensity", 0, 3, 2),
            col("color", "Colour") };
    case Type::DropShadow:
        return { num("offsetX", "Offset X", -200, 200, 1), num("offsetY", "Offset Y", -200, 200, 1),
            num("radius", "Softness", 0, 200, 1), col("color", "Colour") };
    case Type::ColorAdjust:
        return { num("brightness", "Brightness", -100, 100, 0),
            num("contrast", "Contrast", -100, 100, 0),
            num("saturation", "Saturation", -100, 100, 0), num("hue", "Hue", -180, 180, 0) };
    case Type::Tint:
        return { col("color", "Colour"), num("amount", "Amount", 0, 1, 2) };
    case Type::Diffusion:
        return { num("radius", "Radius", 0, 200, 1), num("intensity", "Intensity", 0, 2, 2),
            choice("mode", "Mode", { trp("Screen"), trp("Lighten") }),
            num("threshold", "Threshold", 0, 1, 2) };
    case Type::Bloom:
        return { num("threshold", "Threshold", 0, 1, 2), num("radius", "Radius", 0, 300, 1),
            num("intensity", "Intensity", 0, 4, 2), col("color", "Colour") };
    case Type::ChromaticAberration:
        return { num("amount", "Amount (px)", 0, 40, 1), num("angle", "Angle", -180, 180, 0) };
    case Type::FilmGrain:
        return { num("amount", "Amount", 0, 1, 2), num("size", "Size", 0.5, 8, 1),
            flag("monochrome", "Monochrome"), flag("animated", "Animated") };
    case Type::PaperTexture:
        return { num("amount", "Amount", 0, 1, 2), num("scale", "Scale", 0.2, 8, 1),
            num("seed", "Seed", 0, 9999, 0), flag("followZone", "Follow colour zone"),
            col("zoneColor", "Zone colour"), num("tolerance", "RGB tolerance", 0, 255, 0),
            choice("grain", "Zone texture", { trp("Paper"), trp("Charcoal"), trp("Canvas") }) };
    case Type::Vignette:
        return { num("amount", "Amount", 0, 1, 2), num("softness", "Softness", 0, 1, 2),
            col("color", "Colour") };
    case Type::MotionBlur:
        return { num("angle", "Angle", -180, 180, 0), num("distance", "Distance", 0, 400, 1) };
    case Type::ColorGrade:
        return { col("lift", "Lift (shadows)"), col("gamma", "Gamma (midtones)"),
            col("gain", "Gain (highlights)"), num("saturation", "Saturation", 0, 3, 2),
            num("temperature", "Temperature", -100, 100, 0), num("tint", "Tint", -100, 100, 0) };
    case Type::Outline:
        return { num("width", "Width", 0, 60, 1), col("color", "Colour") };
    case Type::GradientMap:
        return { col("shadow", "Shadows"), col("highlight", "Highlights") };
    case Type::Binarization:
        return { num("threshold", "Threshold", 0, 255, 0) };
    case Type::LiquidShapes:
        return { num("radius", "Blend radius (px)", 0, 400, 1),
            num("threshold", "Threshold", .05, .95, 2),
            num("softness", "Edge softness", 0, 1, 2) };
    case Type::VolumeLight:
        return { choice("volume", "Height from", { trp("Alpha"), trp("Luminance") }),
            num("radius", "Roundness (px)", 0, 400, 1), num("depth", "Relief height", 0, 1000, 1),
            num("strength", "Strength", 0, 1, 2), col("lightColor", "Light colour"),
            num("lightZ", "Light height", 1, 10000, 1),
            num("startFrame", "Start frame", 1, 100000, 0),
            num("fromX", "Start X (stage)", -50000, 50000, 1),
            num("fromY", "Start Y (stage)", -50000, 50000, 1),
            num("endFrame", "End frame", 1, 100000, 0),
            num("toX", "End X (stage)", -50000, 50000, 1),
            num("toY", "End Y (stage)", -50000, 50000, 1) };
    case Type::InvertColours:
        return { num("amount", "Amount", 0, 1, 2) };
    case Type::Posterize:
        return { num("levels", "Levels", 2, 32, 0) };
    case Type::ToneCurve:
        return { special("master", "Master", ParamSpec::Kind::Curve),
            special("red", "Red", ParamSpec::Kind::Curve),
            special("green", "Green", ParamSpec::Kind::Curve),
            special("blue", "Blue", ParamSpec::Kind::Curve) };
    case Type::Levels:
        return { choice("channel", "Channel", { trp("RGB"), trp("Red"), trp("Green"), trp("Blue") }),
            num("inBlack", "Input black", 0, 254, 0), num("inWhite", "Input white", 1, 255, 0),
            num("gamma", "Gamma", 0.1, 10, 2), num("outBlack", "Output black", 0, 255, 0),
            num("outWhite", "Output white", 0, 255, 0) };
    case Type::ColorBalance:
        return { num("shadowsCR", "Shadows cyan - red", -100, 100, 0),
            num("shadowsMG", "Shadows magenta - green", -100, 100, 0),
            num("shadowsYB", "Shadows yellow - blue", -100, 100, 0),
            num("midtonesCR", "Midtones cyan - red", -100, 100, 0),
            num("midtonesMG", "Midtones magenta - green", -100, 100, 0),
            num("midtonesYB", "Midtones yellow - blue", -100, 100, 0),
            num("highlightsCR", "Highlights cyan - red", -100, 100, 0),
            num("highlightsMG", "Highlights magenta - green", -100, 100, 0),
            num("highlightsYB", "Highlights yellow - blue", -100, 100, 0),
            flag("preserveLuminosity", "Preserve luminosity") };
    case Type::RadialBlur:
        return { num("centerX", "Centre X", -4000, 4000, 0), num("centerY", "Centre Y", -4000, 4000, 0),
            num("amount", "Amount (%)", 0, 100, 1),
            choice("quality", "Quality", { trp("Draft"), trp("Good"), trp("Best") }) };
    case Type::SpinBlur:
        return { num("centerX", "Centre X", -4000, 4000, 0), num("centerY", "Centre Y", -4000, 4000, 0),
            num("angle", "Angle", 0, 180, 1),
            choice("quality", "Quality", { trp("Draft"), trp("Good"), trp("Best") }) };
    case Type::MatteTone:
        return { special("matte", "Matte layer", ParamSpec::Kind::Layer),
            choice("mode", "Mode", { trp("Tone (darken)"), trp("Highlight (lighten)") }),
            col("color", "Colour"), num("opacity", "Opacity", 0, 1, 2),
            num("softness", "Softness", 0, 100, 1) };
    case Type::ColourOverride:
        return { special("pairs", "Colour pairs", ParamSpec::Kind::ColorMap),
            num("tolerance", "Bitmap tolerance", 0, 64, 0) };
    }
    return {};
}

QVector<GeneratorSettings::Type> GeneratorSettings::allTypes()
{
    QVector<Type> out;
    for (int i = 0; i <= int(Type::LensFlare); ++i)
        out << Type(i);
    return out;
}

QVector<ParamSpec> GeneratorSettings::paramSpecs(Type t)
{
    switch (t) {
    case Type::Gradient:
        return { col("color1", "Colour 1"), col("color2", "Colour 2"),
            num("angle", "Angle", -180, 180, 0), flag("radial", "Radial"),
            num("centerX", "Centre X", -4000, 4000, 0), num("centerY", "Centre Y", -4000, 4000, 0),
            num("radius", "Radius", 1, 8000, 0) };
    case Type::Solid:
        return { col("color", "Colour") };
    case Type::Noise:
        return { num("scale", "Scale", 1, 2000, 0), num("contrast", "Contrast", 0, 1, 2),
            col("color", "Colour"), num("seed", "Seed", 0, 9999, 0),
            num("speed", "Speed", 0, 10, 2) };
    case Type::LightLeak:
        return { col("color1", "Colour 1"), col("color2", "Colour 2"),
            num("intensity", "Intensity", 0, 2, 2), num("speed", "Speed", 0, 10, 2),
            num("seed", "Seed", 0, 9999, 0) };
    case Type::Particles:
        return { choiceKeys("preset", "Preset",
                     { QStringLiteral("sparkles"), QStringLiteral("dust"), QStringLiteral("snow"),
                         QStringLiteral("rain"), QStringLiteral("fireworks"),
                         QStringLiteral("petals") }),
            num("count", "Count", 1, 5000, 0), num("size", "Size", 0.5, 100, 1),
            num("speed", "Speed", 0, 10, 2), col("color", "Colour"),
            num("seed", "Seed", 0, 9999, 0), num("spread", "Spread", 0, 4, 2),
            num("gravity", "Gravity", -5, 5, 2) };
    case Type::SpeedLines:
        return { choiceKeys("mode", "Mode", { QStringLiteral("radial"), QStringLiteral("parallel") }),
            num("count", "Count", 1, 600, 0), col("color", "Colour"),
            num("centerX", "Centre X", -4000, 4000, 0), num("centerY", "Centre Y", -4000, 4000, 0),
            num("innerRadius", "Inner radius", 0, 4000, 0),
            num("thickness", "Thickness", 0.5, 60, 1), num("seed", "Seed", 0, 9999, 0) };
    case Type::LensFlare:
        return { num("x", "X", -4000, 4000, 0), num("y", "Y", -4000, 4000, 0),
            col("color", "Colour"), num("intensity", "Intensity", 0, 3, 2),
            num("rays", "Rays", 0, 32, 0) };
    }
    return {};
}

double LayerMask::coverageAt(const QPointF &maskPos) const
{
    const BitmapCanvas &b = art.bitmap;
    double marked = 0.0;
    if (!b.isNull()) {
        const QPointF px = b.toPixel(maskPos);
        const int x = int(std::floor(px.x())), y = int(std::floor(px.y()));
        if (x >= 0 && y >= 0 && x < b.image.width() && y < b.image.height())
            marked = qAlpha(b.image.pixel(x, y)) / 255.0;
    }
    return outsideVisible ? 1.0 - marked : marked;
}

void LayerMask::fill(bool visible)
{
    art.bitmap = BitmapCanvas();
    outsideVisible = visible;
}

const Layer *Layer::clipBase() const
{
    if (!clipToBelow || !parent)
        return nullptr;
    const auto &sib = parent->children; // Front to back: below = higher index
    for (size_t i = size_t(indexInParent()) + 1; i < sib.size(); ++i) {
        const Layer *l = sib[i].get();
        if (l->clipToBelow)
            continue;
        if (l->type == LayerType::Adjustment)
            return nullptr;
        return l;
    }
    return nullptr;
}

bool Layer::isClipBase() const
{
    if (clipToBelow || !parent || type == LayerType::Adjustment)
        return false;
    const int i = indexInParent();
    return i > 0 && parent->children[size_t(i - 1)]->clipToBelow;
}

bool Layer::soloIncludes(const Layer *l) const
{
    if (!l)
        return false;
    const Layer *base = clipToBelow ? clipBase() : (isClipBase() ? this : nullptr);
    for (const Layer *a = l; a; a = a->parent) {
        if (a == this)
            return true;
        if (!base)
            continue;
        const Layer *ab = a->clipToBelow ? a->clipBase() : (a->isClipBase() ? a : nullptr);
        if (ab == base)
            return true;
    }
    return false;
}

} // namespace wp
