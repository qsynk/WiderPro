#include "agent/ProjectOps.h"

#include "agent/Ids.h"
#include "agent/Controls.h"
#include "agent/Objects.h"
#include "agent/Output.h"
#include "app/CelRangeOps.h"
#include "app/LayerSets.h"
#include "app/OptimizeOps.h"
#include "core/CelTiming.h"
#include "core/CorrectionLayers.h"
#include "core/EffectCatalog.h"
#include "core/Document.h"
#include "panels/functions/FunctionCurvesPanel.h"

#include <QDir>
#include <QHash>
#include <QSet>

#include <algorithm>

namespace wp::agent {
namespace {
    Reply bad(const QString &why) { return { why, true }; }
    Reply ok(const QString &more = {})
    {
        return { more.isEmpty() ? QStringLiteral("ok") : QStringLiteral("ok ") + more };
    }
}

bool isProjectOperation(const QString &verb)
{
    static const QSet<QString> verbs { "cut", "flag", "ease", "background", "correction", "playback", "layerset",
        "optimize", "timeline", "stretch", "retime", "celfx", "celmove" };
    return verbs.contains(verb);
}

Reply projectOperation(const AppContext &ctx, const QString &line, int frame)
{
    Document &doc = *ctx.doc;
    const Scene &scene = doc.scene();
    const QStringList words = line.simplified().split(QLatin1Char(' '));
    const QString &op = words.first();
    const QString rest = line.simplified().section(QLatin1Char(' '), 1);

    if (op == QLatin1String("cut")) {
        static const QHash<QString, QString CutInfo::*> fields { { "title", &CutInfo::title },
            { "episode", &CutInfo::episode }, { "part", &CutInfo::part }, { "scene", &CutInfo::scene },
            { "cut", &CutInfo::cut }, { "artist", &CutInfo::artist }, { "memo", &CutInfo::memo } };
        const QString key = words.value(1);
        CutInfo info = scene.cut;
        if (key == QLatin1String("slate") && (words.value(2) == QLatin1String("0") || words.value(2) == QLatin1String("1")))
            info.slateOnRenders = words.value(2) == QLatin1String("1");
        else if (const auto field = fields.constFind(key); field != fields.cend() && rest.size() < 2000)
            info.*(*field) = rest.section(QLatin1Char(' '), 1);
        else
            return bad(QStringLiteral("cut title|episode|part|scene|cut|artist|memo TEXT, or cut slate 0|1"));
        doc.setCutInfo(info);
        return ok();
    }
    if (op == QLatin1String("flag")) {
        bool number = false;
        const int at = words.value(1).toInt(&number) - 1;
        const QString name = rest.section(QLatin1Char(' '), 1);
        if (!number || at < 0 || at >= scene.frameCount || name.size() > 80)
            return bad(QStringLiteral("flag FRAME NAME adds or renames the flag of a frame; flag FRAME - removes it"));
        doc.modifyFlags(QStringLiteral("Flag"), [&](QVector<FrameFlag> &flags) {
            const auto found = std::find_if(flags.begin(), flags.end(), [at](const FrameFlag &f) { return f.frame == at; });
            if (name == QLatin1String("-")) {
                if (found != flags.end())
                    flags.erase(found);
            } else if (found != flags.end()) {
                found->name = name;
            } else {
                flags << FrameFlag { at, name, QColor(230, 150, 40) };
            }
        });
        return ok();
    }
    if (op == QLatin1String("ease")) {
        bool a = false, b = false, c = false, d = false;
        const int from = words.value(1).toInt(&a), to = words.value(2).toInt(&b);
        const double out = words.value(3).toDouble(&c), in = words.value(4).toDouble(&d);
        if (words.size() != 5 || !a || !b || !c || !d || from < 1 || to < from || to > scene.frameCount || out < 0
            || out > 100 || in < 0 || in > 100)
            return bad(QStringLiteral("ease FROM TO OUT% IN%: the keys of the current layer in these frames"));
        const int keys = FunctionCurvesPanel::applyEaseToRange(&doc, doc.currentLayerUid(), from - 1, to - 1, out, in);
        return keys > 0 ? ok(QStringLiteral("%1 keys").arg(keys))
                        : bad(QStringLiteral("no keys there: key FRAME x|y|... VALUE makes them"));
    }
    if (op == QLatin1String("background")) {
        const QColor colour = readColor(words.value(1));
        if (words.size() != 2 || !colour.isValid())
            return bad(QStringLiteral("background #RRGGBB"));
        doc.setSceneSettings(scene.width, scene.height, scene.fps, scene.frameCount, colour);
        return ok();
    }
    if (op == QLatin1String("correction")) {
        static const QStringList roles { "director", "episode", "chief" };
        CorrectionInfo info;
        const int role = roles.indexOf(words.value(1));
        info.role = role < 0 ? CorrectionInfo::Role::Custom : CorrectionInfo::Role(role);
        if (role < 0)
            info.customRole = words.value(1).left(40);
        info.author = rest.section(QLatin1Char(' '), 1).left(80);
        if (words.size() < 2)
            return bad(QStringLiteral("correction director|episode|chief|ROLE [AUTHOR]: a correction layer over the current one"));
        Layer *made = corrections::create(doc, info);
        if (!made)
            return bad(QStringLiteral("choose the layer that is to be corrected: ly ID"));
        doc.setCurrentLayer(made->uid);
        return ok(ids::layer(doc, made->uid));
    }
    const Layer *layer = doc.currentLayer();
    if (op == QLatin1String("timeline")) {
        const QString what = words.value(1);
        // Names may have spaces.
        QString name = rest.section(QLatin1Char(' '), 1).trimmed();
        const bool copy = what == QLatin1String("add") && name.endsWith(QLatin1String(" copy"));
        if (copy)
            name.chop(5);
        bool good = false;
        if (what == QLatin1String("add"))
            good = doc.addTimeline(name, copy);
        else if (what == QLatin1String("show"))
            good = name == scene.timelineName || doc.switchTimeline(name);
        else if (what == QLatin1String("rename"))
            good = doc.renameTimeline(name);
        else if (what == QLatin1String("remove"))
            good = doc.removeTimeline(name);
        if (good)
            return ok();
        QStringList others;
        for (const auto &[other, held] : doc.scene().otherTimelines)
            if (!held->symbol)
                others << other;
        return bad(QStringLiteral("timeline add NAME [copy] | show NAME | rename NAME (the open one) | remove NAME (another). "
                                  "Open: %1, others: %2")
                .arg(doc.scene().timelineName, others.isEmpty() ? QStringLiteral("none") : others.join(QLatin1String(", "))));
    }
    if (op == QLatin1String("retime")) {
        bool a = false, b = true;
        const int frames = words.value(1).toInt(&a);
        const double fps = words.size() > 2 ? words[2].toDouble(&b) : scene.fps;
        if (!a || !b || words.size() > 3 || frames < 1 || frames > 24000 || !(fps >= 1 && fps <= 120))
            return bad(QStringLiteral("retime FRAMES [FPS]: the whole timeline gets this length, drawings spread over it"));
        const QString error = timing::retime(doc, frames, fps);
        return error.isEmpty() ? ok() : bad(error);
    }
    if (op == QLatin1String("stretch") || op == QLatin1String("celfx") || op == QLatin1String("celmove")) {
        bool a = false, b = false;
        const int from = words.value(1).toInt(&a), to = words.value(2).toInt(&b);
        if (!layer || !layer->isDrawingLayer() || !a || !b || from < 1 || to < from || to > scene.frameCount)
            return bad(QStringLiteral("%1 FROM TO ...: frames of the current drawing layer").arg(op));
        if (op == QLatin1String("stretch")) {
            bool c = false;
            const int length = words.value(3).toInt(&c);
            if (!c || words.size() != 4 || length < 1 || length > 24000)
                return bad(QStringLiteral("stretch FROM TO LENGTH: those cells take LENGTH frames"));
            const QString error = timing::stretch(doc, { { layer->uid }, from - 1, to - 1 }, length);
            return error.isEmpty() ? ok() : bad(error);
        }
        CelRangeResult r;
        if (op == QLatin1String("celfx")) {
            const EffectInfo *info = effectInfo(words.value(3));
            if (!info)
                return bad(QStringLiteral("celfx FROM TO EFFECT [key=value]: burns an effect into those drawings; wp_help fx lists them"));
            LayerEffect fx = LayerEffect::create(info->type);
            for (const QString &w : words.mid(4)) {
                const auto v = effectValue(fx.type, w.section(QLatin1Char('='), 0, 0), w.section(QLatin1Char('='), 1), doc);
                if (!v)
                    return bad(QStringLiteral("%1 cannot take \"%2\"").arg(words[3], w.left(40)));
                fx.setParam(w.section(QLatin1Char('='), 0, 0), *v, from - 1);
            }
            r = applyFilterToCels(doc, { layer->uid }, from - 1, to - 1, fx);
        } else {
            CelTransform t;
            QVector<double> n;
            for (const QString &w : words.mid(3)) {
                bool c = false;
                const double x = w.toDouble(&c);
                if (!c || std::abs(x) > 100000)
                    return bad(QStringLiteral("celmove FROM TO DX DY [SCALE% [DEGREES]] in page pixels"));
                n << x;
            }
            if (n.size() < 2 || n.size() > 4)
                return bad(QStringLiteral("celmove FROM TO DX DY [SCALE% [DEGREES]] in page pixels"));
            t.offset = { n[0], n[1] };
            t.scaleX = t.scaleY = n.value(2, 100) / 100;
            t.rotation = n.value(3, 0);
            r = transformCels(doc, { layer->uid }, from - 1, to - 1, t);
        }
        return r.error.isEmpty() ? ok(QStringLiteral("%1 drawings").arg(r.drawings)) : bad(r.error);
    }
    if (op == QLatin1String("playback")) {
        static const QStringList modes { "normal", "offset", "fixed", "reverse", "pingpong" };
        const int mode = modes.indexOf(words.value(1));
        CelPlayback playback = layer ? layer->playback : CelPlayback {};
        bool number = true;
        if (mode == 1 || mode == 2) {
            playback.offset = words.value(2).toInt(&number);
            if (mode == 2)
                --playback.offset;
        }
        if (!layer || !layer->isDrawingLayer() || mode < 0 || !number || std::abs(playback.offset) > 100000
            || words.size() != (mode == 1 || mode == 2 ? 3 : 2))
            return bad(QStringLiteral("playback normal|reverse|pingpong | offset FRAMES | fixed FRAME, on the current drawing layer"));
        playback.mode = CelPlayback::Mode(mode);
        doc.modifyLayer(layer->uid, QStringLiteral("Cel Playback"), [&](Layer &l) { l.playback = playback; });
        return ok();
    }
    if (op == QLatin1String("layerset")) {
        const QString what = words.value(1), name = rest.section(QLatin1Char(' '), 1).trimmed();
        const auto &sets = scene.layerSets;
        int at = -1;
        for (int i = 0; i < sets.size(); ++i)
            if (sets[i].name.compare(name, Qt::CaseInsensitive) == 0)
                at = i;
        if (what == QLatin1String("save") && name.size() < 80) {
            if (at >= 0)
                layersets::update(doc, at);
            else
                layersets::save(doc, name.isEmpty() ? layersets::nextName(doc) : name);
            return ok();
        }
        if ((what == QLatin1String("show") || what == QLatin1String("remove")) && at >= 0) {
            if (what == QLatin1String("show"))
                layersets::show(doc, at);
            else
                layersets::remove(doc, at);
            return ok();
        }
        if (what == QLatin1String("render")) {
            if (filesFolder().isEmpty() || !QDir().mkpath(filesFolder()))
                return bad(QStringLiteral("the user has switched files off"));
            QString why;
            const QStringList written = layersets::exportPictures(doc, filesFolder(), &why);
            return written.isEmpty() ? bad(why) : ok(written.join(QLatin1Char(' ')));
        }
        QStringList names;
        for (const auto &set : sets)
            names << set.name;
        return bad(QStringLiteral("layerset save|show|remove NAME, or layerset render. There are: %1")
                .arg(names.isEmpty() ? QStringLiteral("none") : names.join(QLatin1String(", "))));
    }
    // optimize: what is not used, and what is there twice.
    const OptimizeReport r = optimizeScene(&doc);
    Q_UNUSED(frame);
    return ok(QStringLiteral("drawings: %1 unused, %2 doubles; colours: %3 unused, %4 doubles")
            .arg(r.unusedDrawings).arg(r.mergedDrawings).arg(r.unusedSwatches).arg(r.mergedSwatches));
}

} // namespace wp::agent
