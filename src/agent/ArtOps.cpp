#include "agent/ArtOps.h"

#include "agent/Ids.h"
#include "agent/Objects.h"
#include "agent/Output.h"
#include "app/ColourOps.h"
#include "app/MatchLinesOps.h"
#include "core/CorrectionLayers.h"
#include "render/MergeLayers.h"
#include "tools/inkpaint/AutoColour.h"
#include "tools/inkpaint/AutoPaintLines.h"
#include "tools/inkpaint/CleanUpOps.h"
#include "tools/scan/ScanOps.h"
#include "app/trace/TraceOps.h"
#include "comic/Arrange.h"
#include "core/CanvasSize.h"
#include "core/Document.h"
#include "render/filters/BitmapFilters.h"
#include "render/filters/ContentFill.h"
#include "tools/drawing/TraceLines.h"
#include "tools/inbetween/InbetweenOps.h"
#include "tools/inkpaint/GradientOps.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QSet>

#include <cmath>

namespace wp::agent {
namespace {

    Reply bad(const QString &why) { return { why, true }; }

    // "key=value" words after `from`; false with the wrong word in `odd`.
    bool options(const QStringList &words, int from, const QStringList &known, QHash<QString, QString> *out,
        QString *odd)
    {
        for (int i = from; i < words.size(); ++i) {
            const QString key = words[i].section(QLatin1Char('='), 0, 0);
            if (!known.contains(key)) {
                *odd = words[i].left(40);
                return false;
            }
            out->insert(key, words[i].contains(QLatin1Char('=')) ? words[i].section(QLatin1Char('='), 1) : QStringLiteral("1"));
        }
        return true;
    }

    bool number(const QHash<QString, QString> &given, const char *key, double low, double high, double *value)
    {
        const auto it = given.constFind(QLatin1String(key));
        if (it == given.cend())
            return true;
        bool ok = false;
        const double v = it->toDouble(&ok);
        if (!ok || !(v >= low && v <= high))
            return false;
        *value = v;
        return true;
    }

    const QString kFilters = QStringLiteral("sharpen|unsharp|smooth|lines|tones|lens|wave|ripple|twirl|pinch|polar|fisheye|fill"
                                            "|threshold|invert|map");

    Reply filter(Document &doc, const QStringList &words)
    {
        using K = filters::Kind;
        static const QHash<QString, K> kinds { { "lens", K::Lens }, { "wave", K::Wave }, { "ripple", K::Ripple },
            { "twirl", K::Twirl }, { "pinch", K::Pinch }, { "polar", K::Polar }, { "fisheye", K::FishEye },
            { "smooth", K::Smooth }, { "lines", K::Lines }, { "tones", K::Tones }, { "sharpen", K::Sharpen },
            { "unsharp", K::Unsharp }, { "fill", K::ContentAware } };
        const QString name = words.value(1);
        if (name == QLatin1String("threshold") || name == QLatin1String("invert") || name == QLatin1String("map")) {
            paint::Gradient g;
            if (name == QLatin1String("threshold")) {
                g.mode = paint::Mode::Threshold;
                bool ok = true;
                if (words.size() > 2)
                    g.threshold = words[2].toInt(&ok);
                if (!ok || words.size() > 3 || g.threshold < 0 || g.threshold > 255)
                    return bad(QStringLiteral("filter threshold [0..255]"));
            } else if (name == QLatin1String("invert")) {
                g.mode = paint::Mode::Invert;
            } else {
                g.mode = paint::Mode::Map;
                for (int i = 2; i + 1 < words.size(); i += 2) {
                    bool ok = false;
                    const double at = words[i].toDouble(&ok);
                    const QColor colour = readColor(words[i + 1]);
                    if (!ok || at < 0 || at > 1 || !colour.isValid())
                        return bad(QStringLiteral("filter map 0 #000 0.5 #f00 1 #fff: place 0..1, then its colour"));
                    g.stops.append({ at, colour });
                }
                if (g.stops.size() < 2)
                    return bad(QStringLiteral("filter map 0 #000 1 #fff: two stops at least"));
            }
            const QString error = paint::apply(doc, g);
            return error.isEmpty() ? Reply { QStringLiteral("ok") } : bad(error);
        }
        const auto kind = kinds.constFind(name);
        if (kind == kinds.cend())
            return bad(QStringLiteral("filter %1 [key=value]").arg(kFilters));
        filters::Settings s;
        s.kind = *kind;
        static const QStringList keys { "radius", "focus", "amount", "wavelength", "factor", "smoothing",
            "threshold", "spacing", "strength" };
        QHash<QString, QString> given;
        QString odd;
        double radius = s.radius, focus = s.focus, amount = s.amount, wavelength = s.wavelength, factor = s.factor,
               smoothing = s.smoothing, threshold = s.threshold, spacing = s.spacing, strength = s.strength;
        if (!options(words, 2, keys, &given, &odd) || !number(given, "radius", 0, 32, &radius)
            || !number(given, "focus", 0, 255, &focus) || !number(given, "amount", -100, 100, &amount)
            || !number(given, "wavelength", 2, 4096, &wavelength) || !number(given, "factor", 1, 4, &factor)
            || !number(given, "smoothing", 0, 100, &smoothing) || !number(given, "threshold", 0, 255, &threshold)
            || !number(given, "spacing", 2, 128, &spacing) || !number(given, "strength", 0, 500, &strength))
            return bad(QStringLiteral("filter %1: radius=0..32 focus=0..255 amount=-100..100 wavelength=2.. "
                                      "factor=1..4 smoothing=0..100 threshold=0..255 spacing=2..128 strength=0..500")
                    .arg(name));
        s.radius = int(radius);
        s.focus = int(focus);
        s.amount = int(amount);
        s.wavelength = int(wavelength);
        s.factor = int(factor);
        s.smoothing = int(smoothing);
        s.threshold = int(threshold);
        s.spacing = int(spacing);
        s.strength = int(strength);
        if (const QString why = filters::checkTarget(doc, s.kind); !why.isEmpty())
            return bad(why);
        const Drawing &cel = *doc.currentDrawing();
        const auto sub = doc.currentSubLayer();
        const BitmapCanvas &canvas = sub ? cel.subArt.at(sub).bitmap : cel.layer(doc.currentArtLayer()).bitmap;
        const filters::Result result = s.kind == K::ContentAware
            ? filters::contentFill(canvas.image(), doc.selection(),
                  QTransform::fromScale(canvas.scale, canvas.scale)
                      * QTransform::fromTranslate(canvas.origin.x(), canvas.origin.y())
                      * doc.currentLayer()->worldTransform(doc.currentFrame()))
            : filters::process(canvas.image(), s);
        if (!result.error.isEmpty())
            return bad(result.error);
        if (!filters::apply(doc, result, QStringLiteral("Filter"), s.kind))
            return bad(QStringLiteral("the filter could not be applied"));
        return { QStringLiteral("ok") };
    }

    Reply colours(Document &doc, const QStringList &words)
    {
        const QString form = QStringLiteral("colours clear [#c] | shade [angle= steps= soft] | like NAME.png [strength= palette skin nolines replace]");
        ColourJob job;
        const QString what = words.value(1);
        QHash<QString, QString> given;
        QString odd;
        if (what == QLatin1String("clear")) {
            job.op = ColourJob::Operation::Remove;
            if (words.size() > 2)
                job.colour = readColor(words[2]);
            if (words.size() > 3 || !job.colour.isValid())
                return bad(form);
        } else if (what == QLatin1String("shade")) {
            job.op = ColourJob::Operation::Shade;
            double angle = job.angle, steps = job.steps;
            if (!options(words, 2, { "angle", "steps", "soft" }, &given, &odd)
                || !number(given, "angle", -180, 180, &angle) || !number(given, "steps", 1, 12, &steps))
                return bad(form);
            job.angle = int(angle);
            job.steps = int(steps);
            job.soft = given.contains(QStringLiteral("soft"));
        } else if (what == QLatin1String("like")) {
            job.op = ColourJob::Operation::Match;
            if (words.size() < 3)
                return bad(form);
            const QString folder = filesFolder();
            const QFileInfo file(QDir(folder).filePath(QFileInfo(words[2]).fileName()));
            if (folder.isEmpty() || !file.isFile() || file.isSymLink())
                return bad(QStringLiteral("no picture \"%1\" in the MCP folder. files lists them").arg(words[2].left(60)));
            job.file = file.filePath();
            double strength = job.strength;
            if (!options(words, 3, { "strength", "palette", "skin", "nolines", "replace" }, &given, &odd)
                || !number(given, "strength", 0, 1, &strength))
                return bad(form);
            job.strength = strength;
            job.palette = given.contains(QStringLiteral("palette"));
            job.skin = given.contains(QStringLiteral("skin"));
            job.lines = !given.contains(QStringLiteral("nolines"));
            job.above = !given.contains(QStringLiteral("replace"));
        } else
            return bad(form);
        QSet<Uid> before;
        for (const Layer *l : doc.scene().layersInOrder())
            before << l->uid;
        const Uid painted = doc.currentLayerUid();
        const QString error = applyColourJob(doc, job);
        if (!error.isEmpty())
            return bad(error);
        // New layers are named, and the next line still works on the painted one.
        QStringList made;
        for (const Layer *l : doc.scene().layersInOrder())
            if (!before.contains(l->uid))
                made << ids::layer(doc, l->uid) + QLatin1Char(' ') + l->name;
        if (!made.isEmpty() && doc.layer(painted))
            doc.setCurrentLayer(painted);
        return { (QStringLiteral("ok ") + made.join(QStringLiteral(", "))).trimmed() };
    }

    Reply traceArt(Document &doc, const QStringList &words)
    {
        const QString form = QStringLiteral("trace [all|selection] [lines|areas] [colours=drawn|current|separate] [even] [gap=px specks=px smooth=0..1 tolerance=0.05..10]");
        trace::Settings s;
        QHash<QString, QString> given;
        QString odd;
        if (!options(words, 1, { "all", "selection", "lines", "areas", "colours", "even", "gap", "specks", "smooth", "tolerance" }, &given, &odd))
            return bad(form);
        double gap = s.options.gap, specks = s.options.specks, smooth = s.options.smooth, tolerance = s.options.tolerance;
        if (!number(given, "gap", 0, 100, &gap) || !number(given, "specks", 0, 1000, &specks)
            || !number(given, "smooth", 0, 1, &smooth) || !number(given, "tolerance", 0.05, 10, &tolerance))
            return bad(form);
        s.options.gap = uint32_t(gap);
        s.options.specks = uint32_t(specks);
        s.options.smooth = float(smooth);
        s.options.tolerance = float(tolerance);
        s.options.what = given.contains(QStringLiteral("lines")) ? 1 : given.contains(QStringLiteral("areas")) ? 2 : 3;
        s.even = given.contains(QStringLiteral("even"));
        if (given.contains(QStringLiteral("all")))
            s.scope = trace::Scope::All;
        else if (given.contains(QStringLiteral("selection")))
            s.scope = trace::Scope::Selection;
        const QString colour = given.value(QStringLiteral("colours"), QStringLiteral("drawn"));
        if (colour == QLatin1String("current"))
            s.colours = trace::Colours::Current;
        else if (colour == QLatin1String("separate"))
            s.colours = trace::Colours::Separate;
        else if (colour != QLatin1String("drawn"))
            return bad(form);
        const auto job = trace::capture(doc, s, false);
        if (!job)
            return bad(QStringLiteral("trace needs a drawing layer with painted art that is not locked (and a selection for trace selection)"));
        if (!job->run() || !job->apply(doc))
            return bad(QStringLiteral("nothing could be traced: is there painted art?"));
        return { QStringLiteral("ok %1").arg(ids::layer(doc, doc.currentLayerUid())) };
    }

    // What is done to scans and to painted art, on this drawing or all of the layer.
    Reply clean(Document &doc, const QStringList &words)
    {
        const QString form = QStringLiteral("clean dust PX | gaps AREA | white [255] [keep] | pegs [two] | scan [white= black= darkness= "
                                            "sharpen= despeckle= binarise] | colours; and [all] for every drawing of the layer");
        const QString what = words.value(1);
        QStringList rest = words.mid(2);
        const auto to = rest.removeAll(QStringLiteral("all")) ? fillops::ApplyTo::AllDrawings : fillops::ApplyTo::Current;
        const auto size = [&rest](int standard) {
            bool ok = rest.isEmpty();
            const int n = rest.isEmpty() ? standard : rest.takeFirst().toInt(&ok);
            return ok ? n : -1;
        };
        QHash<QString, QString> given;
        QString odd;
        if (what == QLatin1String("dust") || what == QLatin1String("gaps")) {
            const int n = size(what == QLatin1String("dust") ? 4 : 64);
            if (n < 1 || n > 100000 || !rest.isEmpty())
                return bad(form);
            const auto r = cleanup::runOnBitmaps(doc, to, QStringLiteral("Clean Up"), [&](QImage &image) {
                return what == QLatin1String("dust") ? cleanup::removeDust(image, n) : cleanup::fillLeftover(image, n);
            });
            // Nothing to remove is no fault: the rest of a script goes on.
            return { r.applied ? QStringLiteral("ok %1 in %2 drawings").arg(r.items).arg(r.drawings)
                               : QStringLiteral("ok %1").arg(r.message) };
        }
        if (what == QLatin1String("white")) {
            cleanup::BrightnessOptions o;
            o.keepColour = rest.removeAll(QStringLiteral("keep")) > 0;
            o.threshold = size(255);
            if (o.threshold < 1 || o.threshold > 255 || !rest.isEmpty())
                return bad(form);
            const auto r = cleanup::runOnBitmaps(doc, to, QStringLiteral("Brightness to Opacity"),
                [&](QImage &image) { return cleanup::brightnessToOpacity(image, o) ? 1 : 0; });
            return { r.applied ? QStringLiteral("ok %1 drawings").arg(r.drawings) : QStringLiteral("ok %1").arg(r.message) };
        }
        scan::ScanReport r;
        if (what == QLatin1String("pegs")) {
            scan::PegAlignOptions a;
            if (rest.removeAll(QStringLiteral("two")))
                a.peg.layout = scan::PegLayout::TwoHole;
            if (!rest.isEmpty())
                return bad(form);
            const auto centre = scan::currentCentreLocal(doc, a.peg);
            if (!centre)
                return bad(QStringLiteral("no peg holes found on this drawing"));
            a.reference = *centre;
            r = scan::alignPegHoles(doc, to, a);
        } else if (what == QLatin1String("scan")) {
            scan::CleanOptions o;
            double white = o.whitePoint, black = o.blackPoint, darkness = 0, sharpen = 0, despeckle = 0;
            if (!options(rest, 0, { "white", "black", "darkness", "sharpen", "despeckle", "binarise" }, &given, &odd)
                || !number(given, "white", 1, 255, &white) || !number(given, "black", 0, 254, &black)
                || !number(given, "darkness", -100, 100, &darkness) || !number(given, "sharpen", 0, 500, &sharpen)
                || !number(given, "despeckle", 0, 10000, &despeckle))
                return bad(form);
            o.whitePoint = int(white);
            o.blackPoint = std::min(int(black), int(white) - 1);
            o.darkness = int(darkness);
            o.sharpen = int(sharpen);
            o.despeckle = int(despeckle);
            o.binarise = given.contains(QStringLiteral("binarise"));
            r = scan::cleanScans(doc, to, o);
        } else if (what == QLatin1String("colours") && rest.isEmpty()) {
            r = scan::separateColourLinesInDocument(doc, to, {});
        } else
            return bad(form);
        return r.applied ? Reply { QStringLiteral("ok %1 drawings").arg(r.done) } : bad(r.message);
    }

    QVector<Uid> layerList(const Document &doc, const QString &text)
    {
        QVector<Uid> out;
        for (const QString &one : text.split(QLatin1Char(','))) {
            const Uid uid = ids::find(doc, one);
            if (!uid || !doc.layer(uid))
                return {};
            out << uid;
        }
        return out;
    }
}

bool isArtOperation(const QString &verb)
{
    static const QSet<QString> verbs { "filter", "colours", "trace", "tracelines", "inbetween", "align",
        "distribute", "canvas", "resolution", "cel", "repeat", "clean", "autocolour", "autolines", "matchlines",
        "corrections", "flatten" };
    return verbs.contains(verb);
}

Reply artOperation(const AppContext &ctx, const QString &line)
{
    Document &doc = *ctx.doc;
    const QStringList words = line.simplified().split(QLatin1Char(' '));
    const QString &op = words.first();
    const Scene &scene = doc.scene();
    if (op == QLatin1String("filter"))
        return filter(doc, words);
    if (op == QLatin1String("colours"))
        return colours(doc, words);
    if (op == QLatin1String("trace"))
        return traceArt(doc, words);
    if (op == QLatin1String("tracelines")) {
        tracelines::ConvertOptions o;
        for (const QString &w : words.mid(1)) {
            if (w == QLatin1String("all"))
                o.allDrawings = true;
            else if (w == QLatin1String("hide"))
                o.hideTraceLayer = true;
            else
                return bad(QStringLiteral("tracelines [all] [hide]: colour trace lines become paint boundaries"));
        }
        const int made = tracelines::convertTraceLines(&doc, doc.currentLayerUid(), o);
        return made > 0 ? Reply { QStringLiteral("ok %1 lines").arg(made) }
                        : bad(QStringLiteral("the current layer has no colour trace lines to convert"));
    }
    if (op == QLatin1String("inbetween")) {
        inbetween::Options o;
        static const QStringList eases { "even", "in", "out", "both" };
        bool ok = true;
        if (words.size() > 1)
            o.step = words[1].toInt(&ok);
        const int ease = words.size() > 2 ? eases.indexOf(words[2]) : 0;
        if (!ok || o.step < 1 || o.step > 24 || ease < 0 || words.size() > 3)
            return bad(QStringLiteral("inbetween [STEP 1..24] [even|in|out|both], on the frame of the first key drawing"));
        o.ease = geom::Ease(ease);
        QString error;
        const int made = inbetween::make(doc, doc.currentLayerUid(), doc.currentFrame(), o, &error);
        return made > 0 ? Reply { QStringLiteral("ok %1 in-betweens").arg(made) } : bad(error);
    }
    if (op == QLatin1String("align")) {
        static const QStringList how { "left", "centre", "right", "top", "middle", "bottom" };
        const int at = how.indexOf(words.value(1));
        const QVector<Uid> layers = words.size() > 2 ? layerList(doc, words[2]) : QVector<Uid> { doc.currentLayerUid() };
        if (at < 0 || words.size() > 3 || layers.isEmpty())
            return bad(QStringLiteral("align left|centre|right|top|middle|bottom [L3,L4] (ids of wp_get layers); one layer alone goes to the page"));
        // Inside a script's one step the history does not grow: ask the document.
        const quint64 before = doc.editSerial();
        comic::align(doc, layers, comic::Align(at));
        return doc.editSerial() != before ? Reply { QStringLiteral("ok") }
                                          : bad(QStringLiteral("nothing moved: there is nothing to see on these layers here"));
    }
    if (op == QLatin1String("distribute")) {
        const QString way = words.value(1);
        const QVector<Uid> layers = layerList(doc, words.value(2));
        if (words.size() != 3 || layers.size() < 3 || (way != QLatin1String("across") && way != QLatin1String("down")))
            return bad(QStringLiteral("distribute across|down L3,L4,L5: three or more ids of wp_get layers"));
        const quint64 before = doc.editSerial();
        comic::distribute(doc, layers, way == QLatin1String("across"));
        return doc.editSerial() != before ? Reply { QStringLiteral("ok") } : bad(QStringLiteral("nothing moved"));
    }
    if (op == QLatin1String("canvas")) {
        const QString form = QStringLiteral("canvas W H [top|bottom|left|right|top-left|...] | canvas crop (to the selection) | canvas turn left|right|half | canvas mirror across|down");
        const QString first = words.value(1);
        if (first == QLatin1String("crop") && words.size() == 2) {
            const QString error = canvasSize::crop(doc);
            return error.isEmpty() ? Reply { QStringLiteral("ok %1x%2").arg(scene.width).arg(scene.height) } : bad(error);
        }
        if (first == QLatin1String("turn") || first == QLatin1String("mirror")) {
            const QStringList ways = first == QLatin1String("turn") ? QStringList { "right", "left", "half" }
                                                                    : QStringList { "across", "down" };
            const int way = ways.indexOf(words.value(2));
            if (way < 0 || words.size() != 3)
                return bad(form);
            comic::turnCanvas(doc, comic::Turn((first == QLatin1String("turn") ? 0 : 3) + way));
            return { QStringLiteral("ok %1x%2").arg(doc.scene().width).arg(doc.scene().height) };
        }
        bool okW = false, okH = false;
        const int w = first.toInt(&okW), h = words.value(2).toInt(&okH);
        QPointF anchor(0.5, 0.5);
        const QString at = words.value(3);
        if (at.startsWith(QLatin1String("top")))
            anchor.setY(0);
        if (at.startsWith(QLatin1String("bottom")))
            anchor.setY(1);
        if (at.endsWith(QLatin1String("left")))
            anchor.setX(0);
        if (at.endsWith(QLatin1String("right")))
            anchor.setX(1);
        static const QSet<QString> anchors { "", "centre", "top", "bottom", "left", "right", "top-left",
            "top-right", "bottom-left", "bottom-right" };
        if (!okW || !okH || words.size() > 4 || !anchors.contains(at) || w < 16 || h < 16 || w > 16384 || h > 16384)
            return bad(form + QStringLiteral("; 16..16384"));
        const QString error = canvasSize::resize(doc, QSize(w, h), anchor);
        return error.isEmpty() ? Reply { QStringLiteral("ok %1x%2").arg(w).arg(h) } : bad(error);
    }
    if (op == QLatin1String("resolution")) {
        bool ok = false;
        const int w = words.value(1).toInt(&ok);
        if (!ok || words.size() != 2 || w < 16 || w > 16384)
            return bad(QStringLiteral("resolution WIDTH 16..16384: the whole project is scaled"));
        const QString error = canvasSize::resample(doc, w);
        return error.isEmpty() ? Reply { QStringLiteral("ok %1x%2").arg(doc.scene().width).arg(doc.scene().height) }
                               : bad(error);
    }
    if (op == QLatin1String("clean"))
        return clean(doc, words);
    if (op == QLatin1String("autocolour") || op == QLatin1String("autolines")) {
        auto to = fillops::ApplyTo::Current;
        autopaintlines::Options lines;
        for (const QString &w : words.mid(1)) {
            if (w == QLatin1String("all"))
                to = fillops::ApplyTo::AllDrawings;
            else if (op == QLatin1String("autolines") && w == QLatin1String("darker"))
                lines.pickRule = autopaintlines::PickRule::Darker;
            else if (op == QLatin1String("autolines") && w == QLatin1String("lighter"))
                lines.pickRule = autopaintlines::PickRule::Lighter;
            else if (op == QLatin1String("autolines") && w == QLatin1String("ink"))
                lines.targetLines = autopaintlines::TargetLines::AllLines;
            else
                return bad(QStringLiteral("autocolour [all] | autolines [all] [ink] [darker|lighter]: coloured lines "
                                          "take the colour beside them, ink: black ones too"));
        }
        if (op == QLatin1String("autocolour")) {
            const auto r = autocolour::autoColour(doc, to);
            return r.applied ? Reply { QStringLiteral("ok %1 areas in %2 drawings, %3 left").arg(r.filled).arg(r.drawings).arg(r.left) }
                             : bad(r.message);
        }
        lines.applyTo = to;
        const autopaintlines::Result r = autopaintlines::autoPaintLines(doc, lines);
        return r.applied ? Reply { QStringLiteral("ok %1 lines in %2 drawings").arg(r.strokesRepainted).arg(r.drawingsUpdated) }
                         : bad(r.error.isEmpty() ? r.message : r.error);
    }
    if (op == QLatin1String("matchlines")) {
        matchlines::Options o;
        o.sourceLayer = ids::find(doc, words.value(1));
        o.targetLayer = ids::find(doc, words.value(2));
        if (words.value(3) == QLatin1String("all"))
            o.scope = matchlines::Scope::AllFrames;
        if (!doc.layer(o.sourceLayer) || !doc.layer(o.targetLayer) || words.size() > 4
            || (words.size() == 4 && o.scope != matchlines::Scope::AllFrames))
            return bad(QStringLiteral("matchlines CORRECTION CEL [all]: two layer ids of wp_get layers"));
        const matchlines::Result r = matchlines::mergeCorrectionLines(doc, o);
        return r.applied ? Reply { QStringLiteral("ok %1 drawings").arg(r.drawingsUpdated) }
                         : bad(r.error.isEmpty() ? r.message : r.error);
    }
    if (op == QLatin1String("corrections")) {
        const QString who = line.simplified().section(QLatin1Char(' '), 1);
        if (who.isEmpty())
            return bad(QStringLiteral("corrections AUTHOR|all shows only that author's. Authors: %1")
                    .arg(corrections::authors(scene).join(QLatin1String(", "))));
        if (who == QLatin1String("all"))
            corrections::setVisible(doc, true);
        else if (!corrections::authors(scene).contains(who))
            return bad(QStringLiteral("no author \"%1\". There are: %2").arg(who.left(40), corrections::authors(scene).join(QLatin1String(", "))));
        else
            corrections::showOnlyAuthor(doc, who);
        return { QStringLiteral("ok") };
    }
    if (op == QLatin1String("flatten")) {
        // Without the question that the menu asks; it is one undo step.
        const QString error = merge::flatten(doc, {});
        return error.isEmpty() ? Reply { QStringLiteral("ok") } : bad(error);
    }
    const Layer *layer = doc.currentLayer();
    if (!layer || !layer->isDrawingLayer() || layer->isEffectivelyLocked())
        return bad(QStringLiteral("%1 needs an unlocked drawing layer: ly ID").arg(op));
    if (op == QLatin1String("cel")) {
        const QString from = words.value(1), to = words.value(2);
        if (words.size() != 3 || !layer->drawings.count(from) || layer->drawings.count(to) || to.size() > 32)
            return bad(QStringLiteral("cel NAME NEWNAME renames a drawing; NEWNAME must be free"));
        doc.renameDrawing(layer->uid, from, to);
        return { QStringLiteral("ok") };
    }
    bool okFrom = false, okTo = false, okTimes = false;
    const int from = words.value(1).toInt(&okFrom), to = words.value(2).toInt(&okTo), times = words.value(3).toInt(&okTimes);
    const bool swing = words.value(4) == QLatin1String("swing");
    if (!okFrom || !okTo || !okTimes || from < 1 || to < from || to > scene.frameCount || times < 1 || times > 1000
        || words.size() > 5 || (words.size() == 5 && !swing))
        return bad(QStringLiteral("repeat FROM TO TIMES [swing]: exposes frames FROM..TO again after TO"));
    doc.createCycle(layer->uid, from - 1, to - 1, times, swing);
    return { QStringLiteral("ok") };
}

QString artHelp()
{
    return QStringLiteral(
        "On the current drawing (ly ID, fr N first). Painted art (ras): filter %1 [radius= amount= strength= "
        "threshold=...], filter map 0 #000 1 #fff; colours clear #fff (that colour becomes clear), colours shade "
        "[angle=-45 steps=2 soft], colours like NAME.png [strength=0..1 replace]; trace [all] makes lines and fills "
        "from it. inbetween [2] [even|in|out|both] fills between this frame's key and the next; cel 1 A renames a "
        "drawing; repeat FROM TO TIMES [swing] exposes them again; tracelines. Layers: align left|centre|right|top|"
        "middle|bottom [L3,L4], distribute across|down L3,L4,L5. Page: canvas W H [top-left...], canvas crop, "
        "canvas turn left|right|half, canvas mirror across|down, resolution WIDTH (scales everything). Scans and "
        "lines: clean dust 4|gaps 64|white|scan|pegs|colours [all], autocolour [all] (gives in-betweens the colours of their keys: run drawing.markInBetween on them), "
        "autolines [all] [ink], flatten, "
        "matchlines CORRECTION CEL, corrections AUTHOR|all. Lines by id: simplify ID [px], restyle ID br=NAME "
        "width=px, modify ID boil= grain= dash= gap= draw=.")
        .arg(kFilters);
}

} // namespace wp::agent
