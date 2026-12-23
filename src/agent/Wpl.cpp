#include "agent/Wpl.h"

#include "agent/Journal.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "tools/drawing/PencilTool.h"

#include <QElapsedTimer>
#include <QRegularExpression>
#include <QSet>
#include <QThread>

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

namespace wp::agent {
namespace {

    struct Path {
        QVector<QPoint> points;
        QVector<int> pressure;
        QColor ink;
        double width = 3;
        bool cubic = false;
        int fill = 0;
        int duration = 0;
    };
    struct Frame {
        int number; // zero-based
        QVector<Path> paths;
    };

    struct Plan {
        bool live = false;
        QVector<Frame> frames;
        Uid layer = 0;
        QString newLayer;
        int length = 0;
        int grid = 1000;
        int strokes = 0;
        int samples = 0;
    };

    // poseOnly: the script is a stored pose, so the editor's state does not matter.
    QString parse(Document &doc, const QString &script, Plan &plan,
        const QMap<QString, QString> *library, bool poseOnly = false)
    {
        if (script.size() > 65536)
            return "E0 script>64K";
        plan.layer = doc.currentLayerUid();
        plan.length = doc.scene().frameCount;
        plan.frames.append(Frame { doc.currentFrame(), { } });
        Path style;
        bool layerChosen = false;
        qint64 bitmapPixels = 0;
        int inCel = 0;
        QMap<QString, Plan> poses; // Parsed once however many lines use them
        const auto lines = script.split('\n');
        int line = 0;
        auto error = [&](QString reason) { return QString("E%1 %2").arg(line).arg(reason); };
        auto add = [&](Path path) -> QString {
            const int frame = plan.frames.last().number;
            if (frame < 0 || frame >= plan.length)
                return error("frame");
            if (++inCel > 512)
                return error("split large cel");
            if (plan.newLayer.isEmpty()) {
                const auto *layer = doc.layer(plan.layer);
                if (!layer || !layer->isDrawingLayer() || layer->isEffectivelyLocked()
                    || !layer->isEffectivelyVisible() || layer->selectionStore || layer->lockAlpha
                    || !layer->fileSource.isEmpty()
                    || layer->playback.mode != CelPlayback::Mode::Normal)
                    return error("layer unavailable");
                // Looks through every frame: once per cel, not per stroke.
                if (inCel == 1) {
                    const auto name = layer->exposure.value(frame);
                    if (!name.isEmpty()
                        && (!layer->findDrawing(name) || layer->exposure.count(name) > 1))
                        return error("held or missing cel");
                }
                if (layer->artMode[int(ArtLayer::Line)] == ArtMode::Bitmap) {
                    if (path.fill)
                        return error("vector fills require vector layer");
                    // Each stroke works on a copy of the whole bitmap. Keep one
                    // batch well under a second (about 190 strokes in full HD).
                    bitmapPixels += qint64(doc.scene().width) * doc.scene().height;
                    if (bitmapPixels > 400000000)
                        return error("split raster batch or use ly+");
                }
                if (!layer->worldTransform(frame).isInvertible())
                    return error("singular layer");
            }
            for (const QPoint &p : std::as_const(path.points))
                if (p.x() < 0 || p.x() > plan.grid || p.y() < 0 || p.y() > plan.grid)
                    return error("outside grid");
            const int count = int(path.points.size());
            plan.samples += path.cubic ? 1 + 24 * ((count - 1) / 3) : count;
            if (++plan.strokes > 4096 || plan.samples > 32768)
                return error("batch limit");
            plan.frames.last().paths.append(std::move(path));
            return { };
        };

        for (const QString &raw : lines) {
            ++line;
            const QString str = raw.simplified();
            if (str.isEmpty())
                continue;
            auto words = str.split(' ');
            const auto op = words.takeFirst();
            if (op == "ly+" || op == "ly") {
                if (layerChosen || plan.strokes || words.isEmpty())
                    return error("choose one layer first");
                layerChosen = true;
                if (op == "ly+") {
                    plan.newLayer = words.join(' ');
                    if (plan.newLayer.size() > 80)
                        return error("layer name");
                } else {
                    bool ok;
                    plan.layer = words.first().toULongLong(&ok);
                    if (!ok || words.size() != 1 || !doc.layer(plan.layer))
                        return error("layer id");
                }
                continue;
            }
            if (op == "live" && words.isEmpty() && !plan.strokes) {
                plan.live = true;
                continue;
            }
            if (op == "t" && words.size() == 1 && !plan.frames.last().paths.isEmpty()) {
                int duration = words.first().toInt();
                if (duration < 1 || duration > 60000)
                    return error("duration 1..60000 ms");
                plan.frames.last().paths.last().duration = duration;
                continue;
            }
            if (op == "col") {
                static const QRegularExpression rgb("^#[0-9a-fA-F]{6}$");
                if (words.size() != 1 || !rgb.match(words.first()).hasMatch())
                    return error("#RRGGBB");
                style.ink = QColor(words.first());
                continue;
            }
            if (op == "sz") {
                bool ok;
                style.width = words.value(0).toDouble(&ok);
                if (!ok || words.size() != 1 || !std::isfinite(style.width) || style.width < .5
                    || style.width > 300)
                    return error("size .5..300");
                continue;
            }
            if ((op == "use" || op == "cycle" || op == "tween") && library) {
                // Every generated path goes through the ordinary frame checks.
                const bool use = op == "use", tween = op == "tween";
                if ((use && words.size() != 3 && words.size() != 4)
                    || (!use && words.size() != (tween ? 7 : 6)))
                    return error("pose arguments");
                auto tokenList = words.takeFirst();
                if (op == "cycle" && library->contains(":" + tokenList))
                    tokenList = library->value(":" + tokenList);
                const auto names = tokenList.split(',');
                if (names.isEmpty() || names.size() > 128 || ((use || tween) && names.size() != 1))
                    return error("pose names");
                const auto target = tween ? words.takeFirst() : QString();
                QVector<int> args;
                for (auto token : words) {
                    bool ok;
                    int x = token.toInt(&ok);
                    if (!ok || x < -100000 || x > 100000)
                        return error("pose argument");
                    args << x;
                }
                int repeat = use ? 1 : args.takeFirst();
                int scale = use ? args.value(2, 100) : 100;
                if (repeat < 1 || repeat > 720 || (tween && repeat < 2) || scale < 1
                    || scale > 1000)
                    return error("count/scale");
                QStringList wanted = names;
                if (tween)
                    wanted << target;
                for (const auto &name : wanted) {
                    if (!poses.contains(name)) {
                        if (!library->contains(name))
                            return error("unknown pose " + name.left(32));
                        Plan pose;
                        const auto issue
                            = parse(doc, "ly+ pose\n" + library->value(name), pose, nullptr, true);
                        if (!issue.isEmpty())
                            return error("pose " + name.left(32) + ": " + issue);
                        poses.insert(name, std::move(pose));
                    }
                    const Plan &pose = poses[name];
                    if (pose.grid != plan.grid || pose.frames.size() != 1)
                        return error("pose/grid");
                }
                for (int i = 0; i < repeat; ++i) {
                    if (i) {
                        plan.frames.append(Frame { plan.frames.last().number + 1, { } });
                        inCel = 0;
                    }
                    auto paths = poses[names[i % names.size()]].frames.first().paths;
                    const auto dest = tween ? poses[target].frames.first().paths : QVector<Path>();
                    if (tween && dest.size() != paths.size())
                        return error("pose topology");
                    const double t = tween ? double(i) / (repeat - 1) : 0;
                    const double u = t * t * (3 - 2 * t);
                    for (int j = 0; j < paths.size(); ++j) {
                        auto &path = paths[j];
                        if (tween
                            && (path.points.size() != dest[j].points.size()
                                || path.cubic != dest[j].cubic || path.fill != dest[j].fill
                                || path.ink != dest[j].ink))
                            return error("pose topology");
                        for (int k = 0; k < path.points.size(); ++k) {
                            QPointF p = path.points[k];
                            if (tween) {
                                p += (QPointF(dest[j].points[k]) - p) * u;
                                path.pressure[k]
                                    = qRound((1 - u) * path.pressure[k] + u * dest[j].pressure[k]);
                            }
                            path.points[k] = (p * (scale / 100.)).toPoint()
                                + QPoint(
                                    args[0] + (use ? 0 : i * args[2]), args[1] + i * args.value(3));
                        }
                        if (tween)
                            path.width += (dest[j].width - path.width) * u;
                        path.width = std::clamp(path.width * scale / 100., .5, 300.);
                        if (auto err = add(std::move(path)); !err.isEmpty())
                            return err;
                    }
                }
                continue;
            }
            QStringList tracks;
            if (op == "T") {
                const int separator = int(words.indexOf(":"));
                if (separator < 3 || separator > 34)
                    return error("T dx dy channels : samples");
                tracks = words.mid(2, separator - 2);
                words = words.mid(0, 2) + words.mid(separator + 1);
            }
            QVector<int> v;
            for (const auto &word : words) {
                bool ok;
                const int x = word.toInt(&ok);
                if (!ok || x < -100000 || x > 100000)
                    return error("integer");
                v.append(x);
            }
            if (op == "grid") {
                if (plan.strokes || v.size() != 1 || v[0] < 1 || v[0] > 100000)
                    return error("grid first");
                plan.grid = v[0];
            } else if (op == "len") {
                if (plan.strokes || v.size() != 1 || v[0] < plan.length || v[0] > 10000)
                    return error("len only extends");
                plan.length = v[0];
            } else if (op == "fr" || op == "+") {
                if (v.size() != (op == "fr" ? 1 : 0))
                    return error("fr N or +");
                const int frame = op == "+" ? plan.frames.last().number + 1 : v[0] - 1;
                if (frame < 0 || frame >= plan.length)
                    return error("frame");
                plan.frames.append(Frame { frame, { } });
                inCel = 0;
            } else if (op == ">" || op == "*" || op == "@" || op == "T") {
                // Redraw every path into the next cel. Deltas can move individual
                // control points, including cubic handles, without resending ink.
                int repeat = op == "*" ? (v.isEmpty() ? 0 : v.takeFirst()) : 1;
                if (op == "T") {
                    if ((v.size() - 2) % tracks.size())
                        return error("incomplete frame samples");
                    repeat = int((v.size() - 2) / tracks.size());
                }
                if (repeat < 1 || repeat > 720 || plan.frames.last().paths.isEmpty())
                    return error("previous paths and count 1..720 required");
                int coords = 0;
                for (const auto &path : std::as_const(plan.frames.last().paths))
                    coords += 2 * int(path.points.size());
                QVector<QVector<int>> channels;
                if (op == "T") {
                    // Each numeric column supplies one explicit sample per new frame.
                    // Resolve point addresses once, even for long runs of frames.
                    for (const auto &track : tracks) {
                        const int axis = track.startsWith('x') ? 0 : track.startsWith('y') ? 1 : -1;
                        if (axis < 0)
                            return error("track axis");
                        QVector<int> offsets;
                        if (track.size() == 1) {
                            for (int n = axis; n < coords; n += 2)
                                offsets.append(n);
                        } else {
                            int previous = 0;
                            for (const auto &token : track.mid(1).split(',')) {
                                const int n = token.toInt();
                                if (n <= previous || n > coords / 2)
                                    return error("track indices must increase");
                                offsets.append(2 * (n - 1) + axis);
                                previous = n;
                            }
                        }
                        channels.append(std::move(offsets));
                    }
                } else if (op == "@") {
                    // Global motion, followed by sparse corrections to selected vertices.
                    if (v.size() < 5 || (v.size() - 2) % 3)
                        return error("@ dx dy (index dx dy)+");
                    QVector<int> expanded(coords);
                    for (int i = 0; i < coords; ++i)
                        expanded[i] = v[i % 2];
                    for (int i = 2; i < v.size(); i += 3) {
                        const int offset = (v[i] - 1) * 2;
                        if (offset < 0 || offset >= coords)
                            return error("point index");
                        expanded[offset] = v[0] + v[i + 1];
                        expanded[offset + 1] = v[1] + v[i + 2];
                    }
                    v = std::move(expanded);
                } else if (v.size() != 2 && v.size() != coords) {
                    return error("dx dy or one pair per point");
                }
                for (int i = 0; i < repeat; ++i) {
                    QVector<int> delta = v;
                    if (!channels.isEmpty()) {
                        delta = QVector<int>(coords);
                        for (int j = 0; j < coords; ++j)
                            delta[j] = v[j % 2];
                        for (int j = 0; j < channels.size(); ++j) {
                            const int sample = v[2 + i * channels.size() + j];
                            for (int offset : std::as_const(channels[j]))
                                delta[offset] += sample;
                        }
                    }
                    auto previous = plan.frames.last().paths;
                    plan.frames.append(Frame { plan.frames.last().number + 1, { } });
                    inCel = 0;
                    int k = 0;
                    for (auto &path : previous) {
                        for (auto &p : path.points) {
                            p += QPoint(delta[k], delta[k + 1]);
                            if (delta.size() > 2)
                                k += 2;
                        }
                        if (auto err = add(std::move(path)); !err.isEmpty())
                            return err;
                    }
                }
            } else if (op == "S" || op == "s" || op == "P" || op == "C" || op == "F" || op == "O") {
                Path path = style;
                path.cubic = op == "C";
                path.fill = op == "F" ? 1 : op == "O" ? 2 : 0;
                if ((path.fill == 1 && v.size() < 6) || (path.fill == 2 && v.size() != 4))
                    return error("polygon or ellipse bounds");
                const int stride = (op == "P" || path.fill) ? 2 : 3;
                if (v.isEmpty()
                    || (path.cubic ? v.size() < 10 || (v.size() - 3) % 7 : v.size() % stride != 0))
                    return error("point arity");
                for (int i = 0; i < v.size();) {
                    QPoint p(v[i], v[i + 1]);
                    i += 2;
                    if (op == "s" && !path.points.isEmpty())
                        p += path.points.last();
                    if (p.x() < 0 || p.x() > plan.grid || p.y() < 0 || p.y() > plan.grid)
                        return error("outside grid");
                    const int pressure
                        = (op == "P" || path.fill || (path.cubic && path.points.size() % 3))
                        ? 9
                        : v[i++];
                    if (pressure < 0 || pressure > 9)
                        return error("pressure 0..9");
                    path.points.append(p);
                    path.pressure.append(pressure);
                }
                if (auto err = add(std::move(path)); !err.isEmpty())
                    return err;
            } else {
                return error("unknown verb");
            }
        }
        if (!plan.strokes)
            return error("no strokes");
        if (!poseOnly && (!doc.selection().isEmpty() || doc.editingMask() || doc.currentSubLayer()))
            return error("exit selection/mask/sub-layer editing");
        return { };
    }

    void paint(PencilTool &pen, const Path &path, const QTransform &toStage)
    {
        pen.settings().size = path.width;
        ToolEvent event;
        event.isTablet = true;
        const int last = path.cubic ? 24 * ((path.points.size() - 1) / 3) : path.points.size() - 1;
        int sample = 0;
        auto point = [&](QPointF p, double pressure) {
            event.timestampMs
                = path.duration && last ? qint64(path.duration) * sample / last : 8 * sample;
            event.stagePos = toStage.map(p);
            event.viewPos = pen.canvas() ? pen.canvas()->mapToView(event.stagePos) : event.stagePos;
            event.rawPressure = event.pressure = float(pressure / 9);
            if (!sample++)
                wp::agent::Journal::dispatch(&pen, &Tool::press, event);
            else
                wp::agent::Journal::dispatch(&pen, &Tool::move, event);
        };
        const auto &p = path.points;
        point(p.first(), path.pressure.first());
        if (path.cubic) {
            for (int i = 0; i + 3 < p.size(); i += 3) {
                for (int j = 1; j <= 24; ++j) {
                    const double t = j / 24., u = 1 - t;
                    point(QPointF(p[i]) * (u * u * u) + QPointF(p[i + 1]) * (3 * u * u * t)
                            + QPointF(p[i + 2]) * (3 * u * t * t) + QPointF(p[i + 3]) * (t * t * t),
                        u * path.pressure[i] + t * path.pressure[i + 3]);
                }
            }
        } else {
            for (int i = 1; i < p.size(); ++i)
                point(p[i], path.pressure[i]);
        }
        event.timestampMs = path.duration ? path.duration : 8 * sample;
        event.buttons = Qt::NoButton;
        wp::agent::Journal::dispatch(&pen, &Tool::release, event);
    }

} // namespace

Reply draw(
    Document &doc, const QString &script, CanvasView *canvas, QMap<QString, QString> *library)
{
    Q_ASSERT(QThread::currentThread() == doc.thread());
    Plan plan;
    // Materialize a variant once. No recursive references, and changing the
    // original later cannot change a previously validated pose.
    if (library && script.startsWith("vary ")) {
        const auto args = script.simplified().split(' ');
        if (script.size() > 65536 || args.size() < 4 || !library->contains(args[2])
            || args[2].startsWith(':'))
            return { "vary NAME BASE y1,2=delta ...", true };
        auto body = library->value(args[2]).split('\n');
        QVector<QPair<int, int>> points;
        QVector<QStringList> lines;
        for (const auto &line : body) {
            auto words = line.simplified().split(' ');
            const auto op = words.first();
            if (op == "s")
                return { "vary needs absolute points", true };
            if (op == "F" || op == "O" || op == "P" || op == "S" || op == "C") {
                int index = 1;
                int point = 0;
                while (index < words.size()) {
                    points.append({ int(lines.size()), index });
                    index += (op == "S" || (op == "C" && point % 3 == 0)) ? 3 : 2;
                    ++point;
                }
            }
            lines.append(words);
        }
        QSet<int> used;
        for (const auto &entry : args.mid(3)) {
            const auto parts = entry.split('=');
            const int axis = entry.startsWith('x') ? 0 : entry.startsWith('y') ? 1 : -1;
            bool ok;
            int delta = parts.value(1).toInt(&ok);
            if (!ok || axis < 0 || parts.size() != 2 || delta < -100000 || delta > 100000)
                return { "vary channel", true };
            for (auto token : parts.first().mid(1).split(',')) {
                int i = token.toInt();
                if (i < 1 || i > points.size() || used.contains(2 * i + axis))
                    return { "vary index", true };
                used.insert(2 * i + axis);
                auto [line, col] = points.at(i - 1);
                auto &value = lines[line][col + axis];
                value = QString::number(value.toInt() + delta);
            }
        }
        for (int i = 0; i < body.size(); ++i)
            body[i] = lines[i].join(' ');
        return draw(doc, "def " + args[1] + "\n" + body.join('\n'), canvas, library);
    }
    if (library && script.startsWith("seq ")) {
        const auto args = script.simplified().split(' ');
        static const QRegularExpression identifier("^[a-zA-Z0-9_-]{1,32}$");
        if (args.size() != 3 || !identifier.match(args[1]).hasMatch() || args[2].size() > 4224
            || (library->size() >= 128 && !library->contains(":" + args[1])))
            return { "sequence name/limit", true };
        auto names = args[2].split(',');
        if (names.size() > 128)
            return { "sequence limit", true };
        for (const auto &name : names)
            if (!identifier.match(name).hasMatch() || !library->contains(name))
                return { "unknown pose", true };
        library->insert(":" + args[1], args[2]);
        return { "ok " + args[1] };
    }
    if (library && script.startsWith("def ")) {
        const auto name = script.section('\n', 0, 0).mid(4).trimmed();
        const auto body = script.section('\n', 1);
        static const QRegularExpression identifier("^[a-zA-Z0-9_-]{1,32}$");
        if (script.size() > 65536 || !identifier.match(name).hasMatch()
            || (library->size() >= 128 && !library->contains(name)))
            return { "pose name/limit", true };
        const QStringList allowed = { "P", "S", "s", "C", "F", "O", "grid", "col", "sz", "t" };
        for (auto line : body.split('\n')) {
            line = line.simplified();
            if (!line.isEmpty() && !allowed.contains(line.section(' ', 0, 0)))
                return { "pose path expected", true };
        }
        if (auto issue = parse(doc, "ly+ pose\n" + body, plan, nullptr, true); !issue.isEmpty())
            return { issue, true };
        if (plan.strokes > 512)
            return { "pose too large", true };
        library->insert(name, body);
        return { "ok " + name };
    }
    if (const auto error = parse(doc, script, plan, library); !error.isEmpty())
        return { error, true };

    PencilTool pen;
    pen.setContext(&doc, canvas, nullptr);
    pen.settings().stabilizerMode = 0;
    pen.settings().lineBuilding = false;
    pen.settings().smoothing = 0;
    pen.setGridSnap(false);
    const auto label = QObject::tr("MCP drawing");
    doc.beginMacro(label);
    const Scene &scene = doc.scene();
    if (plan.length != scene.frameCount)
        doc.setSceneSettings(
            scene.width, scene.height, scene.fps, plan.length, scene.backgroundColor);
    if (!plan.newLayer.isEmpty()) {
        auto layer
            = std::make_unique<Layer>(LayerType::Drawing, scene.uniqueLayerName(plan.newLayer));
        layer->exposure.resize(scene.frameCount);
        layer->artMode[int(ArtLayer::Line)] = ArtMode::Vector;
        plan.layer = doc.insertLayer(std::move(layer), doc.rootLayer()->uid, 0, label)->uid;
    }
    doc.setCurrentLayer(plan.layer);
    doc.setCurrentArtLayer(ArtLayer::Line);
    const auto original = doc.currentColor();
    QElapsedTimer refresh;
    refresh.start();
    // Show progress, but spend at most a fifth of the time on it: one repaint
    // of a heavy scene can take longer than hundreds of strokes.
    qint64 nextRepaint = 16;
    for (const auto &frame : std::as_const(plan.frames)) {
        if (frame.paths.isEmpty())
            continue;
        doc.setCurrentFrame(frame.number);
        // Never let the desktop's Extend on Draw preference modify a previous cel.
        if (!doc.currentDrawing()) {
            auto *layer = doc.layer(plan.layer);
            Drawing cel;
            cel.name = layer->nextDrawingName();
            while (layer->exposure.contains(cel.name) || layer->findDrawing(cel.name))
                cel.name += QLatin1Char('_');
            doc.setDrawing(plan.layer, cel, label);
            doc.exposeDrawing(plan.layer, frame.number, frame.number, cel.name);
        }
        // One undo step for the whole cel, however many strokes it gets.
        const DrawingBatch batch(doc, plan.layer, doc.currentDrawing()->name, label);
        const auto toStage = QTransform::fromScale(
                                 double(scene.width) / plan.grid, double(scene.height) / plan.grid)
            * scene.cameraToOutput(frame.number).inverted();
        // For pure vector fills there are no pen events. Avoid retaining an
        // undo copy of every intermediate polygon list on a complex cel.
        const bool combine = !plan.live && !Journal::active(&doc)
            && std::all_of(frame.paths.cbegin(), frame.paths.cend(),
                [](const Path &p) { return p.fill != 0; });
        Drawing combined;
        if (combine)
            combined = *doc.currentDrawing();
        for (const auto &path : frame.paths) {
            ColorId ink = original;
            if (path.ink.isValid()) {
                ink = scene.palettes.findColor(path.ink);
                if (!ink)
                    doc.modifyPalettes(label, [&](PaletteList &list) {
                        if (list.isEmpty())
                            list.palettes.append(Palette::createDefault());
                        ink = list.palettes.first().addSolid(path.ink.name(), path.ink);
                    });
            }
            if (!combine)
                doc.setCurrentColor(ink);
            if (path.fill) {
                QPainterPath outline;
                if (path.fill == 2)
                    outline.addEllipse(
                        QRectF(path.points.first(), path.points.last()).normalized());
                else {
                    outline.moveTo(path.points.first());
                    for (int i = 1; i < path.points.size(); ++i)
                        outline.lineTo(path.points[i]);
                    outline.closeSubpath();
                }
                FillRegion fill;
                fill.uid = newUid();
                fill.color = ink;
                fill.path = (toStage * doc.currentLayer()->worldTransform(frame.number).inverted())
                                .map(outline);
                if (combine) {
                    combined.layer(ArtLayer::Line).fills.append(fill);
                    continue;
                }
                auto cel = *doc.currentDrawing();
                cel.layer(ArtLayer::Line).fills.append(fill);
                doc.setDrawing(plan.layer, cel, label);
                if (auto *j = Journal::active(&doc))
                    j->change("fill " + QString::number(fill.uid));
            } else
                paint(pen, path, toStage);
            if (canvas) {
                canvas->update();
                if ((plan.live || refresh.elapsed() >= nextRepaint) && canvas->isVisible()
                    && !canvas->window()->isMinimized()) {
                    refresh.restart();
                    canvas->repaint();
                    nextRepaint = std::max<qint64>(16, 5 * refresh.elapsed());
                }
            }
        }
        if (combine) {
            doc.setDrawing(plan.layer, combined, label);
            if (canvas)
                canvas->update();
        }
    }
    doc.setCurrentColor(original);
    doc.endMacro();
    return {
        QString("ok %1 L%2 F%3").arg(plan.strokes).arg(plan.layer).arg(doc.currentFrame() + 1)
    };
}

QString syntax()
{
    return "One line/op. live forces repaint each stroke; t ms after path. Optional ly+ name (new "
           "vector layer) or ly id; grid N (1000); "
           "len N extends; fr N (1-based); + next; sz pixels; col #RRGGBB; "
           "P x y ...; S x y pressure0-9 ...; s first absolute then dx dy pressure; "
           "C x y p (cx cy cx cy x y p)+; > dx dy redraw next cel (or one pair/point); "
           "@ dx dy (1-based point index dx dy)+ move next with extra point offsets; "
           "T dx dy channels : samples (e.g. T 1 0 y y2,5 : 0 3 1 -3 draws 2 more frames, "
           "adding 1 x, sample 1 to all y and sample 2 to points 2,5 per frame); "
           "* N dx dy repeat N times. One batch=one undo. Max 64K chars,4096 strokes,32768 "
           "samples.";
}

} // namespace wp::agent
