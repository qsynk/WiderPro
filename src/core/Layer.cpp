#include "core/rig/Rig.h"
#include "core/Layer.h"

#include "core/Scene.h"
#include "core/Scene3D.h"

#include "core/EffectCatalog.h"
#include "core/EffectParams.h"

#include <algorithm>
#include <cmath>

#include <QCollator>
#include <QHash>
#include <QSet>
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
    case LayerType::Instance:
        return QCoreApplication::translate("wp", "Symbol");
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
    case Type::Space3D:
        return QCoreApplication::translate("wp", "3D");
    case Type::Nature:
        return QCoreApplication::translate("wp", "Nature");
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
    case Type::Space3D: {
        // A cube, so that a new layer shows something.
        auto space = Scene3D::create();
        space->apply(QStringLiteral("obj + cube at=0,0.5,0"));
        g.space = space;
        break;
    }
    case Type::Nature: // The ready ones: natureSettings()
        g.params = { { "nature", "rain" }, { "amount", 1.0 }, { "size", 1.0 }, { "speed", 1.0 },
            { "wind", 0.0 }, { "height", 0.9 }, { "tones", 3 }, { "color1", QColor(111, 131, 171) },
            { "color2", QColor(157, 179, 218) }, { "color3", QColor(219, 232, 255) },
            { "outline", false }, { "step", 2 }, { "seed", 1 } };
        break;
    }
    return g;
}

QString LayerEffect::typeName(Type t)
{
    const EffectInfo *i = effectInfo(t);
    return i ? i->name : QCoreApplication::translate("wp", "Unknown Effect");
}

LayerEffect LayerEffect::create(Type t)
{
    LayerEffect e;
    e.type = t;
    if (const EffectInfo *i = effectInfo(t))
        e.params = i->defaults;
    return e;
}

namespace {

    const QStringList kColorParts { QStringLiteral(".r"), QStringLiteral(".g"), QStringLiteral(".b"),
        QStringLiteral(".a") };

    QStringList tracksOf(const LayerEffect &e, const QString &key)
    {
        if (e.params.value(key).typeId() != QMetaType::QColor)
            return { key };
        QStringList out;
        for (const QString &part : kColorParts)
            out << key + part;
        return out;
    }

    ParamSpec::Kind kindOf(const LayerEffect &e, const QString &key)
    {
        if (const EffectInfo *i = effectInfo(e.type))
            for (const ParamSpec &s : i->params)
                if (s.key == key)
                    return s.kind;
        return ParamSpec::Kind::Number;
    }

    // The numbers of a value, one for each of its tracks.
    QVector<double> numbersOf(const QVariant &v)
    {
        if (v.typeId() != QMetaType::QColor)
            return { v.toDouble() };
        const QColor c = v.value<QColor>();
        return { double(c.red()), double(c.green()), double(c.blue()), double(c.alpha()) };
    }

} // namespace

bool LayerEffect::canAnimate(ParamSpec::Kind kind)
{
    // Curves, layers and colour lists are not numbers.
    return kind == ParamSpec::Kind::Number || kind == ParamSpec::Kind::Color
        || kind == ParamSpec::Kind::Bool || kind == ParamSpec::Kind::Choice;
}

bool LayerEffect::isAnimated() const
{
    return std::any_of(tracks.cbegin(), tracks.cend(), [](const AnimatedValue &v) { return v.isAnimated(); });
}

bool LayerEffect::isAnimated(const QString &key) const
{
    const auto it = tracks.constFind(tracksOf(*this, key).first());
    return it != tracks.cend() && it->isAnimated();
}

bool LayerEffect::hasKeyAt(const QString &key, int frame) const
{
    const auto it = tracks.constFind(tracksOf(*this, key).first());
    return it != tracks.cend() && it->hasKey(frame);
}

QVariantMap LayerEffect::paramsAt(double frame) const
{
    QVariantMap out = params;
    for (auto it = params.cbegin(); it != params.cend(); ++it) {
        if (tracks.isEmpty() || !isAnimated(it.key()))
            continue;
        QVector<double> v = numbersOf(it.value());
        const QStringList names = tracksOf(*this, it.key());
        for (int i = 0; i < v.size(); ++i)
            if (const auto t = tracks.constFind(names[i]); t != tracks.cend())
                v[i] = t->valueAt(frame);
        if (v.size() == 4) {
            // Easing may overshoot; a colour cannot.
            auto part = [&v](int i) { return std::clamp(int(std::lround(v[i])), 0, 255); };
            out[it.key()] = QColor(part(0), part(1), part(2), part(3));
        } else {
            const ParamSpec::Kind kind = kindOf(*this, it.key());
            out[it.key()] = kind == ParamSpec::Kind::Bool ? QVariant(v[0] >= 0.5)
                : kind == ParamSpec::Kind::Choice        ? QVariant(int(std::lround(v[0])))
                                                         : QVariant(v[0]);
        }
    }
    return out;
}

LayerEffect LayerEffect::at(double frame) const
{
    LayerEffect e = *this;
    e.params = paramsAt(frame);
    e.tracks.clear();
    return e;
}

void LayerEffect::setParam(const QString &key, const QVariant &value, int frame)
{
    if (!isAnimated(key)) {
        params[key] = value;
        return;
    }
    const QVector<double> v = numbersOf(value);
    const QStringList names = tracksOf(*this, key);
    for (int i = 0; i < std::min(v.size(), names.size()); ++i)
        tracks[names[i]].setKey(frame, v[i]);
}

void LayerEffect::addKey(const QString &key, int frame)
{
    if (!params.contains(key) || !canAnimate(kindOf(*this, key)))
        return;
    const QVariant now = paramsAt(frame).value(key);
    const QVector<double> v = numbersOf(now);
    const QStringList names = tracksOf(*this, key);
    // What is either one or the other jumps from key to key.
    const ParamSpec::Kind kind = kindOf(*this, key);
    const bool steps = kind == ParamSpec::Kind::Bool || kind == ParamSpec::Kind::Choice;
    for (int i = 0; i < names.size(); ++i) {
        AnimatedValue &t = tracks[names[i]];
        t.setKey(frame, v[i]);
        if (steps)
            t.setInterpolation(frame, Interpolation::Constant);
    }
}

void LayerEffect::removeKey(const QString &key, int frame)
{
    const QVariant now = paramsAt(frame).value(key);
    for (const QString &name : tracksOf(*this, key)) {
        const auto it = tracks.find(name);
        if (it == tracks.end())
            continue;
        it->removeKey(frame);
        if (!it->isAnimated())
            tracks.erase(it);
    }
    if (!isAnimated(key) && now.isValid())
        params[key] = now;
}

void LayerEffect::clearKeys(const QString &key, int frame)
{
    const QVariant now = paramsAt(frame).value(key);
    for (const QString &name : tracksOf(*this, key))
        tracks.remove(name);
    if (now.isValid())
        params[key] = now;
}

QVector<int> LayerEffect::keyFrames(const QString &key) const
{
    QSet<int> frames;
    const QStringList names = key.isEmpty() ? QStringList(tracks.keys()) : tracksOf(*this, key);
    for (const QString &name : names)
        if (const auto it = tracks.constFind(name); it != tracks.cend())
            for (const Keyframe &k : it->keys())
                frames.insert(k.frame);
    QVector<int> out(frames.cbegin(), frames.cend());
    std::sort(out.begin(), out.end());
    return out;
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
    if (rigidJoint >= 0)
        t *= wp::rig::attachment(*this, int(frame));
    double depth = transform.channel(Channel::PosZ).valueAt(frame);
    const Layer *top = this;
    for (const Layer *p = parent; p; p = p->parent) {
        t = t * p->transform.matrixAt(frame);
        if (p->rigidJoint >= 0)
            t *= wp::rig::attachment(*p, int(frame));
        depth += p->transform.channel(Channel::PosZ).valueAt(frame);
        top = p;
    }
    // Far layers are moved less by the camera than near ones (multiplane).
    if (depth != 0 && top->stage)
        t = t * camera::parallax(*top->stage, frame, depth);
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
    const bool longer = frameCount > exposure.size();
    exposure.resize(frameCount);
    if (longer && followLength)
        holdLastDrawing(exposure);
    for (auto &child : children)
        child->resizeExposure(frameCount);
}

void Layer::holdLastDrawing(QVector<QString> &exposure)
{
    int last = int(exposure.size()) - 1;
    while (last >= 0 && exposure[last].isEmpty())
        --last;
    for (int f = last + 1; last >= 0 && f < exposure.size(); ++f)
        exposure[f] = exposure[last];
}

QVector<LayerEffect> Layer::shownEffects() const
{
    QVector<LayerEffect> out = effects;
    if (tint.isValid() && tintAmount > 0) {
        LayerEffect e = LayerEffect::create(LayerEffect::Type::Tint);
        e.params[QStringLiteral("color")] = tint;
        e.params[QStringLiteral("amount")] = tintAmount;
        out.push_back(e);
    }
    return out;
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
    c->rig = src.rig;
    c->rigidJoint = src.rigidJoint;
    c->effects = src.effects;
    c->generator = src.generator;
    c->instance = src.instance;
    c->artMode = src.artMode;
    c->mask = src.mask;
    c->clipToBelow = src.clipToBelow;
    c->lockAlpha = src.lockAlpha;
    c->reference = src.reference;
    c->draft = src.draft;
    c->tint = src.tint;
    c->tintAmount = src.tintAmount;
    c->followLength = src.followLength;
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
    c->comic = src.comic;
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
    for (const EffectInfo &i : effectCatalog())
        out << i.type;
    return out;
}

bool LayerEffect::isImageEffect(Type t)
{
    return t != Type::MatteTone && t != Type::ColourOverride;
}

QVector<ParamSpec> LayerEffect::paramSpecs(Type t)
{
    const EffectInfo *i = effectInfo(t);
    return i ? i->params : QVector<ParamSpec>();
}

QVector<GeneratorSettings::Type> GeneratorSettings::allTypes()
{
    QVector<Type> out;
    for (int i = 0; i <= int(Type::Nature); ++i)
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
    case Type::Space3D:
        break; // Edited with its own tools
    case Type::Nature:
        return { choiceKeys("nature", "Kind",
                     { "drizzle", "rain", "storm", "rainground", "snow", "blizzard", "torch", "campfire", "blaze",
                         "chimney", "steam", "dust", "ripples", "sea", "waterfall", "puddle" }),
            num("amount", "Amount", 0, 4, 2), num("size", "Size", 0.1, 4, 2), num("speed", "Speed", 0, 4, 2),
            num("wind", "Wind", -1, 1, 2), num("height", "Height", 0, 1, 2), num("tones", "Tones", 2, 4, 0),
            col("color1", "Colour 1"), col("color2", "Colour 2"), col("color3", "Colour 3"),
            flag("outline", "Outline"), num("step", "Held frames", 1, 3, 0), num("seed", "Seed", 0, 9999, 0) };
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
        if (x >= 0 && y >= 0 && x < b.width() && y < b.height())
            marked = qAlpha(b.image().pixel(x, y)) / 255.0;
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
