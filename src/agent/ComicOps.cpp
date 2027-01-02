#include "agent/ComicOps.h"

#include "agent/Ids.h"
#include "agent/Objects.h"
#include "comic/EffectLines.h"
#include "comic/Panels.h"
#include "comic/Tone.h"
#include "core/Document.h"
#include "core/Scene.h"

#include <QColor>

#include <cmath>

namespace wp::agent {

namespace {

    Reply bad(const QString &text) { return { text, true }; }

    const QString kPanel = QStringLiteral(
        "panel X1 Y1 X2 Y2 | panel layout NAME | panel cut ID X1 Y1 X2 Y2 | panel join ID ID | panel set ID | "
        "panel list, with [gap=px[,px] line=px|none round=px hand=0-100 col=#c]");

    struct Places {
        QTransform toStage;
        bool read(const QStringList &words, int from, int count, QVector<QPointF> *out) const
        {
            if (words.size() < from + count * 2)
                return false;
            for (int i = 0; i < count; ++i) {
                bool okX = false, okY = false;
                const double x = words[from + i * 2].toDouble(&okX), y = words[from + i * 2 + 1].toDouble(&okY);
                if (!okX || !okY || std::abs(x) > 1e7 || std::abs(y) > 1e7)
                    return false;
                *out << toStage.map(QPointF(x, y));
            }
            return true;
        }
    };

    // Takes the key=value words out of `words`.
    QVector<QPair<QString, QString>> options(QStringList *words)
    {
        QVector<QPair<QString, QString>> out;
        for (qsizetype i = 0; i < words->size();) {
            const QString &w = words->at(i);
            const qsizetype eq = w.indexOf(QLatin1Char('='));
            if (eq > 0) {
                out << qMakePair(w.left(eq), w.mid(eq + 1));
                words->removeAt(i);
            } else {
                ++i;
            }
        }
        return out;
    }

    bool number(const QString &text, double low, double high, double *out)
    {
        bool ok = false;
        const double v = text.toDouble(&ok);
        if (!ok || !(v >= low && v <= high))
            return false;
        *out = v;
        return true;
    }

    QString named(const Document &doc, Uid folder)
    {
        return QStringLiteral("%1 (draw on %2)")
            .arg(ids::layer(doc, folder), ids::layer(doc, comic::drawingLayerOf(doc, folder)));
    }

    Reply panelOperation(Document &doc, const Places &places, QStringList words)
    {
        comic::Gaps gaps;
        comic::Frame look;
        double v = 0;
        bool setLine = false, setRound = false, setHand = false, setColour = false;
        for (const auto &[key, value] : options(&words)) {
            if (key == QLatin1String("gap")) {
                const QStringList both = value.split(QLatin1Char(','));
                if (both.size() > 2 || !number(both.first(), 0, 1000, &gaps.across)
                    || !number(both.last(), 0, 1000, &gaps.down))
                    return bad(QStringLiteral("gap=px or gap=across,down"));
            } else if (key == QLatin1String("line")) {
                if (value == QLatin1String("none"))
                    look.line = 0;
                else if (!number(value, 0, 200, &look.line))
                    return bad(QStringLiteral("line=px or line=none"));
                setLine = true;
            } else if (key == QLatin1String("round")) {
                if (!number(value, 0, 5000, &look.round))
                    return bad(QStringLiteral("round=px"));
                setRound = true;
            } else if (key == QLatin1String("hand")) {
                if (!number(value, 0, 100, &v))
                    return bad(QStringLiteral("hand=0..100"));
                look.hand = v / 100;
                setHand = true;
            } else if (key == QLatin1String("col")) {
                const QColor c = readColor(value);
                if (!c.isValid())
                    return bad(QStringLiteral("col=#RRGGBB"));
                look.colour = c;
                setColour = true;
            } else {
                return bad(kPanel);
            }
        }
        const QString what = words.value(0);
        const auto panelOf = [&doc](const QString &word) {
            return comic::panelAround(doc, ids::find(doc, word));
        };
        QVector<QPointF> at;
        if (what == QLatin1String("cut")) {
            const Uid uid = panelOf(words.value(1));
            if (words.size() != 6 || !places.read(words, 2, 2, &at))
                return bad(kPanel);
            if (!uid)
                return bad(QStringLiteral("no panel %1").arg(words.value(1).left(12)));
            const Uid made = comic::cut(doc, uid, at[0], at[1], gaps);
            if (!made)
                return bad(QStringLiteral("that line does not cut the panel in two"));
            return { QStringLiteral("ok %1, %2").arg(named(doc, uid), named(doc, made)), false };
        }
        if (what == QLatin1String("join")) {
            const Uid a = panelOf(words.value(1)), b = panelOf(words.value(2));
            if (words.size() != 3 || !comic::join(doc, a, b))
                return bad(QStringLiteral("panel join ID ID: two different panels"));
            return { QStringLiteral("ok ") + named(doc, a), false };
        }
        if (what == QLatin1String("set")) {
            const Uid uid = panelOf(words.value(1));
            if (words.size() != 2)
                return bad(kPanel);
            if (!uid)
                return bad(QStringLiteral("no panel %1").arg(words[1].left(12)));
            comic::Frame f = *comic::frameOf(*doc.layer(uid));
            if (setLine)
                f.line = look.line;
            if (setRound)
                f.round = look.round;
            if (setHand)
                f.hand = look.hand;
            if (setColour)
                f.colour = look.colour;
            comic::setFrame(doc, uid, f, QStringLiteral("Panel Border"));
            return { QStringLiteral("ok ") + named(doc, uid), false };
        }
        if (what == QLatin1String("list")) {
            QStringList out;
            const QTransform toGrid = places.toStage.inverted();
            for (const auto &p : comic::panels(doc)) {
                const QRectF b = toGrid.mapRect(p.frame.bounds());
                out << QStringLiteral("%1 %2 %3 %4 %5")
                           .arg(named(doc, p.layer))
                           .arg(std::round(b.left()))
                           .arg(std::round(b.top()))
                           .arg(std::round(b.right()))
                           .arg(std::round(b.bottom()));
            }
            return { QStringLiteral("ok ") + (out.isEmpty() ? QStringLiteral("no panels") : out.join(QStringLiteral("; "))),
                false };
        }
        if (what == QLatin1String("layout")) {
            const QRectF sheet = doc.scene().cameraRect();
            const double margin = std::round(std::min(sheet.width(), sheet.height()) * 0.04);
            const auto made = comic::applyLayout(
                doc, words.value(1), sheet.adjusted(margin, margin, -margin, -margin), gaps, look);
            if (made.isEmpty()) {
                QStringList ids;
                for (const auto &l : comic::layouts())
                    ids << l.id;
                return bad(QStringLiteral("panel layout %1").arg(ids.join(QLatin1Char('|'))));
            }
            QStringList out;
            for (Uid uid : made)
                out << named(doc, uid);
            return { QStringLiteral("ok ") + out.join(QStringLiteral(", ")), false };
        }
        if (words.size() != 4 || !places.read(words, 0, 2, &at))
            return bad(kPanel);
        look.corners = comic::Frame::rect(QRectF(at[0], at[1])).corners;
        if (look.bounds().width() < 20 || look.bounds().height() < 20)
            return bad(QStringLiteral("a panel is at least 20 px each way"));
        look.seed = int(comic::panels(doc).size()) * 7 + 1;
        const Uid uid = comic::addPanel(doc, look);
        if (!uid)
            return bad(QStringLiteral("no panel could be made"));
        return { QStringLiteral("ok ") + named(doc, uid), false };
    }

    Reply toneOperation(Document &doc, QStringList words)
    {
        const QString help = QStringLiteral(
            "tone [dots|lines|crosses|sand] [lpi=5-200 angle=deg density=grey|0-100 dpi=px col=#c] | tone off, "
            "on the current layer");
        const Layer *layer = doc.currentLayer();
        if (!layer || !layer->isDrawingLayer())
            return bad(QStringLiteral("choose a drawing layer first: ly ID or ly+ NAME ras"));
        if (layer->isEffectivelyLocked())
            return bad(QStringLiteral("layer %1 is locked").arg(ids::layer(doc, layer->uid)));
        comic::Tone tone = comic::toneOf(*layer).value_or(comic::Tone());
        const auto given = options(&words);
        if (words.size() == 1 && words[0] == QLatin1String("off")) {
            comic::setTone(doc, layer->uid, std::nullopt);
            return { QStringLiteral("ok"), false };
        }
        if (words.size() > 1)
            return bad(help);
        if (!words.isEmpty()) {
            const int at = int(comic::Tone::patternIds().indexOf(words[0]));
            if (at < 0)
                return bad(help);
            tone.pattern = comic::Tone::Pattern(at);
        }
        for (const auto &[key, value] : given) {
            if (key == QLatin1String("lpi") && number(value, 5, 200, &tone.lpi))
                continue;
            if (key == QLatin1String("angle") && number(value, -360, 360, &tone.angle))
                continue;
            if (key == QLatin1String("dpi") && number(value, 36, 2400, &tone.dpi))
                continue;
            if (key == QLatin1String("density") && value == QLatin1String("grey")) {
                tone.density = -1;
                continue;
            }
            if (key == QLatin1String("density") && number(value, 0, 100, &tone.density))
                continue;
            if (key == QLatin1String("col") && readColor(value).isValid()) {
                tone.colour = readColor(value);
                continue;
            }
            return bad(help);
        }
        comic::setTone(doc, layer->uid, tone);
        return { QStringLiteral("ok"), false };
    }

    // lines focus X Y RX RY | lines speed X1 Y1 X2 Y2, on a layer of their own.
    Reply linesOperation(Document &doc, const Places &places, QStringList words, const QColor &ink)
    {
        const QString help = QStringLiteral(
            "lines focus X Y RX RY | lines speed X1 Y1 X2 Y2, with [count= length=2-100 vary=0-100 width=px "
            "taper=0-100 bundle=1-50 seed= style=lines|flash|speed|rain shape=round|box half=px bend=px gap=0-95 col=#c]");
        const auto given = options(&words);
        comic::EffectLines e;
        e.focus = words.value(0) == QLatin1String("focus");
        if (words.size() != 5 || (!e.focus && words.value(0) != QLatin1String("speed")))
            return bad(help);
        QVector<QPointF> at;
        comic::LineSettings &s = e.settings;
        s.count = e.focus ? 140 : 50;
        s.thickness = e.focus ? 8 : 5;
        const double px = std::hypot(places.toStage.m11(), places.toStage.m12());
        if (e.focus) {
            bool okX = false, okY = false;
            const double rx = words[3].toDouble(&okX), ry = words[4].toDouble(&okY);
            if (!places.read(words, 1, 1, &at) || !okX || !okY || rx <= 0 || ry <= 0 || rx > 1e6 || ry > 1e6)
                return bad(help);
            e.place.a = at[0];
            e.place.b = { rx * px, ry * std::hypot(places.toStage.m21(), places.toStage.m22()) };
        } else {
            if (!places.read(words, 1, 2, &at))
                return bad(help);
            e.place.a = at[0];
            e.place.b = at[1];
            e.place.halfWidth = doc.scene().height * 0.25;
        }
        bool halfGiven = false;
        QColor colour = ink;
        for (const auto &[key, value] : given) {
            double v = 0;
            if (key == QLatin1String("count") && number(value, 3, 2000, &v))
                s.count = int(v);
            else if (key == QLatin1String("length") && number(value, 2, 100, &v))
                s.length = v / 100;
            else if (key == QLatin1String("vary") && number(value, 0, 100, &v))
                s.variation = v / 100;
            else if (key == QLatin1String("width") && number(value, 0.5, 500, &v))
                s.thickness = v;
            else if (key == QLatin1String("taper") && number(value, 0, 100, &v))
                s.taper = v / 100;
            else if (key == QLatin1String("bundle") && number(value, 1, 50, &v))
                s.bundle = int(v);
            else if (key == QLatin1String("seed") && number(value, 0, 1e9, &v))
                s.seed = unsigned(v);
            else if (key == QLatin1String("gap") && number(value, 0, 95, &v))
                s.gap = v / 100;
            else if (key == QLatin1String("half") && number(value, 1, 1e5, &v))
                e.place.halfWidth = v, halfGiven = true;
            else if (key == QLatin1String("bend") && number(value, -1e5, 1e5, &v))
                e.place.bend = v;
            else if (key == QLatin1String("style") && e.focus && (value == "lines" || value == "flash"))
                s.flash = value == "flash";
            else if (key == QLatin1String("style") && !e.focus && (value == "speed" || value == "rain"))
                s.rain = value == "rain";
            else if (key == QLatin1String("shape") && e.focus && (value == "round" || value == "box"))
                s.box = value == "box";
            else if (key == QLatin1String("col") && readColor(value).isValid())
                colour = readColor(value);
            else
                return bad(help);
        }
        if (s.rain && !halfGiven)
            e.place.halfWidth = doc.scene().height * 0.6;
        e.colour = freeColor(colour.isValid() ? colour : QColor(Qt::black));
        const Uid uid = comic::addEffectLayer(doc, e);
        if (!uid)
            return bad(QStringLiteral("no layer could be made"));
        return { QStringLiteral("ok lines on ") + ids::layer(doc, uid), false };
    }

} // namespace

bool isComicOperation(const QString &verb)
{
    return verb == QLatin1String("panel") || verb == QLatin1String("tone") || verb == QLatin1String("lines");
}

bool makesLayers(const QStringList &words)
{
    const QString first = words.value(0);
    if (first == QLatin1String("focus") || first == QLatin1String("speed"))
        return true;
    return first == QLatin1String("layout") || first == QLatin1String("cut") || (!first.isEmpty() && first[0].isDigit())
        || first.startsWith(QLatin1Char('-'));
}

Reply comicOperation(const AppContext &ctx, const QString &line, double grid, const QColor &ink)
{
    Document &doc = *ctx.doc;
    const Scene &scene = doc.scene();
    const Places places { QTransform::fromScale(scene.width / grid, scene.height / grid)
        * scene.cameraToOutput(doc.currentFrame()).inverted() };
    QStringList words = line.simplified().split(QLatin1Char(' '));
    const QString op = words.takeFirst();
    if (op == QLatin1String("lines"))
        return linesOperation(doc, places, words, ink);
    return op == QLatin1String("tone") ? toneOperation(doc, words) : panelOperation(doc, places, words);
}

} // namespace wp::agent
