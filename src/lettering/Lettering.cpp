#include "lettering/Lettering.h"

#include "core/TextSource.h"

#include <QJsonArray>

#include <algorithm>
#include <map>

namespace wp::lettering {

namespace {

    const QString kFillPart = QStringLiteral("fill");
    const QString kLinePart = QStringLiteral("line");
    const QString kEdgePart = QStringLiteral("edge");
    const QString kLetterPart = QStringLiteral("letters");

    QString partOf(const FillRegion &f) { return f.textSource.value("part").toString(); }

    QString colourText(ColorId id) { return QString::number(id); }
    ColorId colourOf(const QJsonValue &v) { return v.toString().toULongLong(); }

    const FillRegion *letterFill(const ArtContent &art, const QString &id)
    {
        for (const FillRegion &f : art.fills)
            if (balloonId(f) == id && f.textSource.contains("desc"))
                return &f;
        return nullptr;
    }

    struct Member {
        Balloon balloon;
        QTransform placement;
        Made made;
    };

    // Replaces the parts of these balloons with new ones, where the first old
    // one was. The first member gives the shared outline.
    void build(ArtContent &art, QVector<Member> &members, const QStringList &ids)
    {
        std::map<QString, FillRegion> old;
        qsizetype at = -1;
        QVector<FillRegion> rest;
        for (const FillRegion &f : std::as_const(art.fills)) {
            const QString id = balloonId(f);
            if (!id.isEmpty() && ids.contains(id)) {
                if (at < 0)
                    at = rest.size();
                old.emplace(id + QLatin1Char('/') + partOf(f), f);
            } else {
                rest << f;
            }
        }
        if (at < 0)
            at = rest.size();

        QVector<FillRegion> block;
        const auto add = [&](const Member &m, const QString &part, const QPainterPath &path, ColorId colour) {
            FillRegion f;
            const auto was = old.find(m.balloon.id + QLatin1Char('/') + part);
            if (was != old.end()) {
                f.uid = was->second.uid;
                f.gradient = was->second.gradient;
            } else {
                f.uid = newUid();
            }
            f.color = colour;
            f.path = m.placement.map(path);
            f.textSource = QJsonObject { { "balloon", m.balloon.id }, { "part", part } };
            typeset::setPlacement(f.textSource, m.placement);
            block << f;
        };
        if (!members.isEmpty()) {
            Member &first = members.first();
            QPainterPath body = first.made.body;
            if (members.size() > 1) {
                bool ok = false;
                const QTransform back = first.placement.inverted(&ok);
                for (qsizetype i = 1; ok && i < members.size(); ++i)
                    body = body.united((members[i].placement * back).map(members[i].made.body));
                body.setFillRule(Qt::WindingFill);
                first.made.line = outlineOf(body, first.balloon.shape, first.balloon.lineWidth);
            }
            if (!body.isEmpty() && first.balloon.fill)
                add(first, kFillPart, body, first.balloon.fill);
            if (!first.made.line.isEmpty() && first.balloon.line)
                add(first, kLinePart, first.made.line, first.balloon.line);
        }
        for (const Member &m : std::as_const(members)) {
            if (!m.made.edge.isEmpty() && m.balloon.edgeInk)
                add(m, kEdgePart, m.made.edge, m.balloon.edgeInk);
            add(m, kLetterPart, m.made.letters, m.balloon.ink);
            QJsonObject &source = block.last().textSource;
            source["desc"] = toJson(m.balloon);
            source["text"] = m.balloon.text;
            writeStyle(m.balloon.style, source);
        }
        for (qsizetype i = 0; i < block.size(); ++i)
            rest.insert(at + i, block[i]);
        art.fills = rest;
    }

    // The members of the group of `balloon`, in the order they stand in.
    QVector<Member> group(const ArtContent &art, const Balloon &balloon, const QTransform &placement)
    {
        QVector<Member> out;
        bool seen = false;
        for (const QString &id : balloons(art)) {
            if (id == balloon.id) {
                out << Member { balloon, placement, {} };
                seen = true;
                continue;
            }
            QTransform at;
            const auto other = balloonOf(art, id, &at);
            if (other && !balloon.link.isEmpty() && other->link == balloon.link)
                out << Member { *other, at, {} };
        }
        if (!seen)
            out << Member { balloon, placement, {} };
        return out;
    }

    QStringList idsOf(const QVector<Member> &members)
    {
        QStringList out;
        for (const Member &m : members)
            out << m.balloon.id;
        return out;
    }

    void rebuild(ArtContent &art, const QString &id)
    {
        QTransform at;
        if (const auto b = balloonOf(art, id, &at))
            put(art, *b, at);
    }

} // namespace

QString newId() { return QString::number(newUid(), 36); }

QString balloonId(const FillRegion &fill) { return fill.textSource.value("balloon").toString(); }

QStringList balloons(const ArtContent &art)
{
    QStringList out;
    for (const FillRegion &f : art.fills)
        if (f.textSource.contains("desc") && !balloonId(f).isEmpty() && !out.contains(balloonId(f)))
            out << balloonId(f);
    return out;
}

QJsonObject toJson(const Balloon &b)
{
    QJsonArray tails;
    for (const Tail &t : b.tails)
        tails << QJsonArray { t.tip.x(), t.tip.y(), t.bend, t.width };
    QJsonObject font;
    writeStyle(b.style, font);
    QJsonObject o { { "id", b.id }, { "shape", shapeId(b.shape) }, { "w", b.size.width() },
        { "h", b.size.height() }, { "pad", b.padding }, { "lw", b.lineWidth }, { "fill", colourText(b.fill) },
        { "line", colourText(b.line) }, { "ink", colourText(b.ink) }, { "edgeInk", colourText(b.edgeInk) },
        { "fit", b.fit == Fit::Off ? "off" : b.fit == Fit::Text ? "text" : "balloon" },
        { "min", b.smallest }, { "tails", tails }, { "text", b.text }, { "font", font } };
    if (!b.link.isEmpty())
        o["link"] = b.link;
    return o;
}

Balloon balloonFromJson(const QJsonObject &o)
{
    const auto number = [&o](const char *key, double other, double lo, double hi) {
        return std::clamp(o.value(QLatin1String(key)).toDouble(other), lo, hi);
    };
    Balloon b;
    b.id = o.value("id").toString();
    b.link = o.value("link").toString();
    b.shape = shapeFromId(o.value("shape").toString());
    b.size = { number("w", 240, 4, 1e5), number("h", 160, 4, 1e5) };
    b.padding = number("pad", 12, 0, 2000);
    b.lineWidth = number("lw", 3, 0, 500);
    b.fill = colourOf(o.value("fill"));
    b.line = colourOf(o.value("line"));
    b.ink = colourOf(o.value("ink"));
    b.edgeInk = colourOf(o.value("edgeInk"));
    const QString fit = o.value("fit").toString();
    b.fit = fit == QLatin1String("off") ? Fit::Off : fit == QLatin1String("text") ? Fit::Text : Fit::Balloon;
    b.smallest = number("min", 12, 4, 2000);
    const auto tails = o.value("tails").toArray();
    for (const auto &v : tails) {
        const auto a = v.toArray();
        if (a.size() == 4 && b.tails.size() < 16)
            b.tails << Tail { { std::clamp(a[0].toDouble(), -1e5, 1e5), std::clamp(a[1].toDouble(), -1e5, 1e5) },
                std::clamp(a[2].toDouble(), -1e5, 1e5), std::clamp(a[3].toDouble(), 1.0, 1e4) };
    }
    b.text = o.value("text").toString().left(4000);
    b.style = readStyle(o.value("font").toObject());
    return b;
}

std::optional<Balloon> balloonOf(const ArtContent &art, const QString &id, QTransform *placement)
{
    const FillRegion *f = letterFill(art, id);
    if (!f)
        return std::nullopt;
    Balloon b = balloonFromJson(f->textSource.value("desc").toObject());
    b.id = id;
    // Colours may have been painted over since; the parts know better.
    for (const FillRegion &part : art.fills) {
        if (balloonId(part) != id)
            continue;
        const QString kind = partOf(part);
        (kind == kFillPart ? b.fill : kind == kLinePart ? b.line : kind == kEdgePart ? b.edgeInk : b.ink)
            = part.color;
    }
    if (placement)
        *placement = typeset::placement(f->textSource);
    return b;
}

Uid lettersOf(const ArtContent &art, const QString &id)
{
    const FillRegion *f = letterFill(art, id);
    return f ? f->uid : 0;
}

Made put(ArtContent &art, const Balloon &balloon, const QTransform &placement)
{
    QVector<Member> members = group(art, balloon, placement);
    Made out;
    for (Member &m : members) {
        m.made = make(m.balloon);
        if (m.balloon.id == balloon.id)
            out = m.made;
    }
    // A changed colour of the shared outline is taken over from `balloon`.
    for (Member &m : members) {
        m.balloon.fill = balloon.fill;
        m.balloon.line = balloon.line;
        m.balloon.lineWidth = balloon.lineWidth;
    }
    // balloonOf() reads colours from parts, which a changed description overrules.
    build(art, members, idsOf(members));
    return out;
}

void remove(ArtContent &art, const QString &id)
{
    const auto gone = balloonOf(art, id);
    const QString group = gone ? gone->link : QString();
    // The others of the group keep the outline's colours.
    QStringList others;
    if (!group.isEmpty())
        for (const QString &other : balloons(art))
            if (other != id)
                if (const auto b = balloonOf(art, other); b && b->link == group)
                    others << other;
    QVector<Balloon> kept;
    QVector<QTransform> places;
    for (const QString &other : std::as_const(others)) {
        QTransform at;
        Balloon b = *balloonOf(art, other, &at);
        b.fill = gone->fill;
        b.line = gone->line;
        if (others.size() == 1)
            b.link.clear();
        kept << b;
        places << at;
    }
    art.fills.removeIf([&](const FillRegion &f) { return balloonId(f) == id; });
    if (!kept.isEmpty())
        put(art, kept.first(), places.first());
}

QString duplicate(ArtContent &art, const QString &id, const QTransform &by)
{
    QTransform at;
    auto b = balloonOf(art, id, &at);
    if (!b)
        return {};
    b->id = newId();
    b->link.clear();
    put(art, *b, at * by);
    return b->id;
}

bool link(ArtContent &art, const QString &a, const QString &b)
{
    QTransform atA, atB;
    auto first = balloonOf(art, a, &atA);
    auto second = balloonOf(art, b, &atB);
    if (!first || !second || a == b)
        return false;
    const QString group = !first->link.isEmpty() ? first->link : newId();
    const QString old = second->link;
    QStringList joining { b };
    if (!old.isEmpty())
        for (const QString &other : balloons(art))
            if (const auto o = balloonOf(art, other); o && o->link == old && other != b)
                joining << other;
    // Names first, then one build for all.
    first->link = group;
    QVector<Member> members { { *first, atA, {} } };
    for (const QString &id : balloons(art)) {
        if (id == a)
            continue;
        QTransform at;
        auto other = balloonOf(art, id, &at);
        if (other && (joining.contains(id) || other->link == group)) {
            other->link = group;
            other->fill = first->fill;
            other->line = first->line;
            other->lineWidth = first->lineWidth;
            members << Member { *other, at, {} };
        }
    }
    for (Member &m : members)
        m.made = make(m.balloon);
    build(art, members, idsOf(members));
    return true;
}

void unlink(ArtContent &art, const QString &id)
{
    const auto b = balloonOf(art, id);
    if (!b || b->link.isEmpty())
        return;
    QVector<Member> members;
    for (const QString &other : balloons(art)) {
        QTransform at;
        auto o = balloonOf(art, other, &at);
        if (o && o->link == b->link) {
            o->fill = b->fill ? b->fill : o->fill;
            o->line = b->line ? b->line : o->line;
            members << Member { *o, at, {} };
        }
    }
    // Colours of the outline are only on the first one's parts.
    for (const Member &m : std::as_const(members))
        for (Member &n : members) {
            if (!n.balloon.fill)
                n.balloon.fill = m.balloon.fill;
            if (!n.balloon.line)
                n.balloon.line = m.balloon.line;
        }
    QVector<Member> stay;
    for (Member &m : members) {
        if (m.balloon.id == id)
            m.balloon.link.clear();
        else
            stay << m;
    }
    if (stay.size() == 1)
        stay.first().balloon.link.clear();
    const auto one = std::find_if(members.begin(), members.end(), [&](const Member &m) { return m.balloon.id == id; });
    QVector<Member> alone { *one };
    alone.first().made = make(alone.first().balloon);
    for (Member &m : stay)
        m.made = make(m.balloon);
    build(art, stay, idsOf(stay));
    build(art, alone, { id });
}

QString overlapping(const ArtContent &art, const QString &id)
{
    QTransform at;
    const auto b = balloonOf(art, id, &at);
    if (!b || b->shape == Shape::None)
        return {};
    QSizeF size;
    double text = 0;
    fitted(*b, &size, &text);
    const QPainterPath mine = at.map(bodyPath(b->shape, size, {}));
    const QStringList all = balloons(art);
    for (qsizetype i = all.size(); i-- > 0;) {
        QTransform place;
        const auto other = balloonOf(art, all[i], &place);
        if (all[i] == id || !other || other->shape == Shape::None
            || (!b->link.isEmpty() && other->link == b->link))
            continue;
        fitted(*other, &size, &text);
        if (mine.intersects(place.map(bodyPath(other->shape, size, {}))))
            return all[i];
    }
    return {};
}

QRectF bounds(const ArtContent &art, const QString &id)
{
    QTransform at;
    const auto b = balloonOf(art, id, &at);
    if (!b)
        return {};
    QSizeF size;
    double text = 0;
    fitted(*b, &size, &text);
    if (b->shape == Shape::None)
        return at.mapRect(QRectF(-size.width() / 2, -size.height() / 2, size.width(), size.height()));
    return at.mapRect(bodyPath(b->shape, size, b->tails).boundingRect());
}

QString hit(const ArtContent &art, const QPointF &point)
{
    const QStringList all = balloons(art);
    for (qsizetype i = all.size(); i-- > 0;) {
        QTransform at;
        const auto b = balloonOf(art, all[i], &at);
        bool ok = false;
        const QPointF local = at.inverted(&ok).map(point);
        if (!b || !ok)
            continue;
        QSizeF size;
        double text = 0;
        fitted(*b, &size, &text);
        const QRectF box(-size.width() / 2, -size.height() / 2, size.width(), size.height());
        if (b->shape == Shape::None ? box.contains(local) : bodyPath(b->shape, size, b->tails).contains(local))
            return all[i];
    }
    return {};
}

QSet<Uid> whole(const ArtContent &art, const QSet<Uid> &uids)
{
    QSet<QString> ids;
    for (const FillRegion &f : art.fills)
        if (uids.contains(f.uid) && !balloonId(f).isEmpty())
            ids.insert(balloonId(f));
    QSet<Uid> out = uids;
    if (ids.isEmpty())
        return out;
    // Linked balloons share an outline, so they go together.
    QSet<QString> groups;
    for (const QString &id : std::as_const(ids))
        if (const auto b = balloonOf(art, id); b && !b->link.isEmpty())
            groups.insert(b->link);
    for (const QString &id : balloons(art))
        if (const auto b = balloonOf(art, id); b && groups.contains(b->link))
            ids.insert(id);
    for (const FillRegion &f : art.fills)
        if (ids.contains(balloonId(f)))
            out.insert(f.uid);
    return out;
}

void adopt(ArtContent &art, const QSet<Uid> &added)
{
    QSet<QString> there;
    for (const FillRegion &f : std::as_const(art.fills))
        if (!added.contains(f.uid) && !balloonId(f).isEmpty())
            there.insert(balloonId(f));
    if (there.isEmpty())
        return;
    std::map<QString, QString> ids, links;
    const auto renamed = [](std::map<QString, QString> &names, const QString &old) {
        QString &name = names[old];
        if (name.isEmpty())
            name = newId();
        return name;
    };
    for (FillRegion &f : art.fills) {
        const QString id = balloonId(f);
        if (!added.contains(f.uid) || !there.contains(id))
            continue;
        f.textSource["balloon"] = renamed(ids, id);
        if (f.textSource.contains("desc")) {
            QJsonObject desc = f.textSource.value("desc").toObject();
            desc["id"] = ids[id];
            if (const QString link = desc.value("link").toString(); !link.isEmpty())
                desc["link"] = renamed(links, link);
            f.textSource["desc"] = desc;
        }
    }
}

QVector<Words> words(const ArtContent &art)
{
    QVector<Words> out;
    for (const FillRegion &f : art.fills) {
        if (f.textSource.isEmpty())
            continue;
        if (!balloonId(f).isEmpty()) {
            if (f.textSource.contains("desc"))
                out << Words { balloonId(f), f.uid, true, f.textSource.value("text").toString(),
                    bounds(art, balloonId(f)) };
            continue;
        }
        if (!f.textSource.contains("text"))
            continue;
        out << Words { QLatin1Char('t') + QString::number(f.uid, 36), f.uid, false,
            f.textSource.value("text").toString(), f.path.boundingRect() };
    }
    return out;
}

QTransform anchored(const QJsonObject &source, const TextStyle &style, const Typeset &now)
{
    QTransform placement = typeset::placement(source);
    if (style.align == 0 || style.vertical || style.ruby || !style.curve.isEmpty() || !style.shape.isEmpty()
        || source.value("width").toDouble() > 0)
        return placement;
    const double before = setType(source.value("text").toString(), readStyle(source)).letters.boundingRect().right();
    const double after = now.letters.boundingRect().right();
    return QTransform::fromTranslate((before - after) * style.align / 2, 0) * placement;
}

bool setWords(ArtContent &art, const QString &id, const QString &text, Made *made)
{
    QTransform at;
    if (auto b = balloonOf(art, id, &at)) {
        b->text = text;
        const Made m = put(art, *b, at);
        if (made)
            *made = m;
        return true;
    }
    for (FillRegion &f : art.fills) {
        if (!balloonId(f).isEmpty() || !f.textSource.contains("text")
            || QLatin1Char('t') + QString::number(f.uid, 36) != id)
            continue;
        const TextStyle style = readStyle(f.textSource);
        const Typeset set = setType(text, style, nullptr, f.textSource.value("width").toDouble());
        const QTransform placement = anchored(f.textSource, style, set);
        f.path = placement.map(set.letters);
        typeset::setPlacement(f.textSource, placement);
        f.textSource["text"] = text;
        if (made) {
            made->letters = set.letters;
            made->missing = set.missing;
            made->overflow = set.overflow;
        }
        return true;
    }
    return false;
}

} // namespace wp::lettering
