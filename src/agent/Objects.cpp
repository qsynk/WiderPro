#include "agent/Objects.h"

#include "agent/Ids.h"
#include "agent/Controls.h"
#include "agent/LetterOps.h"
#include "agent/PathText.h"
#include "geom/BrushVectorStroke.h"
#include "core/BrushLibrary.h"
#include "core/Document.h"
#include "core/EffectCatalog.h"
#include "core/TextSource.h"
#include "geom/StrokeGeometry.h"
#include "lettering/Lettering.h"

#include <QHash>
#include <QCoreApplication>

#include <algorithm>
#include <cmath>
#include <map>

namespace wp::agent {

// ---- Words of the language ----------------------------------------------------------

QColor readColor(const QString &text)
{
    if (text.startsWith(QLatin1Char('#'))) {
        bool ok = false;
        const uint v = text.mid(1).toUInt(&ok, 16);
        if (!ok)
            return {};
        switch (text.size()) {
        case 4:
            return QColor(int((v >> 8) * 17), int((v >> 4 & 15) * 17), int((v & 15) * 17));
        case 7:
            return QColor(int(v >> 16), int(v >> 8 & 255), int(v & 255));
        case 9: // The web's order, with the opacity last
            return QColor(int(v >> 24), int(v >> 16 & 255), int(v >> 8 & 255), int(v & 255));
        default:
            return {};
        }
    }
    return !text.isEmpty() && text.at(0).isLetter() ? QColor::fromString(text) : QColor();
}

QColor mixed(const QColor &a, const QColor &b, double t)
{
    if (!a.isValid() || !b.isValid())
        return t < 0.5 ? a : b;
    const auto part = [t](int x, int y) { return int(std::lround(x + (y - x) * t)); };
    return QColor(part(a.red(), b.red()), part(a.green(), b.green()), part(a.blue(), b.blue()),
        part(a.alpha(), b.alpha()));
}

QString readRamp(const QStringList &words, Ramp *ramp)
{
    const QString use = QStringLiteral(
        "fill lin x1 y1 x2 y2 0 #RRGGBB 1 #RRGGBB, fill rad cx cy r 0 #RRGGBB 1 #RRGGBB, on, none, odd, nonzero");
    const bool linear = words.value(0) == QLatin1String("lin");
    ramp->radial = words.value(0) == QLatin1String("rad");
    if (!linear && !ramp->radial)
        return use;
    const int count = linear ? 4 : 3;
    double v[4] {};
    for (int i = 0; i < count; ++i) {
        bool ok = false;
        v[i] = words.value(1 + i).toDouble(&ok);
        if (!ok || !std::isfinite(v[i]))
            return use;
    }
    ramp->from = QPointF(v[0], v[1]);
    ramp->to = linear ? QPointF(v[2], v[3]) : QPointF(v[0] + v[2], v[1]);
    const QStringList stops = words.mid(1 + count);
    if (stops.size() < 4 || stops.size() % 2)
        return QStringLiteral("a ramp needs two or more stops, each a place 0..1 and a colour");
    for (int i = 0; i < stops.size(); i += 2) {
        bool ok = false;
        const double at = stops[i].toDouble(&ok);
        const QColor c = readColor(stops[i + 1]);
        if (!ok || at < 0 || at > 1 || !c.isValid())
            return QStringLiteral("stop \"%1 %2\": a place 0..1 and #RRGGBB or #RRGGBBAA")
                .arg(stops[i].left(20), stops[i + 1].left(20));
        ramp->stops << QGradientStop(at, c);
    }
    return {};
}

namespace {

    QString plain(const QString &text)
    {
        QString out;
        for (const QChar c : text)
            if (c.isLetterOrNumber())
                out += c.toLower();
        return out;
    }

    struct BrushValue {
        const char *key;
        double lo, hi;
        double &(*of)(BrushPreset &);
    };
    const QVector<BrushValue> &brushValues()
    {
        static const QVector<BrushValue> all {
            { "flow", 0, 1, [](BrushPreset &b) -> double & { return b.flow; } },
            { "op", 0, 1, [](BrushPreset &b) -> double & { return b.opacity; } },
            { "hard", 0, 1, [](BrushPreset &b) -> double & { return b.tip.hardness; } },
            { "space", .005, 5, [](BrushPreset &b) -> double & { return b.spacing; } },
            { "scatter", 0, 10, [](BrushPreset &b) -> double & { return b.scatter; } },
            { "round", .05, 1, [](BrushPreset &b) -> double & { return b.tip.roundness; } },
            { "angle", -360, 360, [](BrushPreset &b) -> double & { return b.tip.angle; } },
            { "min", 0, 1, [](BrushPreset &b) -> double & { return b.sizeDynamic.minimum; } },
            { "tex", 0, 1, [](BrushPreset &b) -> double & { return b.texture.strength; } },
            { "mix", 0, 1, [](BrushPreset &b) -> double & { return b.mixing; } },
            { "hue", 0, .5, [](BrushPreset &b) -> double & { return b.hueJitter; } },
            { "sat", 0, 1, [](BrushPreset &b) -> double & { return b.saturationJitter; } },
            { "val", 0, 1, [](BrushPreset &b) -> double & { return b.valueJitter; } },
            { "start", 0, 5000, [](BrushPreset &b) -> double & { return b.taperStart; } },
            { "end", 0, 5000, [](BrushPreset &b) -> double & { return b.taperEnd; } },
            { "wet", 0, 1, [](BrushPreset &b) -> double & { return b.wetEdge; } },
            { "wetpx", 1, 40, [](BrushPreset &b) -> double & { return b.wetEdgeWidth; } },
        };
        return all;
    }

} // namespace

const BrushPreset *findBrush(const QString &name)
{
    auto *lib = BrushLibrary::instance();
    if (const BrushPreset *p = lib->preset(name))
        return p;
    if (const BrushPreset *p = lib->preset(QStringLiteral("builtin.") + name))
        return p;
    const QString wanted = plain(name);
    for (const BrushPreset *p : lib->allPresets())
        if (!wanted.isEmpty() && plain(p->name) == wanted)
            return p;
    return nullptr;
}

QStringList closeBrushes(const QString &name)
{
    const auto all = BrushLibrary::instance()->allPresets();
    const QString wanted = plain(name);
    QStringList out;
    const auto shown = [](const BrushPreset *p) {
        return p->id.startsWith(QLatin1String("builtin.")) ? p->id.mid(8) : p->id;
    };
    for (const BrushPreset *p : all)
        if (out.size() < 6 && !wanted.isEmpty()
            && (plain(p->name).contains(wanted) || plain(p->group).contains(wanted) || wanted.contains(plain(p->name))))
            out << shown(p);
    for (const BrushPreset *p : all)
        if (out.size() < 6 && !out.contains(shown(p)))
            out << shown(p);
    return out;
}

bool setBrushValue(BrushPreset &brush, const QString &key, double value)
{
    if (key == QLatin1String("build") && (value == 0 || value == 1 || value == 2)) {
        brush.build = BrushPreset::Build(int(value));
        return true;
    }
    if (key == QLatin1String("ribbon") && (value == 0 || value == 1)) {
        brush.tip.ribbon = value == 1;
        return true;
    }
    for (const BrushValue &v : brushValues())
        if (key == QLatin1String(v.key) && value >= v.lo && value <= v.hi) {
            v.of(brush) = value;
            return true;
        }
    return false;
}

QString brushKeys()
{
    QStringList out { QStringLiteral("sz") };
    for (const BrushValue &v : brushValues())
        out << QStringLiteral("%1=%2..%3").arg(QLatin1String(v.key)).arg(v.lo).arg(v.hi);
    out << QStringLiteral("build=0(glaze)|1(strong)|2(on itself) ribbon=0|1");
    return out.join(QLatin1Char(' '));
}

bool layerOption(const Document &doc, const QString &word, LayerChange *change, QString *why)
{
    const auto add = [&](std::function<void(Layer &)> fn) {
        if (change)
            change->apply << std::move(fn);
        return true;
    };
    const auto wrong = [&](const QString &text) {
        *why = text;
        return false;
    };
    const QString key = word.section(QLatin1Char('='), 0, 0), value = word.section(QLatin1Char('='), 1);
    if (word.contains(QLatin1Char('='))) {
        if (key == QLatin1String("op")) {
            bool ok = false;
            const double v = value.toDouble(&ok);
            if (!ok || v < 0 || v > 100)
                return wrong(QStringLiteral("op=0..100"));
            return add([v](Layer &l) {
                l.transform.channel(Channel::Opacity).clearKeys();
                l.transform.channel(Channel::Opacity).setBaseValue(v);
            });
        }
        if (key == QLatin1String("blend")) {
            QStringList names;
            for (int i = 0; i <= int(BlendMode::PassThrough); ++i) {
                const QString name = plain(blendModeName(BlendMode(i)));
                if (name == plain(value) || (name.startsWith(QLatin1String("colour")) && plain(value) == QStringLiteral("color") + name.mid(6)))
                    return add([i](Layer &l) { l.blend = BlendMode(i); });
                names << name;
            }
            return wrong(QStringLiteral("blend=%1").arg(names.join(QLatin1Char('|'))));
        }
        if (key == QLatin1String("in") || key == QLatin1String("above") || key == QLatin1String("below")) {
            const Uid uid = ids::find(doc, value);
            const Layer *l = doc.layer(uid);
            if (!l || (key == QLatin1String("in") && !l->isContainer()))
                return wrong(QStringLiteral("%1=ID of a %2").arg(key, key == QLatin1String("in") ? "group" : "layer"));
            if (change)
                (key == QLatin1String("in") ? change->in : key == QLatin1String("above") ? change->above : change->below) = uid;
            return true;
        }
        return wrong(QStringLiteral("layer options: op= blend= in= above= below= clip lock alpha draft ref hide show, - turns off"));
    }
    if (word == QLatin1String("show") || word == QLatin1String("hide"))
        return add([on = word == QLatin1String("show")](Layer &l) { l.visible = on; });
    static const QMap<QString, bool Layer::*> flags { { "clip", &Layer::clipToBelow },
        { "lock", &Layer::locked }, { "alpha", &Layer::lockAlpha }, { "draft", &Layer::draft },
        { "ref", &Layer::reference } };
    const bool on = !word.startsWith(QLatin1Char('-'));
    const QString name = on ? word : word.mid(1);
    if (!flags.contains(name))
        return wrong(QStringLiteral("unknown layer option \"%1\"").arg(word.left(30)));
    return add([field = flags.value(name), on](Layer &l) { l.*field = on; });
}

QString moveLayer(Document &doc, Uid uid, const LayerChange &change)
{
    const Uid beside = change.above ? change.above : change.below;
    if (!beside && !change.in)
        return {};
    if (beside == uid || change.in == uid)
        return QStringLiteral("a layer cannot be moved to itself");
    const Layer *other = beside ? doc.layer(beside) : nullptr;
    const Layer *l = doc.layer(uid);
    if (!l || (beside && (!other || !other->parent)))
        return QStringLiteral("no such layer");
    const Uid parent = change.in ? change.in : other->parent->uid;
    int index = 0;
    if (other) {
        index = other->indexInParent() + (change.below ? 1 : 0);
        // The place is counted without the layer itself.
        if (l->parent == other->parent && l->indexInParent() < index)
            --index;
    }
    doc.moveLayer(uid, parent, index);
    return {};
}

QTransform gridToLocal(const Scene &scene, const Layer &layer, int frame, double grid)
{
    return QTransform::fromScale(scene.width / grid, scene.height / grid)
        * scene.cameraToOutput(frame).inverted() * layer.worldTransform(frame).inverted();
}

// ---- Finding objects -----------------------------------------------------------------

namespace {

    struct Target { // Objects in one drawing
        Uid layer = 0;
        QString drawing;
        int frame = 0; // Where it shows
        QSet<Uid> ids;
    };

    template <class F> void forEachArt(Drawing &d, F f)
    {
        for (ArtContent &a : d.art)
            f(a);
        for (auto &sub : d.subArt)
            f(sub.second);
    }

    QString readIds(const Document &doc, const QString &word, const Memory &memory, QVector<Uid> *out)
    {
        if (word == QLatin1String("last")) {
            *out = memory.last;
            return out->isEmpty() ? QStringLiteral("the last script made no objects") : QString();
        }
        if (memory.tags.contains(word)) {
            *out = memory.tags.value(word);
            return {};
        }
        for (const QString &part : word.split(QLatin1Char(','))) {
            bool ok = false, ok2 = true;
            const quint64 from = part.section(QLatin1Char('-'), 0, 0).toULongLong(&ok);
            const quint64 to = part.contains(QLatin1Char('-')) ? part.section(QLatin1Char('-'), 1).toULongLong(&ok2) : from;
            if (!ok || !ok2 || to < from || to - from > 20000)
                return QStringLiteral("no object or tag \"%1\". Use ids (8,12-15), a tag, or last. "
                                      "wp_get objs lists them")
                    .arg(word.left(40));
            for (quint64 id = from; id <= to; ++id)
                if (const Uid uid = ids::find(doc, QString::number(id)))
                    *out << uid;
        }
        return {};
    }

    // The drawings that hold the objects; the shown one first, as it nearly
    // always is that one.
    QVector<Target> locate(Document &doc, const QVector<Uid> &ids)
    {
        QSet<Uid> open(ids.cbegin(), ids.cend());
        QVector<Target> out;
        const auto look = [&](const Layer &l, const Drawing &d) {
            Target t { l.uid, d.name, std::max(0, int(l.exposure.indexOf(d.name))), {} };
            forEachArt(const_cast<Drawing &>(d), [&](const ArtContent &a) {
                for (const FillRegion &f : a.fills)
                    if (open.remove(f.uid))
                        t.ids << f.uid;
                for (const VectorStroke &s : a.strokes)
                    if (open.remove(s.uid))
                        t.ids << s.uid;
            });
            if (!t.ids.isEmpty())
                out << t;
        };
        const Layer *current = doc.currentLayer();
        const Drawing *shown = current && current->isDrawingLayer() ? doc.currentDrawing() : nullptr;
        if (shown)
            look(*current, *shown);
        for (const Layer *l : doc.scene().layersInOrder()) {
            if (open.isEmpty())
                break;
            for (const auto &[name, d] : l->drawings)
                if (!open.isEmpty() && &d != shown)
                    look(*l, d);
        }
        return out;
    }

    QRectF boundsOf(const Drawing &d, const QSet<Uid> &ids)
    {
        QRectF box;
        forEachArt(const_cast<Drawing &>(d), [&](const ArtContent &a) {
            for (const FillRegion &f : a.fills)
                if (ids.contains(f.uid))
                    box |= f.path.boundingRect();
            for (const VectorStroke &s : a.strokes)
                if (ids.contains(s.uid))
                    box |= s.bounds();
        });
        return box;
    }

    // Changes the places of the chosen among their neighbours.
    template <class T> void reorder(QVector<T> &list, const QSet<Uid> &ids, const QString &how)
    {
        const auto chosen = [&](const T &x) { return ids.contains(x.uid); };
        if (how == QLatin1String("top"))
            std::stable_partition(list.begin(), list.end(), [&](const T &x) { return !chosen(x); });
        else if (how == QLatin1String("bottom"))
            std::stable_partition(list.begin(), list.end(), chosen);
        else if (how == QLatin1String("up")) {
            for (qsizetype i = list.size() - 1; i-- > 0;)
                if (chosen(list[i]) && !chosen(list[i + 1]))
                    std::swap(list[i], list[i + 1]);
        } else {
            for (qsizetype i = 1; i < list.size(); ++i)
                if (chosen(list[i]) && !chosen(list[i - 1]))
                    std::swap(list[i], list[i - 1]);
        }
    }

} // namespace

// ---- Changing what is there ------------------------------------------------------------

int artLevel(const QString &name)
{
    static const QHash<QString, int> levels { { "under", 0 }, { "underlay", 0 }, { "0", 0 }, { "colour", 1 },
        { "color", 1 }, { "1", 1 }, { "line", 2 }, { "2", 2 }, { "over", 3 }, { "overlay", 3 }, { "3", 3 } };
    return levels.value(name.toLower(), -1);
}

bool isObjectOperation(const QString &verb)
{
    static const QSet<QString> verbs { "rm", "move", "turn", "size", "paint", "width", "rep", "z", "cp",
        "lay", "lay-", "fx+", "fx", "fx-", "simplify", "restyle", "modify" };
    return verbs.contains(verb);
}

bool isScriptControl(const QString &verb)
{
    // The others ask the user, or have their own place in the undo history.
    static const QSet<QString> verbs { "key", "cam", "gen", "set", "mv", "xf", "dup", "del", "hold", "add",
        "scene", "note", "workspace" };
    return verbs.contains(verb);
}

namespace {

    Reply bad(const QString &why)
    {
        return { why, true };
    }

    // fx+ ID [key=value ...] | fx INDEX [on|off|key=value ...] [@frame] | fx- INDEX
    Reply editEffects(Document &doc, const QString &op, QStringList words)
    {
        const Layer *l = doc.currentLayer();
        if (!l || l == doc.rootLayer() || l->isEffectivelyLocked())
            return bad(QStringLiteral("choose an unlocked layer first: ly ID"));
        LayerEffect fx;
        int index = 0;
        if (op == QLatin1String("fx+")) {
            const QString id = words.isEmpty() ? QString() : words.takeFirst();
            const EffectInfo *info = effectInfo(id);
            bool ok = false;
            if (const int n = id.toInt(&ok); !info && ok)
                info = effectInfo(LayerEffect::Type(n));
            if (!info) {
                QStringList close;
                for (const EffectInfo &i : effectCatalog())
                    if (close.size() < 6 && !id.isEmpty() && i.matches(id))
                        close << i.id;
                return bad(QStringLiteral("no effect \"%1\"%2. wp_help fx lists them")
                               .arg(id.left(30), close.isEmpty() ? QString() : QStringLiteral(". Close: ") + close.join(QStringLiteral(", "))));
            }
            fx = LayerEffect::create(info->type);
            index = int(l->effects.size());
        } else {
            bool ok = false;
            index = words.isEmpty() ? -1 : words.takeFirst().toInt(&ok);
            if (!ok || index < 0 || index >= l->effects.size())
                return bad(QStringLiteral("%1 INDEX: this layer has effects 0..%2").arg(op).arg(l->effects.size() - 1));
            if (op == QLatin1String("fx-")) {
                doc.modifyLayer(l->uid, QObject::tr("MCP edit"), [index](Layer &x) { x.effects.removeAt(index); });
                return { QStringLiteral("ok") };
            }
            fx = l->effects[index];
        }
        int frame = -1;
        if (!words.isEmpty() && words.last().startsWith(QLatin1Char('@'))) {
            frame = words.takeLast().mid(1).toInt() - 1;
            if (frame < 0 || frame >= doc.scene().frameCount)
                return bad(QStringLiteral("@frame 1..%1").arg(doc.scene().frameCount));
        }
        for (const QString &w : std::as_const(words)) {
            const QString key = w.section(QLatin1Char('='), 0, 0), value = w.section(QLatin1Char('='), 1);
            if (w == QLatin1String("on") || w == QLatin1String("off")) {
                fx.enabled = w == QLatin1String("on");
                continue;
            }
            const auto v = effectValue(fx.type, key, value, doc);
            if (!v) {
                QStringList keys;
                for (const ParamSpec &s : LayerEffect::paramSpecs(fx.type))
                    keys << s.key;
                return bad(QStringLiteral("%1 cannot take \"%2\". Keys: %3. wp_help fx %4 shows their ranges")
                               .arg(LayerEffect::typeName(fx.type), w.left(40), keys.join(QLatin1Char(' ')))
                               .arg(int(fx.type)));
            }
            if (frame >= 0) {
                if (!fx.isAnimated(key))
                    fx.addKey(key, frame);
                fx.setParam(key, *v, frame);
            } else {
                fx.setParam(key, *v, doc.currentFrame());
            }
        }
        const bool fresh = op == QLatin1String("fx+");
        doc.modifyLayer(l->uid, QObject::tr("MCP edit"), [&](Layer &x) {
            if (fresh)
                x.effects.append(fx);
            else
                x.effects[index] = fx;
        });
        return { fresh ? QStringLiteral("ok fx %1").arg(index) : QStringLiteral("ok") };
    }

    Reply editLayer(Document &doc, const QString &op, QStringList words)
    {
        const QString id = words.isEmpty() ? QString() : words.takeFirst();
        const Uid uid = id == QLatin1String(".") ? doc.currentLayerUid() : ids::find(doc, id);
        const Layer *l = doc.layer(uid);
        if (!l || l == doc.rootLayer())
            return bad(QStringLiteral("no layer \"%1\". lay ID options, or lay . for the current one").arg(id.left(30)));
        if (op == QLatin1String("lay-")) {
            if (l->isEffectivelyLocked())
                return bad(QStringLiteral("layer %1 is locked").arg(ids::layer(doc, uid)));
            doc.removeLayer(uid);
            return { QStringLiteral("ok") };
        }
        LayerChange change;
        QString why;
        for (const QString &w : std::as_const(words))
            if (!layerOption(doc, w, &change, &why))
                return bad(why);
        if (words.isEmpty())
            return bad(QStringLiteral("lay ID op=60 blend=multiply clip in=ID above=ID ..."));
        if (!change.apply.isEmpty())
            doc.modifyLayer(uid, QObject::tr("MCP edit"), [&](Layer &x) {
                for (const auto &apply : change.apply)
                    apply(x);
            });
        why = moveLayer(doc, uid, change);
        return why.isEmpty() ? Reply { QStringLiteral("ok") } : bad(why);
    }

} // namespace

Reply editObjects(
    const AppContext &ctx, const QString &line, double grid, Memory &memory, QVector<Uid> *made)
{
    Document &doc = *ctx.doc;
    const QString op = line.section(QLatin1Char(' '), 0, 0);
    QStringList words = line.section(QLatin1Char(' '), 1).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (op.startsWith(QLatin1String("fx")))
        return editEffects(doc, op, words);
    if (op.startsWith(QLatin1String("lay")))
        return editLayer(doc, op, words);

    QVector<Uid> wanted;
    const QString whom = words.isEmpty() ? QString() : words.takeFirst();
    if (QString why = readIds(doc, whom, memory, &wanted); !why.isEmpty())
        return bad(why);
    QVector<Target> targets = locate(doc, wanted);
    qsizetype found = 0;
    for (Target &t : targets) {
        found += t.ids.size();
        const Layer *l = doc.layer(t.layer);
        if (l->isEffectivelyLocked())
            return bad(QStringLiteral("layer %1 is locked").arg(ids::layer(doc, t.layer)));
        // Any part of a balloon stands for all of it, except to paint one.
        if (op != QLatin1String("paint") && op != QLatin1String("width") && op != QLatin1String("rep")) {
            Drawing d = *l->findDrawing(t.drawing);
            forEachArt(d, [&](ArtContent &a) { t.ids = lettering::whole(a, t.ids); });
        }
    }
    // A range may have gaps, but a single number must be there.
    if (!found)
        return bad(QStringLiteral("no object %1. It may have been removed. wp_get objs lists what is there").arg(whom.left(40)));

    QVector<double> v;
    for (const QString &w : std::as_const(words)) {
        bool ok = false;
        const double n = w.toDouble(&ok);
        if (!ok || !std::isfinite(n) || std::abs(n) > 1e6)
            break;
        v << n;
    }
    const bool numeric = v.size() == words.size();
    const auto apply = [&](const std::function<void(ArtContent &, const Target &, const QTransform &)> &change) {
        for (const Target &t : targets) {
            const Layer *l = doc.layer(t.layer);
            Drawing d = *l->findDrawing(t.drawing);
            const QTransform local = gridToLocal(doc.scene(), *l, t.frame, grid);
            forEachArt(d, [&](ArtContent &a) { change(a, t, local); });
            doc.setDrawing(t.layer, d, QObject::tr("MCP edit"));
        }
        return Reply { QStringLiteral("ok %1").arg(found) };
    };
    const auto transform = [&](const std::function<QTransform(const QRectF &)> &how) {
        // Around the middle of all of them together.
        QRectF box;
        for (const Target &t : targets) {
            const Layer *l = doc.layer(t.layer);
            box |= gridToLocal(doc.scene(), *l, t.frame, grid)
                       .inverted()
                       .mapRect(boundsOf(*l->findDrawing(t.drawing), t.ids));
        }
        const QTransform inGrid = how(box);
        return apply([&](ArtContent &a, const Target &t, const QTransform &local) {
            const QTransform m = local.inverted() * inGrid * local;
            for (FillRegion &f : a.fills)
                if (t.ids.contains(f.uid))
                    typeset::transform(f, m); // Text stays editable
            for (VectorStroke &s : a.strokes)
                if (t.ids.contains(s.uid))
                    s = geom::transformedStroke(s, m);
        });
    };

    if (op == QLatin1String("rm"))
        return apply([](ArtContent &a, const Target &t, const QTransform &) {
            a.fills.removeIf([&](const FillRegion &f) { return t.ids.contains(f.uid); });
            a.strokes.removeIf([&](const VectorStroke &s) { return t.ids.contains(s.uid); });
        });
    if (op == QLatin1String("move")) {
        if (!numeric || v.size() != 2)
            return bad(QStringLiteral("move IDS dx dy"));
        return transform([&](const QRectF &) { return QTransform::fromTranslate(v[0], v[1]); });
    }
    if (op == QLatin1String("turn")) {
        if (!numeric || (v.size() != 1 && v.size() != 3))
            return bad(QStringLiteral("turn IDS degrees [cx cy]"));
        // The grid may be wider than high in pixels: turn as on the page.
        const double wide = double(doc.scene().width) / doc.scene().height;
        return transform([&](const QRectF &box) {
            const QPointF c = v.size() == 3 ? QPointF(v[1], v[2]) : box.center();
            return QTransform::fromTranslate(-c.x(), -c.y()) * QTransform::fromScale(wide, 1)
                * QTransform().rotate(v[0]) * QTransform::fromScale(1 / wide, 1)
                * QTransform::fromTranslate(c.x(), c.y());
        });
    }
    if (op == QLatin1String("size")) {
        if (!numeric || v.isEmpty() || v.size() > 4 || v[0] == 0 || (v.size() % 2 == 0 && v[1] == 0))
            return bad(QStringLiteral("size IDS percent, or percentX percentY, then optional cx cy"));
        const double sx = v[0] / 100, sy = v.size() % 2 == 0 ? v[1] / 100 : sx;
        return transform([&](const QRectF &box) {
            const QPointF c = v.size() >= 3 ? QPointF(v[v.size() - 2], v.last()) : box.center();
            return QTransform::fromTranslate(-c.x(), -c.y()) * QTransform::fromScale(sx, sy)
                * QTransform::fromTranslate(c.x(), c.y());
        });
    }
    // Of the lines among them, as the Vector Lines menu does.
    if (op == QLatin1String("simplify") || op == QLatin1String("restyle") || op == QLatin1String("modify")) {
        QHash<QString, QString> given;
        for (const QString &w : std::as_const(words))
            given.insert(w.section(QLatin1Char('='), 0, 0), w.section(QLatin1Char('='), 1));
        const BrushPreset *brush = nullptr;
        double width = 0, tolerance = 1;
        StrokeModifiers m;
        bool good = true;
        const auto value = [&](const char *key, double low, double high, double *out) {
            if (const auto it = given.constFind(QLatin1String(key)); it != given.cend()) {
                bool ok = false;
                const double n = it->toDouble(&ok);
                good = good && ok && n >= low && n <= high;
                *out = n;
                given.remove(QLatin1String(key));
            }
        };
        double draw = 0, boil = 0, every = 2, grain = 0, grainSize = 100, grainEvery = 2, thickness = 100, dash = 0, gap = 0;
        if (op == QLatin1String("simplify")) {
            if (!words.isEmpty()) {
                good = numeric && v.size() == 1 && v[0] >= 0.01 && v[0] <= 100;
                tolerance = v.value(0, 1);
            }
            given.clear();
        } else if (op == QLatin1String("restyle")) {
            if (const QString name = given.take(QStringLiteral("br")); !name.isEmpty()) {
                brush = findBrush(name);
                good = brush != nullptr;
            }
            value("width", 0.1, 2000, &width);
            good = good && (brush || width > 0);
        } else {
            value("draw", 0, 100000, &draw);
            value("boil", 0, 64, &boil);
            value("every", 1, 240, &every);
            value("grain", 0, 100, &grain);
            value("grainsize", 25, 800, &grainSize);
            value("grainevery", 1, 240, &grainEvery);
            value("thickness", 1, 2000, &thickness);
            value("dash", 0, 1000, &dash);
            value("gap", 0, 1000, &gap);
        }
        if (!good || !given.isEmpty())
            return bad(op == QLatin1String("simplify") ? QStringLiteral("simplify IDS [largest deviation in px, 0.01..100]")
                    : op == QLatin1String("restyle")  ? QStringLiteral("restyle IDS br=ID and/or width=px")
                                                      : QStringLiteral("modify IDS [draw=frames boil=px every=frames grain=0..100 grainsize=% "
                                                                       "grainevery= thickness=% dash=px gap=px]; none of them resets"));
        return apply([&](ArtContent &a, const Target &t, const QTransform &local) {
            const double units = std::sqrt(std::abs(local.determinant())
                * (grid / doc.scene().width) * (grid / doc.scene().height));
            for (VectorStroke &s : a.strokes) {
                if (!t.ids.contains(s.uid))
                    continue;
                if (op == QLatin1String("modify")) {
                    s.modifiers = { int(draw), boil * units, int(every), thickness * .01, dash * units, gap * units,
                        grain * .01, int(grainEvery), grainSize * .01 };
                } else if (op == QLatin1String("simplify")) {
                    auto points = s.points;
                    if (s.closed && !points.isEmpty())
                        points.append(points.first());
                    points = geom::simplifyPoints(points, tolerance * units);
                    if (s.closed && !points.isEmpty())
                        points.removeLast();
                    if (points.size() >= (s.closed ? 3 : 2) && points.size() < s.points.size())
                        s.points = std::move(points);
                } else {
                    if (brush) {
                        QVector<PenSample> samples;
                        samples.reserve(s.points.size());
                        for (const StrokePoint &p : std::as_const(s.points)) {
                            PenSample sample;
                            sample.pos = p.pos;
                            sample.pressure = p.pressure;
                            sample.tiltX = p.tiltX;
                            sample.tiltY = p.tiltY;
                            samples.append(sample);
                        }
                        BrushPreset preset = *brush;
                        preset.smoothing = 0;
                        VectorStroke styled = geom::buildBrushVectorStroke(preset, samples, s.color, units);
                        styled.uid = s.uid;
                        styled.closed = s.closed;
                        styled.smooth = s.smooth;
                        styled.modifiers = s.modifiers;
                        if (styled.isValid())
                            s = std::move(styled);
                    }
                    if (width > 0) {
                        s.minWidth *= float(width * units / std::max(1.e-6, double(s.width)));
                        s.width = float(width * units);
                    }
                }
            }
        });
    }
    if (op == QLatin1String("width")) {
        if (!numeric || v.size() != 1 || v[0] <= 0 || v[0] > 5000)
            return bad(QStringLiteral("width IDS pixels"));
        return apply([&](ArtContent &a, const Target &t, const QTransform &local) {
            // Stage pixels to drawing units.
            const double unit = std::sqrt(std::abs(local.determinant())
                * (grid / doc.scene().width) * (grid / doc.scene().height));
            for (VectorStroke &s : a.strokes)
                if (t.ids.contains(s.uid) && s.width > 0) {
                    const float ratio = s.minWidth / s.width;
                    s.width = float(v[0] * unit);
                    s.minWidth = s.width * ratio;
                }
        });
    }
    if (op == QLatin1String("paint")) {
        Ramp ramp;
        const QColor c = words.size() == 1 ? readColor(words[0]) : QColor();
        if (!c.isValid())
            if (QString why = readRamp(words, &ramp); !why.isEmpty())
                return bad(QStringLiteral("paint IDS #RRGGBB, or lin/rad as in fill"));
        const ColorId id = doc.scene().palettes.idFor(c.isValid() ? c : ramp.stops.first().second);
        return apply([&](ArtContent &a, const Target &t, const QTransform &local) {
            for (FillRegion &f : a.fills)
                if (t.ids.contains(f.uid)) {
                    f.color = id;
                    f.gradient = c.isValid() ? FillGradient()
                                             : FillGradient::across(f.path.boundingRect(), ramp.radial,
                                                   local.map(ramp.from), local.map(ramp.to), ramp.stops);
                }
            for (VectorStroke &s : a.strokes)
                if (t.ids.contains(s.uid))
                    s.color = id;
        });
    }
    if (op == QLatin1String("z")) {
        const QString how = words.value(0);
        if (words.size() != 1 || !QStringList { "top", "bottom", "up", "down" }.contains(how))
            return bad(QStringLiteral("z IDS top|bottom|up|down (fills lie under the lines of a layer)"));
        return apply([&](ArtContent &a, const Target &t, const QTransform &) {
            reorder(a.fills, t.ids, how);
            reorder(a.strokes, t.ids, how);
        });
    }
    if (op == QLatin1String("cp")) {
        if (!numeric || v.size() != 2)
            return bad(QStringLiteral("cp IDS dx dy"));
        QVector<Uid> copies;
        const Reply r = apply([&](ArtContent &a, const Target &t, const QTransform &local) {
            const QTransform m = local.inverted() * QTransform::fromTranslate(v[0], v[1]) * local;
            for (qsizetype i = 0, n = a.fills.size(); i < n; ++i)
                if (t.ids.contains(a.fills[i].uid)) {
                    FillRegion f = a.fills[i];
                    f.uid = newUid();
                    typeset::transform(f, m);
                    copies << f.uid;
                    a.fills << f;
                }
            lettering::adopt(a, QSet<Uid>(copies.cbegin(), copies.cend()));
            for (qsizetype i = 0, n = a.strokes.size(); i < n; ++i)
                if (t.ids.contains(a.strokes[i].uid)) {
                    VectorStroke s = geom::transformedStroke(a.strokes[i], m);
                    s.uid = newUid();
                    copies << s.uid;
                    a.strokes << s;
                }
        });
        *made << copies;
        return r;
    }
    // rep ID MARK: another shape or line in the place of this one.
    if (found != 1)
        return bad(QStringLiteral("rep changes one object, not %1").arg(found));
    QString why;
    const auto mark = Script::readOne(ctx, grid, words.join(QLatin1Char(' ')), &why);
    if (!mark)
        return bad(QStringLiteral("rep ID, then D, F, O, R, P, S or C with its numbers: %1").arg(why));
    const Target &t = targets.first();
    const Layer *l = doc.layer(t.layer);
    Drawing d = *l->findDrawing(t.drawing);
    const QTransform local = gridToLocal(doc.scene(), *l, t.frame, grid);
    bool fits = false;
    forEachArt(d, [&](ArtContent &a) {
        for (FillRegion &f : a.fills)
            if (t.ids.contains(f.uid) && mark->kind == Mark::Kind::Shape) {
                const Qt::FillRule rule = f.path.fillRule();
                f.path = local.map(mark->path());
                f.path.setFillRule(rule);
                fits = true;
            }
        for (VectorStroke &s : a.strokes)
            if (t.ids.contains(s.uid) && mark->kind != Mark::Kind::Shape) {
                Place place;
                place.toLocal = local;
                place.stageScale = 1;
                ArtContent own;
                Marker(place, [](const QColor &) { return ColorId(0); }, Qt::black).draw(own, *mark);
                if (!own.strokes.isEmpty()) {
                    s.points = own.strokes.first().points;
                    s.closed = false;
                    s.smooth = true;
                    fits = true;
                }
            }
    });
    if (!fits)
        return bad(mark->kind == Mark::Kind::Shape
                ? QStringLiteral("object %1 is a line: give P, S or C").arg(whom)
                : QStringLiteral("object %1 is a fill: give D, F, O or R").arg(whom));
    doc.setDrawing(t.layer, d, QObject::tr("MCP edit"));
    return { QStringLiteral("ok 1") };
}

// ---- Looking -----------------------------------------------------------------------------

namespace {

    QString boxText(const QRectF &r)
    {
        return QStringLiteral("%1 %2 %3 %4")
            .arg(std::lround(r.x()))
            .arg(std::lround(r.y()))
            .arg(std::lround(r.width()))
            .arg(std::lround(r.height()));
    }

    QString colourText(const QColor &c)
    {
        return c.alpha() == 255 ? c.name()
                                : c.name() + QStringLiteral("%1").arg(c.alpha(), 2, 16, QLatin1Char('0'));
    }

    QString fillPaint(const FillRegion &f, const PaletteList &palettes)
    {
        if (f.gradient.isNull())
            return colourText(palettes.colorOf(f.color));
        QStringList out { f.gradient.radial ? QStringLiteral("rad") : QStringLiteral("lin") };
        for (const auto &[at, c] : f.gradient.stops)
            out << QString::number(at, 'g', 3) << colourText(c);
        return out.join(QLatin1Char(' '));
    }

} // namespace

QString contents(const Drawing &drawing, const QTransform &toGrid)
{
    int lines = 0, fills = 0;
    QRectF box;
    qint64 painted = 0;
    forEachArt(const_cast<Drawing &>(drawing), [&](const ArtContent &a) {
        lines += int(a.strokes.size());
        fills += int(a.fills.size());
        box |= a.bounds();
        painted += qint64(a.bitmap.image.width()) * a.bitmap.image.height();
    });
    QStringList out;
    if (lines)
        out << QStringLiteral("%1 lines").arg(lines);
    if (fills)
        out << QStringLiteral("%1 fills").arg(fills);
    if (painted)
        out << QStringLiteral("pixels");
    if (out.isEmpty())
        return QStringLiteral("empty");
    return out.join(QLatin1Char(' ')) + QStringLiteral(" box ") + boxText(toGrid.mapRect(box));
}

Reply listObjects(Document &doc, const QStringList &words, double grid)
{
    Uid uid = doc.currentLayerUid();
    int offset = 0, frame = doc.currentFrame();
    for (const QString &w : words) {
        bool ok = false;
        if (w.startsWith(QLatin1Char('@')))
            offset = w.mid(1).toInt(&ok);
        else if (w.startsWith(QLatin1Char('F')) || w.startsWith(QLatin1String("f=")))
            frame = w.mid(w.startsWith(QLatin1Char('F')) ? 1 : 2).toInt(&ok) - 1;
        else
            ok = (uid = ids::find(doc, w)) != 0;
        if (!ok || offset < 0)
            return bad(QStringLiteral("objs [LAYER] [F frame] [@offset]"));
    }
    const Layer *l = doc.layer(uid);
    if (!l || !l->isDrawingLayer())
        return bad(QStringLiteral("not a layer to draw on. wp_get layers lists them"));
    const Drawing *d = l->drawingAt(frame);
    if (!d)
        return { QStringLiteral("%1 F%2 empty").arg(ids::layer(doc, uid)).arg(frame + 1) };
    const QTransform toGrid = gridToLocal(doc.scene(), *l, frame, grid).inverted();
    QStringList rows;
    forEachArt(const_cast<Drawing &>(*d), [&](const ArtContent &a) {
        // From the front to the back, as one looks at it.
        for (qsizetype i = a.strokes.size(); i-- > 0;) {
            const VectorStroke &s = a.strokes[i];
            rows << QStringLiteral("%1 line %2pt w%3 %4 %5")
                        .arg(ids::of(doc, s.uid))
                        .arg(s.points.size())
                        .arg(QString::number(s.width, 'g', 3), colourText(doc.scene().palettes.colorOf(s.color)),
                            boxText(toGrid.mapRect(s.bounds())));
        }
        for (qsizetype i = a.fills.size(); i-- > 0;) {
            const FillRegion &f = a.fills[i];
            if (const QString words = describeText(doc, a, f.uid, toGrid, true); !words.isEmpty()) {
                if (words != QLatin1String("-"))
                    rows << words;
                continue;
            }
            rows << QStringLiteral("%1 fill %2pt %3 %4")
                        .arg(ids::of(doc, f.uid))
                        .arg(f.path.elementCount())
                        .arg(fillPaint(f, doc.scene().palettes), boxText(toGrid.mapRect(f.path.boundingRect())));
        }
    });
    QStringList out { QStringLiteral("%1 F%2 %3").arg(ids::layer(doc, uid)).arg(frame + 1).arg(contents(*d, toGrid)) };
    qsizetype size = 0;
    for (qsizetype i = offset; i < rows.size(); ++i) {
        if (size > 1600) {
            out << QStringLiteral("more @%1 of %2").arg(i).arg(rows.size());
            break;
        }
        out << rows[i];
        size += rows[i].size();
    }
    return { out.join(QLatin1Char('\n')) };
}

Reply showObject(Document &doc, const QString &id, double grid)
{
    const Uid uid = ids::find(doc, id);
    const QVector<Target> at = uid ? locate(doc, { uid }) : QVector<Target>();
    if (at.isEmpty())
        return bad(QStringLiteral("no object \"%1\". wp_get objs lists them").arg(id.left(30)));
    const Target &t = at.first();
    const Layer *l = doc.layer(t.layer);
    const QTransform toGrid = gridToLocal(doc.scene(), *l, t.frame, grid).inverted();
    QString out;
    forEachArt(const_cast<Drawing &>(*l->findDrawing(t.drawing)), [&](const ArtContent &a) {
        const auto head = [&](const char *kind, const QString &paint) {
            return QStringLiteral("%1 %2 %3 F%4 %5\n").arg(ids::of(doc, uid), QLatin1String(kind), ids::layer(doc, t.layer)).arg(t.frame + 1).arg(paint);
        };
        for (const FillRegion &f : a.fills)
            if (f.uid == uid) {
                out = describeText(doc, a, uid, toGrid, false);
                if (out.isEmpty())
                    out = head("fill", fillPaint(f, doc.scene().palettes)) + QStringLiteral("D ")
                        + writePath(toGrid.map(f.path));
                else
                    out += QStringLiteral(" %1 F%2").arg(ids::layer(doc, t.layer)).arg(t.frame + 1);
            }
        for (const VectorStroke &s : a.strokes)
            if (s.uid == uid) {
                out = head("line", QStringLiteral("w%1 %2").arg(QString::number(s.width, 'g', 3), colourText(doc.scene().palettes.colorOf(s.color))))
                    + QStringLiteral("S");
                for (const StrokePoint &p : s.points) {
                    const QPointF g = toGrid.map(p.pos);
                    out += QStringLiteral(" %1 %2 %3")
                               .arg(QString::number(g.x(), 'f', 1), QString::number(g.y(), 'f', 1),
                                   QString::number(p.pressure * 9, 'f', 1));
                }
            }
    });
    out.replace(QStringLiteral(".0 "), QStringLiteral(" "));
    constexpr int kMost = 12000;
    if (out.size() > kMost)
        return { out.left(kMost) + QStringLiteral("\n... cut at %1 letters").arg(kMost) };
    return { out };
}

} // namespace wp::agent
