#include "core/Palette.h"

#include <QReadWriteLock>

#include <memory>
#include <unordered_map>

#include <QCoreApplication>
#include <QLinearGradient>
#include <QRadialGradient>
#include <QtMath>

namespace wp {

QBrush Swatch::brush(const QRectF &bounds) const
{
    if (type == Type::Solid || stops.size() < 2)
        return QBrush(color);

    if (type == Type::LinearGradient) {
        const QPointF c = bounds.center();
        const double rad = qDegreesToRadians(gradientAngle);
        const double half = 0.5 * std::max(bounds.width(), bounds.height());
        const QPointF d(std::cos(rad) * half, std::sin(rad) * half);
        QLinearGradient g(c - d, c + d);
        g.setStops(stops);
        return QBrush(g);
    }
    const double radius = 0.5 * std::max(bounds.width(), bounds.height());
    QRadialGradient g(bounds.center(), std::max(radius, 1.0));
    g.setStops(stops);
    return QBrush(g);
}

QColor Swatch::representativeColor() const
{
    if (type == Type::Solid || stops.isEmpty())
        return color;
    return stops.first().second;
}

const Swatch *Palette::find(ColorId id) const
{
    for (const Swatch &s : swatches)
        if (s.id == id)
            return &s;
    return nullptr;
}

Swatch *Palette::find(ColorId id)
{
    for (Swatch &s : swatches)
        if (s.id == id)
            return &s;
    return nullptr;
}

int Palette::indexOf(ColorId id) const
{
    for (int i = 0; i < swatches.size(); ++i)
        if (swatches[i].id == id)
            return i;
    return -1;
}

ColorId Palette::addSolid(const QString &n, const QColor &c)
{
    Swatch s;
    s.id = newUid();
    s.name = n;
    s.color = c;
    swatches.push_back(s);
    return s.id;
}

Palette Palette::cloned(const QString &newName) const
{
    Palette p = *this;
    p.uid = newUid();
    p.name = newName;
    return p;
}

Palette Palette::duplicated(const QString &newName) const
{
    Palette p = *this;
    p.uid = newUid();
    p.name = newName;
    for (Swatch &s : p.swatches)
        s.id = newUid();
    return p;
}

Palette Palette::createDefault()
{
    Palette p;
    p.uid = newUid();
    p.name = QCoreApplication::translate("wp", "Default");
    const struct {
        const char *name;
        QRgb rgb;
    } colors[] = {
        { "Black", 0xff000000 },
        { "White", 0xffffffff },
        { "Grey 25", 0xff404040 },
        { "Grey 50", 0xff808080 },
        { "Grey 75", 0xffc0c0c0 },
        { "Red", 0xffe53935 },
        { "Orange", 0xfffb8c00 },
        { "Yellow", 0xfffdd835 },
        { "Green", 0xff43a047 },
        { "Teal", 0xff00897b },
        { "Blue", 0xff1e88e5 },
        { "Indigo", 0xff3949ab },
        { "Purple", 0xff8e24aa },
        { "Pink", 0xffd81b60 },
        { "Brown", 0xff6d4c41 },
        { "Skin Light", 0xffffd7b5 },
        { "Skin Mid", 0xffe0a77a },
        { "Skin Dark", 0xff8d5524 },
        { "Shadow", 0x80202040 },
        { "Highlight", 0xc0ffffff },
    };
    for (const auto &c : colors)
        p.addSolid(QCoreApplication::translate("wp", c.name), QColor::fromRgba(c.rgb));
    return p;
}

namespace {

    // The upper half marks a free colour, the lower is 0xAARRGGBB. Random ids
    // hit this mark once in four thousand million.
    constexpr ColorId kFreeMark = ColorId(0xC0104F00u) << 32;
    constexpr ColorId kFreeMask = ColorId(0xFFFFFFFFu) << 32;

    // Swatches for resolve(), made once for each colour and then kept: render
    // threads hold on to them.
    const Swatch *freeSwatch(ColorId id)
    {
        static QReadWriteLock lock;
        static std::unordered_map<ColorId, std::unique_ptr<Swatch>> all;
        {
            QReadLocker read(&lock);
            if (const auto it = all.find(id); it != all.end())
                return it->second.get();
        }
        QWriteLocker write(&lock);
        std::unique_ptr<Swatch> &s = all[id];
        if (!s) {
            s = std::make_unique<Swatch>();
            s->id = id;
            s->color = QColor::fromRgba(QRgb(id & 0xFFFFFFFFu));
            s->name = s->color.name().toUpper();
        }
        return s.get();
    }

} // namespace

ColorId freeColor(const QColor &color)
{
    return kFreeMark | ColorId(color.rgba());
}

bool isFreeColor(ColorId id)
{
    return (id & kFreeMask) == kFreeMark;
}

const Swatch *PaletteList::resolve(ColorId id) const
{
    if (isFreeColor(id))
        return freeSwatch(id);
    for (const Palette &p : palettes)
        if (const Swatch *s = p.find(id))
            return s;
    return nullptr;
}

QColor PaletteList::colorOf(ColorId id) const
{
    if (isFreeColor(id))
        return QColor::fromRgba(QRgb(id & 0xFFFFFFFFu));
    if (const Swatch *s = resolve(id))
        return s->representativeColor();
    return QColor(255, 0, 255);
}

QBrush PaletteList::brushOf(ColorId id, const QRectF &bounds) const
{
    if (const Swatch *s = resolve(id))
        return s->brush(bounds);
    return QBrush(QColor(255, 0, 255));
}

bool PaletteList::isProtected(ColorId id) const
{
    const Swatch *s = resolve(id);
    return s && s->isProtected;
}

Palette *PaletteList::findPalette(Uid uid)
{
    for (Palette &p : palettes)
        if (p.uid == uid)
            return &p;
    return nullptr;
}

const Palette *PaletteList::findPalette(Uid uid) const
{
    for (const Palette &p : palettes)
        if (p.uid == uid)
            return &p;
    return nullptr;
}

Palette *PaletteList::paletteOf(ColorId id)
{
    for (Palette &p : palettes)
        if (p.find(id))
            return &p;
    return nullptr;
}

ColorId PaletteList::findColor(const QColor &c) const
{
    for (const Palette &p : palettes)
        for (const Swatch &s : p.swatches)
            if (s.type == Swatch::Type::Solid && s.color.rgba() == c.rgba())
                return s.id;
    return 0;
}

ColorId PaletteList::idFor(const QColor &c) const
{
    const ColorId id = findColor(c);
    return id ? id : freeColor(c);
}

} // namespace wp
