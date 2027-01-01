#include "panels/colour/ArtColours.h"

#include "core/Commands.h"
#include "core/Selection.h"
#include "panels/colour/ColourOps.h"

#include <QCoreApplication>
#include <QHash>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <functional>

namespace wp::colourops {

namespace {

    QString tr(const char *s)
    {
        return QCoreApplication::translate("wp::ColourOps", s);
    }

    template <typename Art, typename Fn> void forEachContent(Art &drawing, const Fn &fn)
    {
        for (auto &art : drawing.art)
            fn(art);
        for (auto &sub : drawing.subArt)
            fn(sub.second);
    }

    const wp::Drawing *findIn(const Document &doc, Uid layer, const QString &name)
    {
        const wp::Layer *l = doc.scene().findLayer(layer);
        return l ? l->findDrawing(name) : nullptr;
    }

    // Pixels of `image` within `tolerance` of `from` are counted and, with `to`,
    // changed. The alpha of each pixel stays.
    qint64 replacePixels(QImage &image, const QColor &from, const QColor *to, int tolerance)
    {
        if (image.isNull())
            return 0;
        const int limit = static_cast<int>(std::lround(tolerance * 2.55));
        const int fr = from.red(), fg = from.green(), fb = from.blue();
        auto match = [&](QRgb p) {
            const int a = qAlpha(p);
            if (a == 0)
                return false;
            const int slack = limit * a / 255 + 1;
            return std::abs(qRed(p) - fr * a / 255) <= slack && std::abs(qGreen(p) - fg * a / 255) <= slack
                && std::abs(qBlue(p) - fb * a / 255) <= slack;
        };
        qint64 n = 0;
        bool detached = false;
        const QImage &view = image;
        for (int y = 0; y < view.height(); ++y) {
            const QRgb *in = reinterpret_cast<const QRgb *>(view.constScanLine(y));
            QRgb *out = detached ? reinterpret_cast<QRgb *>(image.scanLine(y)) : nullptr;
            for (int x = 0; x < view.width(); ++x) {
                const QRgb p = in[x];
                if (!match(p))
                    continue;
                ++n;
                if (!to)
                    continue;
                if (!out) {
                    out = reinterpret_cast<QRgb *>(image.scanLine(y)); // Copies the shared image once
                    in = out;
                    detached = true;
                }
                const int a = qAlpha(p);
                out[x] = qRgba(to->red() * a / 255, to->green() * a / 255, to->blue() * a / 255, a);
            }
        }
        return n;
    }

    // Changes the colour ids of lines and fills of the current layer (or of the
    // selection) through `map`, which returns the new id or 0.
    int remap(Document *doc, const QString &text, const std::function<ColorId(ColorId)> &map)
    {
        const bool selected = doc->hasSelection();
        const auto list = drawingsIn(*doc, selected ? Scope::Drawing : Scope::Layer);
        QVector<std::pair<Uid, wp::Drawing>> changes;
        int n = 0;
        for (const auto &[layerId, name] : list) {
            const wp::Drawing *src = findIn(*doc, layerId, name);
            const wp::Layer *layer = doc->scene().findLayer(layerId);
            if (!src || !layer)
                continue;
            const QTransform world = layer->worldTransform(doc->currentFrame());
            auto inside = [&](const QPointF &p) {
                return !selected || doc->selection().coverageAt(world.map(p)) >= 0.5;
            };
            wp::Drawing d = *src;
            const int before = n;
            forEachContent(d, [&](ArtContent &art) {
                for (VectorStroke &s : art.strokes) {
                    const ColorId to = map(s.color);
                    if (!to || to == s.color)
                        continue;
                    if (selected) {
                        const auto hits = std::count_if(s.points.begin(), s.points.end(),
                            [&](const StrokePoint &p) { return inside(p.pos); });
                        if (hits * 2 < s.points.size() || hits == 0)
                            continue;
                    }
                    s.color = to;
                    ++n;
                }
                for (FillRegion &f : art.fills) {
                    const ColorId to = map(f.color);
                    if (!to || to == f.color || !inside(f.path.boundingRect().center()))
                        continue;
                    f.color = to;
                    ++n;
                }
            });
            if (n != before)
                changes.push_back({ layerId, d });
        }
        if (changes.isEmpty())
            return 0;
        doc->beginMacro(text);
        for (const auto &c : changes)
            doc->setDrawing(c.first, c.second, text);
        doc->endMacro();
        return n;
    }

    // Art drawn with `ids` (which are about to go) gets free colours of the same
    // look, on every layer: a deleted colour would leave it magenta.
    void freeColoursOf(Document *doc, const QHash<ColorId, ColorId> &map)
    {
        if (map.isEmpty())
            return;
        QVector<std::pair<Uid, wp::Drawing>> changes;
        for (const wp::Layer *layer : doc->scene().drawingLayers())
            for (const auto &entry : layer->drawings) {
                wp::Drawing d = entry.second;
                bool changed = false;
                auto swap = [&](ColorId &id) {
                    if (const auto it = map.constFind(id); it != map.constEnd()) {
                        id = it.value();
                        changed = true;
                    }
                };
                forEachContent(d, [&](ArtContent &art) {
                    for (VectorStroke &s : art.strokes)
                        swap(s.color);
                    for (FillRegion &f : art.fills)
                        swap(f.color);
                });
                if (changed)
                    changes.push_back({ layer->uid, d });
            }
        for (const auto &c : changes)
            doc->setDrawing(c.first, c.second, tr("Keep the Look of Deleted Colours"));
    }

    // The free colour for every id of `ids` that no other palette defines.
    QHash<ColorId, ColorId> lastingLooks(const Document &doc, Uid palette, const QVector<ColorId> &ids)
    {
        QHash<ColorId, ColorId> map;
        const Palette *p = doc.scene().palettes.findPalette(palette);
        if (!p)
            return map;
        for (ColorId id : ids) {
            const Swatch *s = p->find(id);
            if (!s)
                continue;
            bool elsewhere = false;
            for (const Palette &q : doc.scene().palettes.palettes)
                elsewhere = elsewhere || (q.uid != palette && q.find(id));
            if (!elsewhere)
                map.insert(id, freeColor(s->representativeColor()));
        }
        return map;
    }

    // The colour in hand follows too, and comes back with undo.
    void keepCurrent(Document *doc, const QHash<ColorId, ColorId> &map)
    {
        const ColorId was = doc->currentColor();
        if (map.contains(was))
            doc->undoStack()->push(new SnapshotCommand<ColorId>(
                {}, was, map.value(was), [doc](const ColorId &id) { doc->setCurrentColor(id); }));
    }

} // namespace

QVector<std::pair<Uid, QString>> drawingsIn(const Document &doc, Scope scope, int *locked, bool withLocked)
{
    QVector<std::pair<Uid, QString>> out;
    if (locked)
        *locked = 0;
    const wp::Layer *current = doc.currentLayer();
    for (const wp::Layer *layer : doc.scene().drawingLayers()) {
        if (scope != Scope::Scene && layer != current && !(current && current->isAncestorOf(layer)))
            continue;
        if (!withLocked && layer->isEffectivelyLocked()) {
            if (locked)
                ++*locked;
            continue;
        }
        if (scope == Scope::Drawing) {
            const QString name = layer->drawingNameAt(doc.currentFrame());
            if (layer->findDrawing(name))
                out.push_back({ layer->uid, name });
        } else {
            for (const auto &entry : layer->drawings)
                out.push_back({ layer->uid, entry.first });
        }
    }
    return out;
}

Replacement replacement(const Document &doc, ColorId from, ColorId to, int tolerance)
{
    Replacement r;
    r.from = from;
    r.to = to;
    r.fromColour = doc.scene().palettes.colorOf(from);
    r.toColour = doc.scene().palettes.colorOf(to);
    r.tolerance = tolerance;
    return r;
}

void replaceInDrawing(wp::Drawing &drawing, const Replacement &r, bool dryRun, Hits *hits)
{
    if (!r.from || !r.to || r.from == r.to)
        return;
    Hits here;
    const bool sameLook = (r.fromColour.rgb() == r.toColour.rgb());
    auto visit = [&](ArtContent &art) {
        for (int i = 0; i < art.strokes.size(); ++i)
            if (std::as_const(art.strokes)[i].color == r.from) {
                ++here.objects;
                if (!dryRun)
                    art.strokes[i].color = r.to;
            }
        for (int i = 0; i < art.fills.size(); ++i)
            if (std::as_const(art.fills)[i].color == r.from) {
                ++here.objects;
                if (!dryRun)
                    art.fills[i].color = r.to;
            }
        if (!sameLook)
            here.pixels += replacePixels(art.bitmap.image, r.fromColour, dryRun ? nullptr : &r.toColour, r.tolerance);
    };
    forEachContent(drawing, visit);
    if (!here.none()) {
        hits->objects += here.objects;
        hits->pixels += here.pixels;
        ++hits->drawings;
    }
}

Hits replaceColour(Document *doc, const Replacement &r, Scope scope)
{
    Hits hits;
    QVector<std::pair<Uid, wp::Drawing>> changes;
    for (const auto &[layer, name] : drawingsIn(*doc, scope)) {
        const wp::Drawing *src = findIn(*doc, layer, name);
        if (!src)
            continue;
        wp::Drawing d = *src;
        const int before = hits.drawings;
        replaceInDrawing(d, r, false, &hits);
        if (hits.drawings != before)
            changes.push_back({ layer, d });
    }
    if (changes.isEmpty())
        return hits;
    doc->beginMacro(tr("Replace Colour"));
    for (const auto &c : changes)
        doc->setDrawing(c.first, c.second, tr("Replace Colour"));
    doc->endMacro();
    return hits;
}

int linkColours(Document *doc, ColorId only)
{
    const PaletteList &pl = doc->scene().palettes;
    const Swatch *one = only ? pl.resolve(only) : nullptr;
    return remap(doc, tr("Link Colours"), [&](ColorId id) -> ColorId {
        if (!isFreeColor(id))
            return 0;
        const QColor c = pl.colorOf(id);
        if (only)
            return one && !isFreeColor(only) && one->representativeColor().rgba() == c.rgba() ? only : 0;
        return pl.findColor(c);
    });
}

int unlinkColours(Document *doc, ColorId only)
{
    const PaletteList &pl = doc->scene().palettes;
    return remap(doc, tr("Unlink Colours"), [&](ColorId id) -> ColorId {
        if (isFreeColor(id) || (only && id != only))
            return 0;
        const Swatch *s = pl.resolve(id);
        return s && s->type == Swatch::Type::Solid ? freeColor(s->color) : 0;
    });
}

QVector<QColor> collectColours(const Document &doc, Scope scope)
{
    const PaletteList &pl = doc.scene().palettes;
    const auto list = drawingsIn(doc, scope, nullptr, true);
    QVector<QColor> out;
    QSet<QRgb> seen;
    for (const Palette &p : pl.palettes)
        for (const Swatch &s : p.swatches)
            seen.insert(s.color.rgb());

    // Lines and fills, in the order they appear.
    qint64 pixels = 0;
    for (const auto &[layer, name] : list) {
        const wp::Drawing *d = findIn(doc, layer, name);
        if (!d)
            continue;
        forEachContent(*d, [&](const ArtContent &art) {
            auto take = [&](ColorId id) {
                if (!isFreeColor(id))
                    return;
                const QColor c = pl.colorOf(id);
                if (!seen.contains(c.rgb())) {
                    seen.insert(c.rgb());
                    out.push_back(c);
                }
            };
            for (const VectorStroke &s : art.strokes)
                take(s.color);
            for (const FillRegion &f : art.fills)
                take(f.color);
            pixels += qint64(art.bitmap.image.width()) * art.bitmap.image.height();
        });
    }

    // Painted art: the colours of opaque pixels that cover a fair part. Large
    // scenes are sampled, so the wait stays short.
    const int stride = std::max(1, int(std::ceil(std::sqrt(double(pixels) / 4e6))));
    QHash<QRgb, int> count;
    int total = 0;
    for (const auto &[layer, name] : list) {
        const wp::Drawing *d = findIn(doc, layer, name);
        if (!d)
            continue;
        forEachContent(*d, [&](const ArtContent &art) {
            const QImage &img = art.bitmap.image;
            for (int y = 0; y < img.height(); y += stride) {
                const QRgb *in = reinterpret_cast<const QRgb *>(img.constScanLine(y));
                for (int x = 0; x < img.width(); x += stride)
                    if (qAlpha(in[x]) >= 250) {
                        ++count[in[x] | 0xff000000u];
                        ++total;
                    }
            }
        });
    }
    QVector<std::pair<int, QRgb>> ranked;
    for (auto it = count.constBegin(); it != count.constEnd(); ++it)
        if (it.value() * 500 >= total)
            ranked.push_back({ it.value(), it.key() });
    std::sort(ranked.begin(), ranked.end(), [](const auto &a, const auto &b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    });
    auto near = [](const QColor &a, const QColor &b) {
        return std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) + std::abs(a.blue() - b.blue()) < 12;
    };
    int painted = 0;
    for (const auto &entry : ranked) {
        const QColor c = QColor::fromRgb(entry.second);
        if (seen.contains(c.rgb())
            || std::any_of(out.begin(), out.end(), [&](const QColor &o) { return near(o, c); }))
            continue;
        out.push_back(c);
        if (++painted == 48)
            break;
    }
    return out;
}

Uid collectIntoPalette(Document *doc, Scope scope, const QString &name)
{
    const QVector<QColor> colours = collectColours(*doc, scope);
    if (colours.isEmpty())
        return 0;
    QString title = name;
    if (title.isEmpty()) {
        const wp::Layer *l = doc->currentLayer();
        title = scope == Scope::Scene || !l ? tr("Colours of the Scene") : tr("Colours of %1").arg(l->name);
    }
    Palette p;
    p.uid = newUid();
    p.name = title;
    for (const QColor &c : colours)
        p.addSolid(c.name(c.alpha() < 255 ? QColor::HexArgb : QColor::HexRgb).toUpper(), c);
    const Uid uid = p.uid;
    doc->modifyPalettes(tr("Collect Colours"), [&](PaletteList &l) { l.palettes.push_back(p); });
    return uid;
}

int removeColours(Document *doc, Uid palette, const QVector<ColorId> &ids)
{
    const Palette *p = doc->scene().palettes.findPalette(palette);
    if (!p || std::none_of(ids.begin(), ids.end(), [p](ColorId id) { return p->indexOf(id) >= 0; }))
        return 0;
    const QHash<ColorId, ColorId> map = lastingLooks(*doc, palette, ids);
    doc->beginMacro(ids.size() > 1 ? tr("Delete Colours") : tr("Delete Colour"));
    freeColoursOf(doc, map);
    const int n = deleteSwatches(doc, palette, ids);
    keepCurrent(doc, map);
    doc->endMacro();
    return n;
}

bool removePalette(Document *doc, Uid palette)
{
    const PaletteList &pl = doc->scene().palettes;
    const Palette *p = pl.findPalette(palette);
    if (!p || pl.palettes.size() <= 1)
        return false;
    QVector<ColorId> ids;
    for (const Swatch &s : p->swatches)
        ids.push_back(s.id);
    const QHash<ColorId, ColorId> map = lastingLooks(*doc, palette, ids);
    doc->beginMacro(tr("Delete Palette"));
    freeColoursOf(doc, map);
    const bool done = deletePalette(doc, palette);
    keepCurrent(doc, map);
    doc->endMacro();
    return done;
}

} // namespace wp::colourops
