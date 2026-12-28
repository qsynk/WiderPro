#include "panels/colour/ColourOps.h"

#include "app/Preferences.h"
#include "io/ProjectIO.h"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>

namespace wp::colourops {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::ColourOps", s);
}

int paletteIndex(const PaletteList &l, Uid uid)
{
    for (int i = 0; i < l.palettes.size(); ++i)
        if (l.palettes[i].uid == uid)
            return i;
    return -1;
}

QString uniqueName(const PaletteList &l, const QString &base)
{
    auto taken = [&](const QString &n) {
        for (const Palette &p : l.palettes)
            if (p.name == n)
                return true;
        return false;
    };
    if (!taken(base))
        return base;
    for (int i = 2;; ++i) {
        const QString n = QStringLiteral("%1 %2").arg(base).arg(i);
        if (!taken(n))
            return n;
    }
}

} // namespace

Uid addPalette(Document *doc, const QString &name)
{
    Palette p;
    p.uid = newUid();
    Uid result = p.uid;
    doc->modifyPalettes(tr("New Palette"), [&](PaletteList &l) {
        p.name = uniqueName(l, name.isEmpty() ? tr("New Palette") : name);
        p.addSolid(tr("Colour"), Qt::black);
        l.palettes.push_back(p);
    });
    return result;
}

Uid clonePalette(Document *doc, Uid source, const QString &name)
{
    Uid result = 0;
    doc->modifyPalettes(tr("Clone Palette"), [&](PaletteList &l) {
        const int i = paletteIndex(l, source);
        if (i < 0)
            return;
        const Palette c = l.palettes[i].cloned(
            uniqueName(l, name.isEmpty() ? tr("%1 (clone)").arg(l.palettes[i].name) : name));
        result = c.uid;
        l.palettes.insert(i, c); // The clone takes priority over the original
    });
    return result;
}

Uid duplicatePalette(Document *doc, Uid source, const QString &name)
{
    Uid result = 0;
    doc->modifyPalettes(tr("Duplicate Palette"), [&](PaletteList &l) {
        const int i = paletteIndex(l, source);
        if (i < 0)
            return;
        const Palette c = l.palettes[i].duplicated(
            uniqueName(l, name.isEmpty() ? tr("%1 copy").arg(l.palettes[i].name) : name));
        result = c.uid;
        l.palettes.insert(i + 1, c);
    });
    return result;
}

bool renamePalette(Document *doc, Uid uid, const QString &name)
{
    const QString n = name.trimmed();
    const Palette *p = doc->scene().palettes.findPalette(uid);
    if (!p || n.isEmpty() || p->name == n)
        return false;
    doc->modifyPalettes(tr("Rename Palette"), [&](PaletteList &l) {
        if (Palette *q = l.findPalette(uid))
            q->name = n;
    });
    return true;
}

bool deletePalette(Document *doc, Uid uid)
{
    const PaletteList &pl = doc->scene().palettes;
    if (pl.palettes.size() <= 1 || !pl.findPalette(uid))
        return false;
    doc->modifyPalettes(tr("Delete Palette"), [&](PaletteList &l) {
        const int i = paletteIndex(l, uid);
        if (i >= 0)
            l.palettes.remove(i);
    });
    return true;
}

bool movePalette(Document *doc, Uid uid, int delta)
{
    const PaletteList &pl = doc->scene().palettes;
    const int i = paletteIndex(pl, uid);
    const int j = i + delta;
    if (i < 0 || j < 0 || j >= pl.palettes.size() || delta == 0)
        return false;
    doc->modifyPalettes(tr("Change Palette Priority"),
        [&](PaletteList &l) { std::swap(l.palettes[i], l.palettes[j]); });
    return true;
}

Uid importPalette(Document *doc, const QString &path, QString *error)
{
    Palette p;
    if (!io::loadPalette(path, &p, error))
        return 0;
    if (p.uid == 0 || doc->scene().palettes.findPalette(p.uid))
        p.uid = newUid();
    Uid result = p.uid;
    doc->modifyPalettes(tr("Import Palette"), [&](PaletteList &l) {
        p.name = uniqueName(l, p.name.isEmpty() ? tr("Imported") : p.name);
        l.palettes.push_back(p);
    });
    return result;
}

bool exportPalette(const Document *doc, Uid uid, const QString &path, QString *error)
{
    const Palette *p = doc->scene().palettes.findPalette(uid);
    if (!p) {
        if (error)
            *error = tr("No such palette.");
        return false;
    }
    return io::savePalette(*p, path, error);
}

ColorId addSwatch(Document *doc, Uid palette, const QString &name, const QColor &color)
{
    ColorId id = 0;
    doc->modifyPalettes(tr("Add Colour"), [&](PaletteList &l) {
        if (Palette *p = l.findPalette(palette))
            id = p->addSolid(name.isEmpty() ? tr("Colour %1").arg(p->swatches.size() + 1) : name,
                color);
    });
    return id;
}

bool renameSwatch(Document *doc, Uid palette, ColorId id, const QString &name)
{
    const Palette *p = doc->scene().palettes.findPalette(palette);
    const Swatch *s = p ? p->find(id) : nullptr;
    if (!s || name.trimmed().isEmpty() || s->name == name.trimmed())
        return false;
    doc->modifyPalettes(tr("Rename Colour"), [&](PaletteList &l) {
        if (Palette *q = l.findPalette(palette))
            if (Swatch *w = q->find(id))
                w->name = name.trimmed();
    });
    return true;
}

bool deleteSwatch(Document *doc, Uid palette, ColorId id)
{
    const Palette *p = doc->scene().palettes.findPalette(palette);
    if (!p || p->indexOf(id) < 0)
        return false;
    doc->modifyPalettes(tr("Delete Colour"), [&](PaletteList &l) {
        if (Palette *q = l.findPalette(palette)) {
            const int i = q->indexOf(id);
            if (i >= 0)
                q->swatches.remove(i);
        }
    });
    return true;
}

ColorId duplicateSwatch(Document *doc, Uid palette, ColorId id)
{
    ColorId result = 0;
    doc->modifyPalettes(tr("Duplicate Colour"), [&](PaletteList &l) {
        Palette *q = l.findPalette(palette);
        if (!q)
            return;
        const int i = q->indexOf(id);
        if (i < 0)
            return;
        Swatch s = q->swatches[i];
        s.id = newUid();
        s.name = tr("%1 copy").arg(s.name);
        result = s.id;
        q->swatches.insert(i + 1, s);
    });
    return result;
}

bool setSwatchProtected(Document *doc, Uid palette, ColorId id, bool on)
{
    const Palette *p = doc->scene().palettes.findPalette(palette);
    const Swatch *s = p ? p->find(id) : nullptr;
    if (!s || s->isProtected == on)
        return false;
    doc->modifyPalettes(on ? tr("Protect Colour") : tr("Unprotect Colour"), [&](PaletteList &l) {
        if (Palette *q = l.findPalette(palette))
            if (Swatch *w = q->find(id))
                w->isProtected = on;
    });
    return true;
}

bool moveSwatch(Document *doc, Uid palette, int from, int to)
{
    const Palette *p = doc->scene().palettes.findPalette(palette);
    if (!p || from < 0 || to < 0 || from >= p->swatches.size() || to >= p->swatches.size()
        || from == to)
        return false;
    doc->modifyPalettes(tr("Reorder Colours"), [&](PaletteList &l) {
        if (Palette *q = l.findPalette(palette))
            q->swatches.move(from, to);
    });
    return true;
}

bool setSwatchLook(Document *doc, Uid palette, const Swatch &s, const QString &mergeKey)
{
    const Palette *p = doc->scene().palettes.findPalette(palette);
    const Swatch *cur = p ? p->find(s.id) : nullptr;
    if (!cur)
        return false;
    if (cur->type == s.type && cur->color == s.color && cur->stops == s.stops
        && cur->gradientAngle == s.gradientAngle)
        return false;
    doc->modifyPalettes(
        tr("Edit Colour"),
        [&](PaletteList &l) {
            if (Palette *q = l.findPalette(palette))
                if (Swatch *w = q->find(s.id)) {
                    w->type = s.type;
                    w->color = s.color;
                    w->stops = s.stops;
                    w->gradientAngle = s.gradientAngle;
                }
        },
        mergeKey);
    return true;
}

// ---------------------------------------------------------------------------
QColor tintColor(const QColor &c, const TintParams &p)
{
    if (p.isNoop() || !c.isValid())
        return c;
    const int alpha = c.alpha();
    QColor hsv = c.toHsv();
    double h = hsv.hsvHueF() * 360.0;
    if (h < 0)
        h = 0;
    double s = hsv.hsvSaturationF();
    double v = hsv.valueF();
    if (hsv.hsvHueF() >= 0)
        h = std::fmod(std::fmod(h + p.hueShift, 360.0) + 360.0, 360.0);
    s = std::clamp(s + p.saturationShift / 100.0, 0.0, 1.0);
    v = std::clamp(v + p.valueShift / 100.0, 0.0, 1.0);
    QColor out = QColor::fromHsvF(h / 360.0, s, v);
    const double t = std::clamp(p.amount / 100.0, 0.0, 1.0);
    if (t > 0) {
        out = QColor::fromRgbF(float(out.redF() + (p.tint.redF() - out.redF()) * t),
            float(out.greenF() + (p.tint.greenF() - out.greenF()) * t),
            float(out.blueF() + (p.tint.blueF() - out.blueF()) * t));
    }
    out.setAlpha(alpha);
    return out;
}

Swatch tintSwatch(const Swatch &s, const TintParams &p)
{
    Swatch r = s;
    r.color = tintColor(s.color, p);
    for (QGradientStop &st : r.stops)
        st.second = tintColor(st.second, p);
    return r;
}

int applyTint(Document *doc, Uid palette, const QSet<ColorId> &ids, const TintParams &p)
{
    const Palette *pal = doc->scene().palettes.findPalette(palette);
    if (!pal || p.isNoop())
        return 0;
    int count = 0;
    doc->modifyPalettes(tr("Tint Colours"), [&](PaletteList &l) {
        Palette *q = l.findPalette(palette);
        if (!q)
            return;
        for (Swatch &s : q->swatches)
            if (ids.isEmpty() || ids.contains(s.id)) {
                s = tintSwatch(s, p);
                ++count;
            }
    });
    return count;
}

// ---------------------------------------------------------------------------
int recolourDrawings(Document *doc, ColorId from, ColorId to, bool currentLayerOnly)
{
    if (from == to || from == 0)
        return 0;
    struct Change {
        Uid layer;
        Drawing drawing;
    };
    QVector<Change> changes;
    auto scan = [&](Layer *layer) {
        if (!layer || !layer->isDrawingLayer())
            return;
        for (const auto &[name, drawing] : layer->drawings) {
            Drawing d = drawing;
            bool changed = false;
            auto recolour = [&](ArtContent &art) {
                for (VectorStroke &s : art.strokes)
                    if (s.color == from) {
                        s.color = to;
                        changed = true;
                    }
                for (FillRegion &f : art.fills)
                    if (f.color == from) {
                        f.color = to;
                        changed = true;
                    }
            };
            for (ArtContent &art : d.art)
                recolour(art);
            for (auto &kv : d.subArt)
                recolour(kv.second);
            if (changed)
                changes.push_back({ layer->uid, d });
        }
    };
    if (currentLayerOnly)
        scan(doc->currentLayer());
    else
        for (Layer *l : doc->scene().drawingLayers())
            scan(l);
    if (changes.isEmpty())
        return 0;
    doc->beginMacro(tr("Recolour Drawings"));
    for (const Change &c : changes)
        doc->setDrawing(c.layer, c.drawing, tr("Recolour Drawings"));
    doc->endMacro();
    return int(changes.size());
}

void rememberColour(const QColor &color)
{
    if (!color.isValid())
        return;
    const QString key = QStringLiteral("colour/history");
    QStringList list = Preferences::instance()->value(key).toStringList();
    const QString name = color.name(QColor::HexArgb);
    if (!list.isEmpty() && list.first() == name)
        return;
    list.removeAll(name);
    list.prepend(name);
    while (list.size() > 64)
        list.removeLast();
    Preferences::instance()->setValue(key, list);
}

} // namespace wp::colourops
