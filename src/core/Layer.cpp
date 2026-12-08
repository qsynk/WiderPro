#include "core/Layer.h"

#include <QCollator>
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
    };
}

QString blendModeName(BlendMode mode)
{
    return blendModeNames().value(int(mode));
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
    QString candidate = QString::number(highest + 1);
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

std::unique_ptr<Layer> Layer::clone(bool newUids) const
{
    auto c = std::make_unique<Layer>(type, name);
    c->uid = newUids ? newUid() : uid;
    c->visible = visible;
    c->locked = locked;
    c->expanded = expanded;
    c->tagColor = tagColor;
    c->blend = blend;
    c->transform = transform;
    c->effects = effects;
    c->artMode = artMode;
    c->drawings = drawings;
    c->exposure = exposure;
    c->subLayers = subLayers;
    c->cellNotes = cellNotes;
    c->charts = charts;
    for (const auto &child : children)
        c->addChild(child->clone(newUids));
    return c;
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
    }
    return {};
}

} // namespace wp
