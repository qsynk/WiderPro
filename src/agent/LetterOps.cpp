#include "agent/LetterOps.h"

#include "agent/Ids.h"
#include "agent/Objects.h"
#include "agent/PathText.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "core/TextSource.h"
#include "lettering/Lettering.h"
#include "lettering/Styles.h"
#include "lettering/TextList.h"

#include <QCoreApplication>
#include <QFontDatabase>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace wp::agent {

namespace {

    struct Word {
        QString text;
        bool quoted = false; // The words themselves, not an option
    };

    // Splits at spaces; "..." keeps them, with \n, \" and \\ inside.
    bool split(const QString &line, QVector<Word> *out)
    {
        Word word;
        bool open = false, started = false;
        for (qsizetype i = 0; i < line.size(); ++i) {
            const QChar c = line[i];
            if (open) {
                if (c == QLatin1Char('\\') && i + 1 < line.size()) {
                    const QChar next = line[++i];
                    word.text += next == QLatin1Char('n') ? QChar(QLatin1Char('\n')) : next;
                } else if (c == QLatin1Char('"')) {
                    open = false;
                } else {
                    word.text += c;
                }
            } else if (c == QLatin1Char('"')) {
                open = true;
                word.quoted = word.quoted || !started;
                started = true;
            } else if (c.isSpace()) {
                if (started)
                    *out << word;
                word = {};
                started = false;
            } else {
                word.text += c;
                started = true;
            }
        }
        if (started)
            *out << word;
        return !open;
    }

    QString quoted(QString text)
    {
        text.replace(QLatin1String("\\"), QLatin1String("\\\\"));
        text.replace(QLatin1String("\""), QLatin1String("\\\""));
        text.replace(QLatin1String("\n"), QLatin1String("\\n"));
        return QLatin1Char('"') + text + QLatin1Char('"');
    }

    QString glyphNames(const QString &missing)
    {
        QStringList out;
        const auto codes = missing.toUcs4();
        for (qsizetype i = 0; i < codes.size() && i < 8; ++i) {
            const char32_t c = char32_t(codes[i]);
            out << QStringLiteral("%1 U+%2").arg(QString::fromUcs4(&c, 1),
                QString::number(uint(c), 16).toUpper().rightJustified(4, QLatin1Char('0')));
        }
        return out.join(QStringLiteral(", "));
    }

    const QString kTxt = QStringLiteral(
        "txt X Y SIZE \"TEXT\" [font=\"NAME\" bold italic align=left|centre|right width=px out=#c,px vertical col=#c features=smcp,liga=0 "
        "along=\"M.. path\" inside=\"M.. closed path\"]");
    const QString kBal = QStringLiteral(
        "bal X1 Y1 X2 Y2 \"TEXT\" [shape=oval|round|box|cloud|burst|wavy|whisper|none tail=X,Y|none size=px "
        "font=\"NAME\" fit=balloon|text|off style=NAME bold italic align= out=#c,px col=#c fill=#c|none line=#c|none lw=px]");

    // Options that txt and bal have alike. Returns what is wrong.
    struct Options {
        lettering::TextStyle style;
        QColor ink, edge;
    };
    QString textOption(const QString &key, const QString &value, Options *o)
    {
        if (key == QLatin1String("font")) {
            if (!QFontDatabase::families().contains(value, Qt::CaseInsensitive))
                return QStringLiteral("no font \"%1\" on this computer").arg(value.left(40));
            o->style.family = value;
        } else if (key == QLatin1String("bold")) {
            o->style.bold = true;
        } else if (key == QLatin1String("italic")) {
            o->style.italic = true;
        } else if (key == QLatin1String("upper")) {
            o->style.upper = true;
        } else if (key == QLatin1String("vertical")) {
            o->style.vertical = true;
        } else if (key == QLatin1String("features")) {
            static const QRegularExpression tags(QStringLiteral("^[a-z0-9]{4}(=\\d{1,3})?(,[a-z0-9]{4}(=\\d{1,3})?){0,15}$"));
            if (!tags.match(value).hasMatch())
                return QStringLiteral("features=smcp,liga=0,ss01");
            o->style.features = QString(value).replace(QLatin1Char(','), QLatin1Char(' '));
        } else if (key == QLatin1String("align")) {
            const int at = int(QStringList { "left", "centre", "right" }.indexOf(
                value == QLatin1String("center") ? QStringLiteral("centre") : value));
            if (at < 0)
                return QStringLiteral("align=left|centre|right");
            o->style.align = at;
        } else if (key == QLatin1String("out")) {
            bool ok = false;
            o->edge = readColor(value.section(QLatin1Char(','), 0, 0));
            o->style.edge = value.section(QLatin1Char(','), 1).toDouble(&ok);
            if (!o->edge.isValid() || !ok || o->style.edge <= 0 || o->style.edge > 200)
                return QStringLiteral("out=#RRGGBB,px");
        } else if (key == QLatin1String("col")) {
            o->ink = readColor(value);
            if (!o->ink.isValid())
                return QStringLiteral("col=#RRGGBB");
        } else {
            return QStringLiteral("?");
        }
        return {};
    }

    bool number(const QString &text, double *out)
    {
        bool ok = false;
        *out = text.toDouble(&ok);
        return ok && std::isfinite(*out) && std::abs(*out) < 1e7;
    }

    // Where the marks of a script would go: the current layer and frame.
    struct Target {
        Layer *layer = nullptr;
        QString drawing;
        QTransform toLocal; // Grid to drawing
        double unit = 1; // Drawing units in a page pixel
    };
    QString target(Document &doc, double grid, const QString &verb, Target *out)
    {
        Layer *l = doc.currentLayer();
        if (!l || !l->isDrawingLayer() || l->artMode[int(ArtLayer::Line)] != ArtMode::Vector)
            return QStringLiteral("%1 needs a vec layer: ly+ Words vec first").arg(verb);
        if (l->isEffectivelyLocked())
            return QStringLiteral("layer %1 is locked").arg(ids::layer(doc, l->uid));
        const Scene &scene = doc.scene();
        bool ok = false;
        const QTransform back = l->worldTransform(doc.currentFrame()).inverted(&ok);
        if (!ok)
            return QStringLiteral("layer %1 is scaled to nothing").arg(ids::layer(doc, l->uid));
        out->layer = l;
        out->toLocal = gridToLocal(scene, *l, doc.currentFrame(), grid);
        out->unit = std::sqrt(std::abs(back.determinant()));
        out->drawing = l->drawingNameAt(doc.currentFrame());
        if (out->drawing.isEmpty())
            out->drawing = doc.createDrawing(l->uid, doc.currentFrame());
        return out->drawing.isEmpty() ? QStringLiteral("no drawing can be made on that frame") : QString();
    }

    Reply bad(const QString &why) { return { why, true }; }

} // namespace

bool isLetterOperation(const QString &verb)
{
    return verb == QLatin1String("txt") || verb == QLatin1String("bal") || verb == QLatin1String("say");
}

Reply letterOperation(const AppContext &ctx, const QString &line, double grid, const QColor &ink,
    QVector<Uid> *made)
{
    Document &doc = *ctx.doc;
    QVector<Word> words;
    if (!split(line, &words) || words.isEmpty())
        return bad(QStringLiteral("a quote is not closed"));
    const QString op = words.takeFirst().text;

    if (op == QLatin1String("say")) {
        if (words.size() != 2 || !words[1].quoted)
            return bad(QStringLiteral("say ID \"NEW TEXT\""));
        const Uid uid = ids::find(doc, words[0].text);
        const auto all = lettering::lines(doc, true);
        const auto found = std::find_if(all.begin(), all.end(), [&](const lettering::Line &l) {
            if (l.fill == uid)
                return true;
            // Any part of a balloon will do.
            const Layer *layer = l.page == doc.currentPage() ? doc.layer(l.layer) : nullptr;
            const Drawing *d = layer ? layer->findDrawing(l.drawing) : nullptr;
            if (!d)
                return false;
            const ArtContent &art = d->art[size_t(l.art)];
            return std::any_of(art.fills.begin(), art.fills.end(),
                [&](const FillRegion &f) { return f.uid == uid && lettering::balloonId(f) == l.item; });
        });
        if (!uid || found == all.end())
            return bad(QStringLiteral("no text %1. wp_get texts lists them").arg(words[0].text.left(20)));
        const auto done = lettering::apply(
            doc, { { found->pageName, found->key(), words[1].text } }, QObject::tr("MCP edit"));
        if (done.unknown)
            return bad(QStringLiteral("text %1 is on a locked layer").arg(words[0].text));
        if (!done.missing.isEmpty())
            return bad(QStringLiteral("the font has no glyphs for %1").arg(glyphNames(done.missing)));
        return { QStringLiteral("ok") };
    }

    const bool balloon = op == QLatin1String("bal");
    const QString &use = balloon ? kBal : kTxt;
    const int numbers = balloon ? 4 : 3;
    double v[4] {};
    if (words.size() < numbers + 1 || !words[numbers].quoted)
        return bad(use);
    for (int i = 0; i < numbers; ++i)
        if (!number(words[i].text, &v[i]))
            return bad(use);
    const QString text = words[numbers].text;
    if (text.size() > 4000 || text.trimmed().isEmpty())
        return bad(QStringLiteral("text of 1 to 4000 letters"));
    const QVector<Word> options = words.mid(numbers + 1);

    lettering::Balloon b = lettering::plainLook();
    if (balloon)
        for (const Word &w : options)
            if (w.text.startsWith(QLatin1String("style="))) {
                const QString name = w.text.mid(6);
                const auto all = lettering::styles();
                const auto found = std::find_if(all.begin(), all.end(), [&](const lettering::NamedStyle &s) {
                    return !s.id.compare(name, Qt::CaseInsensitive) || !s.name.compare(name, Qt::CaseInsensitive);
                });
                if (found == all.end()) {
                    QStringList names;
                    for (const auto &s : all)
                        names << s.id;
                    return bad(QStringLiteral("styles: %1").arg(names.join(QStringLiteral(", "))));
                }
                b = found->look;
            }
    Options o;
    o.style = b.style;
    if (!balloon) {
        o.style = {};
        o.style.align = 0;
        o.style.size = v[2];
    }
    o.ink = ink;
    QStringList tails;
    double width = 0;
    QString along, inside;
    for (const Word &w : options) {
        const QString key = w.text.section(QLatin1Char('='), 0, 0);
        const QString value = w.text.section(QLatin1Char('='), 1);
        double n = 0;
        if (balloon && key == QLatin1String("style")) {
            continue;
        } else if (balloon && key == QLatin1String("shape")) {
            bool ok = false;
            b.shape = lettering::shapeFromId(value, &ok);
            if (!ok)
                return bad(QStringLiteral("shape=oval|round|box|cloud|burst|wavy|whisper|none"));
        } else if (balloon && key == QLatin1String("tail")) {
            tails << value;
        } else if (balloon && key == QLatin1String("size")) {
            if (!number(value, &n) || n < 4 || n > 2000)
                return bad(QStringLiteral("size=4..2000 page pixels"));
            o.style.size = n;
        } else if (balloon && key == QLatin1String("fit")) {
            const int at = int(QStringList { "off", "balloon", "text" }.indexOf(value));
            if (at < 0)
                return bad(QStringLiteral("fit=balloon|text|off"));
            b.fit = lettering::Fit(at);
        } else if (balloon && (key == QLatin1String("fill") || key == QLatin1String("line"))) {
            const QColor c = readColor(value);
            if (!c.isValid() && value != QLatin1String("none"))
                return bad(QStringLiteral("%1=#RRGGBB or none").arg(key));
            (key == QLatin1String("fill") ? b.fill : b.line) = c.isValid() ? doc.scene().palettes.idFor(c) : 0;
        } else if (balloon && key == QLatin1String("lw")) {
            if (!number(value, &n) || n < 0 || n > 500)
                return bad(QStringLiteral("lw=0..500 page pixels"));
            b.lineWidth = n;
        } else if (!balloon && (key == QLatin1String("along") || key == QLatin1String("inside"))) {
            (key == QLatin1String("along") ? along : inside) = value;
        } else if (!balloon && key == QLatin1String("width")) {
            if (!number(value, &width) || width < 1)
                return bad(QStringLiteral("width=page pixels"));
        } else if (const QString why = textOption(key, value, &o); !why.isEmpty()) {
            return bad(why == QLatin1String("?") ? QStringLiteral("unknown option \"%1\". %2").arg(w.text.left(30), use)
                                                 : why);
        }
    }
    if (!balloon && (v[2] < 4 || v[2] > 2000))
        return bad(QStringLiteral("SIZE is 4..2000 page pixels"));
    b.style = o.style;
    b.text = text;
    b.id = lettering::newId();
    if (const QString missing = lettering::missingGlyphs(text, b.style); !missing.isEmpty())
        return bad(QStringLiteral("the font has no glyphs for %1").arg(glyphNames(missing)));

    Target at;
    if (const QString why = target(doc, grid, op, &at); !why.isEmpty())
        return bad(why);
    const Uid layer = at.layer->uid;
    Drawing d = *at.layer->findDrawing(at.drawing);
    ArtContent &art = d.layer(ArtLayer::Line);
    const PaletteList &palettes = doc.scene().palettes;
    if (o.ink.isValid())
        b.ink = palettes.idFor(o.ink);
    else if (!balloon)
        b.ink = doc.currentColor();
    if (o.edge.isValid())
        b.edgeInk = palettes.idFor(o.edge);
    Uid letters = 0;
    QString note;
    // Places are grid units, sizes page pixels: both become drawing units.
    b.style.size *= at.unit;
    b.style.edge *= at.unit;
    // Lines to follow, in grid units like every place.
    for (const auto &[data, into] : { std::pair(&along, &b.style.curve), std::pair(&inside, &b.style.shape) }) {
        if (data->isEmpty())
            continue;
        QPainterPath path;
        QString why;
        if (!readPath(*data, &path, &why) || path.isEmpty())
            return bad(QStringLiteral("along/inside: ") + why);
        if (b.style.edge > 0 || b.style.vertical)
            return bad(QStringLiteral("along/inside go without out= and vertical"));
        *into = writePath(at.toLocal.map(path).translated(-at.toLocal.map(QPointF(v[0], v[1]))), 1);
    }
    if (balloon) {
        b.padding *= at.unit;
        b.lineWidth *= at.unit;
        b.smallest *= at.unit;
        const QRectF box = at.toLocal.mapRect(QRectF(QPointF(v[0], v[1]), QPointF(v[2], v[3])).normalized());
        if (box.width() < 8 || box.height() < 8)
            return bad(QStringLiteral("the box is too small"));
        b.size = box.size();
        b.tails = lettering::startTails(b.shape, b.size);
        if (!tails.isEmpty()) {
            const lettering::Tail first = b.tails.value(0);
            b.tails.clear();
            for (const QString &t : std::as_const(tails)) {
                if (t == QLatin1String("none"))
                    continue;
                double x = 0, y = 0;
                if (!number(t.section(QLatin1Char(','), 0, 0), &x) || !number(t.section(QLatin1Char(','), 1), &y))
                    return bad(QStringLiteral("tail=X,Y in grid units, or tail=none"));
                lettering::Tail tail = first;
                tail.tip = at.toLocal.map(QPointF(x, y)) - box.center();
                if (tail.width <= 0)
                    tail.width = std::clamp(std::min(box.width(), box.height()) * 0.2, 14.0, 60.0);
                tail.bend = 0;
                b.tails << tail;
            }
        }
        const lettering::Made result
            = lettering::put(art, b, QTransform::fromTranslate(box.center().x(), box.center().y()));
        letters = lettering::lettersOf(art, b.id);
        if (result.overflow)
            note = QStringLiteral("the words do not fit: a larger box, fit=balloon or fit=text");
    } else {
        const QPointF origin = at.toLocal.map(QPointF(v[0], v[1]));
        const auto set = lettering::setType(text, b.style, nullptr, width * at.unit);
        if (set.overflow)
            note = QStringLiteral("not all words fit: a longer line, a larger shape or a smaller SIZE");
        if (b.style.edge > 0) {
            // A balloon without a body: the letters and their outline together.
            const QRectF bounds = set.letters.boundingRect();
            b.shape = lettering::Shape::None;
            b.fit = lettering::Fit::Off;
            b.padding = 0;
            const double room = b.style.size + 2 * b.style.edge;
            b.size = { bounds.width() + 2 * room, bounds.height() + 2 * room };
            lettering::put(art, b, QTransform::fromTranslate(origin.x() + bounds.center().x(),
                                       origin.y() + bounds.center().y()));
            letters = lettering::lettersOf(art, b.id);
        } else {
            FillRegion f;
            f.uid = letters = newUid();
            const QTransform placement = QTransform::fromTranslate(origin.x(), origin.y());
            f.path = placement.map(set.letters);
            f.color = b.ink;
            QJsonObject source { { "text", text } };
            lettering::writeStyle(b.style, source);
            if (width > 0)
                source["width"] = width * at.unit;
            typeset::setPlacement(source, placement);
            f.textSource = source;
            art.fills << f;
        }
    }
    doc.setDrawing(layer, d, QObject::tr("MCP edit"));
    *made << letters;
    return { QStringLiteral("ok %1").arg(note) };
}

QString describeText(const Document &doc, const ArtContent &art, Uid fill, const QTransform &toGrid, bool brief)
{
    const auto found = std::find_if(art.fills.begin(), art.fills.end(), [&](const FillRegion &f) { return f.uid == fill; });
    if (found == art.fills.end() || found->textSource.isEmpty())
        return {};
    const QString id = lettering::balloonId(*found);
    const auto round = [](double v) { return QString::number(std::lround(v)); };
    if (!id.isEmpty()) {
        QTransform placement;
        const auto b = lettering::balloonOf(art, id, &placement);
        if (!b)
            return {};
        const Uid letters = lettering::lettersOf(art, id);
        if (brief && fill != letters)
            return QStringLiteral("-"); // Listed with its letters
        const QRectF box = toGrid.mapRect(placement.mapRect(
            QRectF(-b->size.width() / 2, -b->size.height() / 2, b->size.width(), b->size.height())));
        const QString head = QStringLiteral("%1 balloon %2 %3 %4 %5 %6 shape=%7")
                                 .arg(ids::of(doc, letters), round(box.left()), round(box.top()), round(box.right()),
                                     round(box.bottom()), quoted(brief ? b->text.left(60) : b->text),
                                     lettering::shapeId(b->shape));
        if (brief)
            return head;
        QString out = head;
        for (const lettering::Tail &t : b->tails) {
            const QPointF tip = toGrid.map(placement.map(t.tip));
            out += QStringLiteral(" tail=%1,%2").arg(round(tip.x()), round(tip.y()));
        }
        out += QStringLiteral(" size=%1 font=\"%2\" fit=%3")
                   .arg(QString::number(b->style.size, 'g', 4), b->style.family,
                       b->fit == lettering::Fit::Off ? QStringLiteral("off")
                           : b->fit == lettering::Fit::Text ? QStringLiteral("text")
                                                            : QStringLiteral("balloon"));
        if (!b->link.isEmpty())
            out += QStringLiteral(" linked");
        return out;
    }
    if (!found->textSource.contains("text"))
        return {};
    const QPointF at = toGrid.map(typeset::placement(found->textSource).map(QPointF()));
    const QString words = found->textSource.value("text").toString();
    return QStringLiteral("%1 text %2 %3 %4 %5")
        .arg(ids::of(doc, fill), round(at.x()), round(at.y()),
            QString::number(found->textSource.value("size").toDouble(), 'g', 4),
            quoted(brief ? words.left(60) : words));
}

Reply listTexts(Document &doc, const QStringList &words)
{
    bool all = false;
    int page = doc.currentPage(), offset = 0;
    for (const QString &w : words) {
        bool ok = false;
        if (w == QLatin1String("all")) {
            all = ok = true;
        } else if (w.startsWith(QLatin1Char('@'))) {
            offset = w.mid(1).toInt(&ok);
        } else {
            page = w.toInt(&ok) - 1;
            ok = ok && page >= 0 && page < doc.pages().size();
        }
        if (!ok || offset < 0)
            return bad(QStringLiteral("texts [PAGE|all] [@offset]"));
    }
    auto list = lettering::lines(doc, all || page != doc.currentPage());
    if (!all)
        list.removeIf([&](const lettering::Line &l) { return l.page != page; });
    QStringList out { QStringLiteral("%1 texts: ID page kind words").arg(list.size()) };
    qsizetype size = 0;
    for (qsizetype i = offset; i < list.size(); ++i) {
        if (size > 3000) {
            out << QStringLiteral("more @%1").arg(i);
            break;
        }
        const lettering::Line &l = list[i];
        out << QStringLiteral("%1 %2 %3 %4").arg(ids::of(doc, l.fill)).arg(l.page + 1).arg(l.kind, quoted(l.text));
        size += out.last().size();
    }
    return { out.join(QLatin1Char('\n')) };
}

} // namespace wp::agent
