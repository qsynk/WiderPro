#include "agent/HybridOps.h"
#include "agent/NatureOps.h"
#include "agent/RigAgent.h"
#include "agent/Wpl.h"

#include "agent/Ids.h"
#include "agent/ArtOps.h"
#include "agent/Controls.h"
#include "agent/ProjectOps.h"
#include "agent/Journal.h"
#include "agent/Objects.h"
#include "agent/CameraOps.h"
#include "agent/ComicOps.h"
#include "agent/GuideAgent.h"
#include "agent/LetterOps.h"
#include "agent/PageOps.h"
#include "agent/SelectionAgent.h"
#include "agent/SoundOps.h"
#include "agent/SpaceOps.h"
#include "agent/SymbolAgent.h"
#include "agent/NodeOps.h"
#include "agent/PathText.h"
#include "canvas/CanvasView.h"
#include "core/BrushLibrary.h"
#include "core/Document.h"

#include "render/MachineMemory.h"
#include <QRegularExpression>
#include <QThread>

#include <algorithm>
#include <cmath>
#include <utility>

namespace wp::agent {
namespace {

    // Far above what anyone sends: a script is run in slices, as one undo step, and
    // what limits it is the memory of the machine.
    constexpr int kMaxScript = 8000000, kMaxMarks = 250000, kMaxSamples = 6000000;
    constexpr int kMaxPoses = 128, kMaxPoseMarks = 2048;

        QString tr(const char *text)
    {
        return QObject::tr(text);
    }

    bool numbers(const QStringList &words, QVector<double> *out)
    {
        out->reserve(words.size());
        for (const QString &w : words) {
            bool ok = false;
            const double v = w.toDouble(&ok);
            if (!ok || !std::isfinite(v) || std::abs(v) > 1e6)
                return false;
            *out << v;
        }
        return true;
    }

    bool isName(const QString &name)
    {
        static const QRegularExpression rule(QStringLiteral("^[a-zA-Z0-9_-]{1,32}$"));
        return rule.match(name).hasMatch();
    }

    // Every verb that is not a mark or a style belongs to one of these groups. The
    // reader and the drawer both go by this table, the first group that takes a
    // verb has it: a new group is one line here.
    struct OpContext {
        const AppContext &ctx;
        Document &doc;
        const QString &line;
        int frame;
        double grid;
        const QColor &ink;
        Memory &memory;
        QVector<Uid> *made;
    };
    enum class Read { Plain, Page, Layers, MayMakeLayers };
    struct Operations {
        bool (*takes)(const QString &verb, const QString &line);
        Reply (*run)(const OpContext &);
        bool opens; // The script's undo step before it
        bool asWritten = false;
        Read how = Read::Plain;
    };
#define WP_VERBS(test) [](const QString &verb, const QString &) { return test(verb); }
    const Operations *findOperations(const QString &verb, const QString &line)
    {
        static const Operations all[] = {
            { WP_VERBS(isPageOperation), [](const OpContext &c) { return pageOperation(c.ctx, c.line); }, true,
                false, Read::Page },
            { WP_VERBS(isComicOperation),
                [](const OpContext &c) { return comicOperation(c.ctx, c.line, c.grid, c.ink); }, true, false,
                Read::MayMakeLayers },
            { [](const QString &, const QString &l) { return isCameraOperation(l); },
                [](const OpContext &c) { return cameraOperation(c.ctx, c.line, c.frame); }, true },
            { WP_VERBS(isLetterOperation),
                [](const OpContext &c) { return letterOperation(c.ctx, c.line, c.grid, c.ink, c.made); }, true,
                true },
            { WP_VERBS(isSpaceOperation),
                [](const OpContext &c) { return spaceOperation(c.ctx, c.line, c.frame); }, true, true },
            { WP_VERBS(isNodeOperation), [](const OpContext &c) { return nodeOperation(c.ctx, c.line, c.frame); },
                true, true },
            { WP_VERBS(isSoundOperation), [](const OpContext &c) { return soundOperation(c.ctx, c.line); }, true },
            { WP_VERBS(isHybridOperation),
                [](const OpContext &c) { return hybridOperation(c.ctx, c.line, c.frame); }, true, true,
                Read::MayMakeLayers },
            { WP_VERBS(isNatureOperation),
                [](const OpContext &c) { return natureOperation(c.ctx, c.line); }, true, true },
            { WP_VERBS(isRigOperation),
                [](const OpContext &c) { return rigOperation(c.doc, c.line, c.frame, c.grid); }, true },
            { WP_VERBS(isSymbolOperation),
                [](const OpContext &c) { return symbolOperation(c.ctx, c.line, c.frame, c.grid); }, true, false,
                Read::Layers },
            { WP_VERBS(isGuideOperation),
                [](const OpContext &c) { return guideOperation(c.ctx, c.line, c.frame, c.grid); }, true },
            { WP_VERBS(isSelectionOperation),
                [](const OpContext &c) { return selectionOperation(c.ctx, c.line, c.frame, c.grid); }, true },
            { WP_VERBS(isArtOperation), [](const OpContext &c) { return artOperation(c.ctx, c.line); }, true, false,
                Read::Layers },
            { WP_VERBS(isProjectOperation),
                [](const OpContext &c) { return projectOperation(c.ctx, c.line, c.frame); }, true, false,
                Read::Layers },
            { WP_VERBS(isObjectOperation),
                [](const OpContext &c) { return editObjects(c.ctx, c.line, c.grid, c.memory, c.made); }, false },
            // A question between the edits: its answer comes back with theirs.
            { [](const QString &v, const QString &) { return v == QLatin1String("get"); },
                [](const OpContext &c) {
                    if (!c.memory.ask)
                        return Reply { QStringLiteral("get needs a connection: use wp_get"), true };
                    const Reply r = c.memory.ask(c.line.section(QLatin1Char(' '), 1));
                    return r.error ? r : Reply { QStringLiteral("ok ") + r.text };
                },
                false },
            { WP_VERBS(isScriptControl),
                [](const OpContext &c) {
                    return control(c.ctx, c.line).value_or(Reply { QStringLiteral("not possible in a script"), true });
                },
                false },
        };
        for (const Operations &group : all)
            if (group.takes(verb, line))
                return &group;
        return nullptr;
    }
#undef WP_VERBS
    const Operations &operationsFor(const QString &line)
    {
        return *findOperations(line.section(QLatin1Char(' '), 0, 0), line);
    }

    // The pen gesture of a line, for a recording.
    QVector<ToolEvent> penPath(const Mark &mark, const QTransform &toStage)
    {
        QVector<ToolEvent> events;
        ToolEvent event;
        event.isTablet = true;
        event.button = Qt::LeftButton;
        event.buttons = Qt::LeftButton;
        const bool curve = mark.kind == Mark::Kind::Curve;
        const auto &p = mark.points;
        const int last = std::max(1, mark.sampleCount() - 1);
        int sample = 0;
        const auto point = [&](const QPointF &at, double pressure) {
            event.timestampMs = mark.duration ? qint64(mark.duration) * sample / last : 8 * sample;
            event.stagePos = toStage.map(at);
            event.viewPos = event.stagePos;
            event.rawPressure = event.pressure = float(pressure);
            events.append(event);
            ++sample;
        };
        point(p.first(), mark.pressure.first());
        for (qsizetype i = 1; !curve && i < p.size(); ++i)
            point(p[i], mark.pressure[i]);
        for (qsizetype i = 0; curve && i + 3 < p.size(); i += 3)
            for (int j = 1; j <= 24; ++j) {
                const double t = j / 24., u = 1 - t;
                point(p[i] * (u * u * u) + p[i + 1] * (3 * u * u * t) + p[i + 2] * (3 * u * t * t)
                        + p[i + 3] * (t * t * t),
                    u * mark.pressure[i] + t * mark.pressure[i + 3]);
            }
        event.timestampMs = mark.duration ? mark.duration : 8 * sample;
        event.buttons = Qt::NoButton;
        events.append(event);
        return events;
    }

} // namespace

// ---- Reading -----------------------------------------------------------------------

Script::Script(const AppContext &ctx, const QString &text, Memory *memory)
    : m_ctx(ctx)
    , m_doc(*ctx.doc)
    , m_memory(memory ? memory : &m_own)
    , m_length(ctx.doc->scene().frameCount)
    , m_layer(ctx.doc->currentLayerUid())
    , m_frame(ctx.doc->currentFrame())
{
    Q_ASSERT(QThread::currentThread() == m_doc.thread());
    const QString error = read(text);
    if (!error.isEmpty()) {
        m_finished = true;
        m_reply = { QStringLiteral("E%1: %2").arg(m_line).arg(error), true };
    } else if (m_check) {
        m_finished = true;
        m_reply = { QStringLiteral("fine: %1 marks, %2 steps").arg(m_total).arg(m_steps.size()) };
    }
}

Script::Script(const AppContext &ctx, const QString &pose, QString *error)
    : m_ctx(ctx)
    , m_doc(*ctx.doc)
    , m_memory(&m_own)
    , m_pose(true)
    , m_length(1)
{
    m_line = 1; // After the line with its name
    const QString problem = read(pose);
    if (!problem.isEmpty())
        *error = QStringLiteral("E%1 %2").arg(m_line).arg(problem);
    m_finished = true;
}

std::optional<Mark> Script::readOne(
    const AppContext &ctx, double grid, const QString &line, QString *why)
{
    const Script reader(ctx, QStringLiteral("grid %1\n%2").arg(int(grid)).arg(line), why);
    if (!why->isEmpty() || reader.m_steps.isEmpty() || reader.m_steps.first().cels.isEmpty()
        || reader.m_steps.first().cels.first().marks.size() != 1)
        return {};
    return reader.m_steps.first().cels.first().marks.first();
}

Script::~Script()
{
    if (!m_finished)
        cancel(QStringLiteral("the connection closed"));
}

Script::Cel &Script::cel()
{
    if (m_steps.isEmpty() || !m_steps.last().operation.isEmpty() || m_steps.last().length)
        m_steps << Step { m_line, {}, {}, 0 };
    auto &cels = m_steps.last().cels;
    if (cels.isEmpty() || cels.last().layer != m_layer || cels.last().newLayer != m_newLayer
        || cels.last().frame != m_frame || cels.last().mask != m_mask || cels.last().art != m_art || (m_fresh && !cels.last().fresh)) {
        Cel c;
        c.layer = m_layer;
        c.newLayer = m_newLayer;
        c.frame = m_frame;
        // Another level of a drawing that was just begun is the same drawing.
        c.fresh = m_fresh
            && !(!cels.isEmpty() && cels.last().fresh && cels.last().layer == m_layer
                && cels.last().newLayer == m_newLayer && cels.last().frame == m_frame && cels.last().art != m_art);
        c.mask = m_mask;
        cels << c;
    }
    return cels.last();
}

void Script::nextCel(int frame)
{
    m_frame = frame;
    m_fresh = false;
    // The next marks start a new cel even when the frame is the same one.
    if (!m_steps.isEmpty() && !m_steps.last().cels.isEmpty() && !m_steps.last().cels.last().marks.isEmpty())
        m_steps.last().cels << Cel { m_layer, m_newLayer, m_frame, false, m_mask, {}, m_art };
}

const Layer *Script::readingLayer() const
{
    return m_newLayer < 0 ? m_doc.layer(m_layer) : nullptr;
}

QString Script::checkLayer(const Layer &layer, int frame, const Mark &mark) const
{
    const QString who = QStringLiteral("layer %1 \"%2\" ").arg(ids::layer(m_doc, layer.uid)).arg(layer.name.left(40));
    if (!layer.isDrawingLayer())
        return who + QStringLiteral("is a %1. Draw on a drawing layer: ly ID or ly+ NAME")
                         .arg(layerTypeName(layer.type).toLower());
    if (layer.isEffectivelyLocked())
        return who + QStringLiteral("is locked. lay %1 -lock, or choose another").arg(ids::of(m_doc, layer.uid));
    if (!layer.isEffectivelyVisible())
        return who + QStringLiteral("is hidden. lay %1 show, or choose another").arg(ids::of(m_doc, layer.uid));
    if (layer.selectionStore || !layer.fileSource.isEmpty()
        || layer.playback.mode != CelPlayback::Mode::Normal)
        return who + QStringLiteral("is linked, retimed or a saved selection. Use ly+ NAME");
    if (!layer.worldTransform(frame).isInvertible())
        return who + QStringLiteral("is scaled to nothing on frame %1").arg(frame + 1);
    if (m_mask.isEmpty() && layer.artMode[int(m_art)] == ArtMode::Vector) {
        if (mark.style.soft > 0 || mark.style.clip || mark.style.mode == Style::Mode::Erase)
            return who + QStringLiteral("is vector: soft, in and erase need ly+ NAME ras. "
                                        "To cut or soften vector art use lay clip or fx+");
        if (mark.style.brush
            && (mark.style.brush->blend == BrushBlend::Smudge
                || mark.style.brush->blend == BrushBlend::Blur
                || mark.style.brush->blend == BrushBlend::Erase))
            return who + QStringLiteral("is vector: this brush needs ly+ NAME ras");
    }
    if (m_fresh || m_held)
        return {};
    const QString name = layer.exposure.value(frame);
    if (!name.isEmpty() && (!layer.findDrawing(name) || layer.exposure.count(name) > 1)) {
        const int from = int(layer.exposure.indexOf(name)) + 1, to = int(layer.exposure.lastIndexOf(name)) + 1;
        return QStringLiteral("frame %1 shows drawing \"%2\", which is held on frames %3-%4. Write held "
                              "before drawing to change it on all of them, or new for a drawing of its own")
            .arg(frame + 1)
            .arg(name)
            .arg(from)
            .arg(to);
    }
    return {};
}

QString Script::addMark(Mark mark)
{
    if (m_frame < 0 || m_frame >= m_length)
        return QStringLiteral("frame %1 is outside 1-%2. len N makes the scene longer")
            .arg(m_frame + 1)
            .arg(m_length);
    const double lo = -m_grid, hi = 2 * m_grid;
    for (const QPointF &p : std::as_const(mark.points))
        if (!(p.x() >= lo && p.x() <= hi && p.y() >= lo && p.y() <= hi))
            return QStringLiteral("point %1 %2 is far outside: allowed %3..%4 (page 0..%5)")
                .arg(p.x())
                .arg(p.y())
                .arg(lo)
                .arg(hi)
                .arg(m_grid);
    if (m_total % 2000 == 1999 && machine::isLow())
        return QStringLiteral("the computer is short of memory after %1 marks. Split the script").arg(m_total);
    m_samples += mark.sampleCount();
    if (++m_total > (m_pose ? kMaxPoseMarks : kMaxMarks) || m_samples > kMaxSamples)
        return QStringLiteral("too much for one script (limits: %1 marks, %2 points). Split it")
            .arg(m_pose ? kMaxPoseMarks : kMaxMarks)
            .arg(kMaxSamples);
    Cel &c = cel();
    if (!m_pose && c.marks.isEmpty()) {
        if (const Layer *layer = readingLayer()) {
            if (QString why = checkLayer(*layer, m_frame, mark); !why.isEmpty())
                return why;
        } else if (m_newLayer < 0 && !m_paged && !m_madeLayers) {
            return QStringLiteral("no layer chosen. ly ID or ly+ NAME");
        }
    } else if (!m_pose && (readingLayer() || m_newLayer >= 0)) {
        // Only what depends on the mark itself.
        const Layer *layer = readingLayer();
        const bool vector = m_mask.isEmpty()
            && (layer ? layer->artMode[int(m_art)] == ArtMode::Vector : m_layers[m_newLayer].vector);
        if (vector
            && (mark.style.soft > 0 || mark.style.clip || mark.style.mode == Style::Mode::Erase))
            return QStringLiteral("soft, in and erase need a bitmap layer: ly+ NAME ras");
    }
    if (!m_pose && m_newLayer >= 0 && m_layers[m_newLayer].vector && m_mask.isEmpty()
        && (mark.style.soft > 0 || mark.style.clip || mark.style.mode == Style::Mode::Erase))
        return QStringLiteral("soft, in and erase need a bitmap layer: ly+ NAME ras");
    c.marks << std::move(mark);
    return {};
}

QString Script::readMark(const QString &op, const QString &rest, Mark *mark)
{
    mark->style = m_style;
    mark->tag = m_tag;
    if (op == QLatin1String("D")) {
        QPainterPath path;
        QString why;
        if (!readPath(rest, &path, &why))
            return QStringLiteral("D: %1. Example: D M10 10C20 0 40 0 50 10z").arg(why);
        mark->setPath(path);
        return {};
    }
    QVector<double> v;
    if (!numbers(rest.split(QLatin1Char(' '), Qt::SkipEmptyParts), &v))
        return QStringLiteral("%1 takes numbers only").arg(op);
    const auto wrong = [&](const char *use) {
        return QStringLiteral("point arity: %1 numbers do not fit %2").arg(v.size()).arg(QLatin1String(use));
    };
    QPainterPath path;
    if (op == QLatin1String("F")) {
        if (v.size() < 6 || v.size() % 2)
            return wrong("F x y x y x y ...");
        path.moveTo(v[0], v[1]);
        for (int i = 2; i < v.size(); i += 2)
            path.lineTo(v[i], v[i + 1]);
        path.closeSubpath();
        mark->setPath(path);
        return {};
    }
    if (op == QLatin1String("O")) {
        if (v.size() != 4)
            return wrong("O x1 y1 x2 y2");
        path.addEllipse(QRectF(QPointF(v[0], v[1]), QPointF(v[2], v[3])).normalized());
        mark->setPath(path);
        return {};
    }
    if (op == QLatin1String("R")) {
        if (v.size() != 4 && v.size() != 5)
            return wrong("R x y width height [corner]");
        const QRectF r = QRectF(v[0], v[1], v[2], v[3]).normalized();
        if (v.value(4) > 0)
            path.addRoundedRect(r, v[4], v[4]);
        else
            path.addRect(r);
        mark->setPath(path);
        return {};
    }
    const bool plain = op == QLatin1String("P"), curve = op == QLatin1String("C"),
               relative = op == QLatin1String("s");
    mark->kind = curve ? Mark::Kind::Curve : Mark::Kind::Line;
    if (plain ? v.size() < 2 || v.size() % 2
              : curve ? v.size() < 10 || (v.size() - 3) % 7 : v.size() < 3 || v.size() % 3)
        return wrong(plain ? "P x y ..." : curve ? "C x y p (cx cy cx cy x y p)+" : "S x y pressure ...");
    for (int i = 0; i < v.size();) {
        QPointF p(v[i], v[i + 1]);
        i += 2;
        if (relative && !mark->points.isEmpty())
            p += mark->points.last();
        const bool handle = curve && mark->points.size() % 3;
        const double pressure = plain || handle ? 9 : v[i++];
        if (pressure < 0 || pressure > 9)
            return QStringLiteral("pressure %1 is not 0..9").arg(pressure);
        mark->points << p;
        mark->pressure << pressure / 9;
    }
    return {};
}

QString Script::readStyle(const QString &op, const QStringList &words, const QString &rest)
{
    const QString first = words.value(0);
    bool ok = false;
    const double n = first.toDouble(&ok);
    const auto number = [&](double lo, double hi) {
        return ok && words.size() == 1 && n >= lo && n <= hi
            ? QString()
            : QStringLiteral("%1 takes a number %2..%3").arg(op).arg(lo).arg(hi);
    };
    if (op == QLatin1String("col")) {
        const QColor c = readColor(first);
        if (!c.isValid() || words.size() != 1)
            return QStringLiteral("col #RRGGBB or #RRGGBBAA");
        m_style.ink = c;
        m_style.stops.clear();
        return {};
    }
    if (op == QLatin1String("sz")) {
        double thinnest = -1;
        bool ok2 = true;
        if (words.size() == 2)
            thinnest = words[1].toDouble(&ok2);
        if (!ok || !(n >= .1 && n <= 5000) || words.size() > 2 || !ok2
            || (words.size() == 2 && !(thinnest >= 0 && thinnest <= 5000)))
            return QStringLiteral("sz px [px at no pressure], 0.1..5000; 0 as the second tapers to a point");
        m_style.width = n;
        m_style.thinnest = thinnest;
        return {};
    }
    if (op == QLatin1String("op")) {
        if (QString why = number(0, 100); !why.isEmpty())
            return why;
        m_style.opacity = n / 100;
        return {};
    }
    if (op == QLatin1String("soft")) {
        if (QString why = number(0, 1000); !why.isEmpty())
            return why;
        m_style.soft = n;
        return {};
    }
    if (op == QLatin1String("t")) {
        if (m_steps.isEmpty() || m_steps.last().cels.isEmpty() || m_steps.last().cels.last().marks.isEmpty()
            || !ok || n < 1 || n > 60000)
            return QStringLiteral("t follows a line: 1..60000 ms");
        m_steps.last().cels.last().marks.last().duration = int(n);
        return {};
    }
    if (op == QLatin1String("cap") || op == QLatin1String("join")) {
        static const QMap<QString, int> caps { { "round", Qt::RoundCap }, { "flat", Qt::FlatCap },
            { "square", Qt::SquareCap } };
        static const QMap<QString, int> joins { { "round", Qt::RoundJoin }, { "miter", Qt::MiterJoin },
            { "bevel", Qt::BevelJoin } };
        const auto &names = op == QLatin1String("cap") ? caps : joins;
        if (!names.contains(first))
            return op + QLatin1Char(' ') + QStringList(names.keys()).join(QLatin1Char('|'));
        if (op == QLatin1String("cap"))
            m_style.cap = Qt::PenCapStyle(names.value(first));
        else
            m_style.join = Qt::PenJoinStyle(names.value(first));
        return {};
    }
    if (op == QLatin1String("mode")) {
        const int i = int(QStringList { "over", "behind", "erase" }.indexOf(first));
        if (i < 0)
            return QStringLiteral("mode over|behind|erase");
        m_style.mode = Style::Mode(i);
        return {};
    }
    if (op == QLatin1String("out")) {
        const double w = words.size() > 1 ? words[1].toDouble(&ok) : (ok = true, m_style.outlineWidth);
        const QColor c = readColor(first);
        if (first == QLatin1String("none")) {
            m_style.outline = {};
            return {};
        }
        if (!c.isValid() || !ok || w <= 0 || w > 5000)
            return QStringLiteral("out #RRGGBB width, or out none");
        m_style.outline = c;
        m_style.outlineWidth = w;
        return {};
    }
    if (op == QLatin1String("fill")) {
        if (first == QLatin1String("none") || first == QLatin1String("on")) {
            m_style.filled = first == QLatin1String("on");
            return {};
        }
        if (first == QLatin1String("odd") || first == QLatin1String("nonzero")) {
            m_style.evenOdd = first == QLatin1String("odd");
            return {};
        }
        Ramp ramp;
        if (QString why = readRamp(words, &ramp); !why.isEmpty())
            return why;
        m_style.filled = true;
        m_style.radial = ramp.radial;
        m_style.from = ramp.from;
        m_style.to = ramp.to;
        m_style.stops = ramp.stops;
        return {};
    }
    if (op == QLatin1String("in")) {
        if (first == QLatin1String("none")) {
            m_style.clip.reset();
            return {};
        }
        QPainterPath path;
        QString why;
        if (!readPath(rest, &path, &why))
            return QStringLiteral("in PATH or in none: %1").arg(why);
        m_style.clip = std::make_shared<const QPainterPath>(path);
        return {};
    }
    if (op == QLatin1String("tag")) {
        if (first != QLatin1String("-") && !isName(first))
            return QStringLiteral("tag NAME (letters, digits, _ and -), or tag -");
        m_tag = first == QLatin1String("-") ? QString() : first;
        return {};
    }
    // br ID [setting=value ...]
    if (first == QLatin1String("-")) {
        m_style.brush.reset();
        return {};
    }
    const BrushPreset *preset = findBrush(first);
    if (!preset)
        return QStringLiteral("no brush \"%1\". Close: %2. All: wp_help brush")
            .arg(first.left(40), closeBrushes(first).join(QStringLiteral(", ")));
    auto brush = std::make_shared<BrushPreset>(*preset);
    double size = brush->size;
    for (const QString &word : words.mid(1)) {
        const QString key = word.section(QLatin1Char('='), 0, 0);
        const double value = word.section(QLatin1Char('='), 1).toDouble(&ok);
        if (key == QLatin1String("sz") && ok && value > 0 && value <= 5000)
            size = value;
        else if (!ok || !setBrushValue(*brush, key, value))
            return QStringLiteral("brush setting \"%1\". Use %2").arg(word.left(40), brushKeys());
    }
    m_style.width = size;
    m_style.brush = std::move(brush);
    return {};
}

QString Script::readLayer(const QString &op, QStringList words)
{
    if (words.isEmpty())
        return op == QLatin1String("ly") ? QStringLiteral("ly ID (numbers from wp_get layers)")
                                         : QStringLiteral("ly+ NAME [vec|ras] [op=60 blend=multiply clip ...]");
    m_held = m_fresh = false;
    m_mask.clear();
    if (op == QLatin1String("ly") && m_paged)
        return QStringLiteral("after pg the marks go to that page's current layer; make another with ly+ NAME");
    if (op == QLatin1String("ly")) {
        QString id = words.first();
        if (id.startsWith(QLatin1Char('L')))
            id.remove(0, 1);
        // A layer that this script makes, by its name.
        for (int i = 0; i < m_layers.size(); ++i)
            if (m_layers[i].name == words.join(QLatin1Char(' '))) {
                m_newLayer = i;
                m_layer = 0;
                return {};
            }
        const Uid uid = ids::find(m_doc, id);
        if (!uid || words.size() != 1 || !m_doc.layer(uid) || uid == m_doc.rootLayer()->uid)
            return QStringLiteral("no layer \"%1\". wp_get layers lists them").arg(words.join(QLatin1Char(' ')).left(40));
        m_layer = uid;
        m_newLayer = -1;
        cel();
        return {};
    }
    NewLayer layer;
    // Options stand at the end, so that a name may have several words.
    while (words.size() > 1) {
        const QString &w = words.last();
        if (w == QLatin1String("vec") || w == QLatin1String("ras"))
            layer.vector = w == QLatin1String("vec");
        else if (QString why; layerOption(m_doc, w, nullptr, &why))
            layer.options.prepend(w);
        else if (w.contains(QLatin1Char('=')))
            return why;
        else
            break;
        words.removeLast();
    }
    layer.name = words.join(QLatin1Char(' '));
    if (layer.name.size() > 80)
        return QStringLiteral("the layer name has %1 letters, 80 at most").arg(layer.name.size());
    m_layers << layer;
    m_newLayer = int(m_layers.size()) - 1;
    m_layer = 0;
    cel();
    return {};
}

QString Script::pose(const QString &name, QVector<Mark> *marks)
{
    const auto known = m_poses.constFind(name);
    if (known != m_poses.cend()) {
        *marks = *known;
        return {};
    }
    if (!m_memory->poses.contains(name))
        return QStringLiteral("unknown pose %1. wp_get poses lists them").arg(name.left(32));
    QString why;
    const Script reader(m_ctx, m_memory->poses.value(name), &why);
    if (!why.isEmpty())
        return QStringLiteral("pose %1: %2").arg(name.left(32), why);
    if (reader.m_grid != m_grid)
        return QStringLiteral("pose %1 is made for grid %2, this script has %3")
            .arg(name.left(32))
            .arg(reader.m_grid)
            .arg(m_grid);
    if (!reader.m_steps.isEmpty() && !reader.m_steps.first().cels.isEmpty())
        *marks = reader.m_steps.first().cels.first().marks;
    m_poses.insert(name, *marks);
    return {};
}

QString Script::readPoses(const QString &op, QStringList words)
{
    const bool use = op == QLatin1String("use"), tween = op == QLatin1String("tween");
    if (use ? words.size() != 3 && words.size() != 4 : words.size() != (tween ? 7 : 6))
        return use ? QStringLiteral("use NAME dx dy [percent]")
            : tween ? QStringLiteral("tween A B frames x y dx dy")
                    : QStringLiteral("cycle A,B,... frames x y dx dy");
    QString list = words.takeFirst();
    if (op == QLatin1String("cycle") && m_memory->poses.contains(QLatin1Char(':') + list))
        list = m_memory->poses.value(QLatin1Char(':') + list);
    const QStringList names = list.split(QLatin1Char(','));
    if (names.size() > 128 || ((use || tween) && names.size() != 1))
        return QStringLiteral("pose names");
    const QString target = tween ? words.takeFirst() : QString();
    QVector<double> v;
    if (!numbers(words, &v))
        return QStringLiteral("%1 takes numbers after the names").arg(op);
    const int repeat = use ? 1 : int(v.takeFirst());
    const double scale = use ? v.value(2, 100) / 100 : 1;
    if (repeat < (tween ? 2 : 1) || repeat > 10000 || !(scale >= 0.01 && scale <= 100))
        return QStringLiteral("frames %1..10000, percent 1..10000").arg(tween ? 2 : 1);
    QVector<Mark> to;
    if (tween)
        if (QString why = pose(target, &to); !why.isEmpty())
            return why;
    for (int i = 0; i < repeat; ++i) {
        if (i)
            nextCel(m_frame + 1);
        QVector<Mark> marks;
        if (QString why = pose(names[i % names.size()], &marks); !why.isEmpty())
            return why;
        const QString unlike
            = QStringLiteral("pose topology: tween needs the same marks with the same number of points in both");
        if (tween && marks.size() != to.size())
            return unlike;
        const double t = tween ? double(i) / (repeat - 1) : 0, u = t * t * (3 - 2 * t);
        for (qsizetype j = 0; j < marks.size(); ++j) {
            Mark &m = marks[j];
            if (tween) {
                const Mark &b = to[j];
                if (m.kind != b.kind || m.points.size() != b.points.size() || m.verbs != b.verbs)
                    return unlike;
                for (qsizetype k = 0; k < m.points.size(); ++k)
                    m.points[k] += (b.points[k] - m.points[k]) * u;
                for (qsizetype k = 0; k < m.pressure.size(); ++k)
                    m.pressure[k] += (b.pressure[k] - m.pressure[k]) * u;
                m.style.width += (b.style.width - m.style.width) * u;
                m.style.outlineWidth += (b.style.outlineWidth - m.style.outlineWidth) * u;
                m.style.opacity += (b.style.opacity - m.style.opacity) * u;
                m.style.ink = mixed(m.style.ink, b.style.ink, u);
                m.style.outline = mixed(m.style.outline, b.style.outline, u);
            }
            const QPointF by(v[0] + (use ? 0 : i * v[2]), v[1] + (use ? 0 : i * v.value(3)));
            for (QPointF &p : m.points)
                p = p * scale + by;
            m.style.from = m.style.from * scale + by;
            m.style.to = m.style.to * scale + by;
            m.style.width = std::clamp(m.style.width * scale, .1, 5000.);
            m.style.outlineWidth *= scale;
            m.style.soft *= scale;
            if (!m_tag.isEmpty())
                m.tag = m_tag;
            if (QString why = addMark(std::move(m)); !why.isEmpty())
                return why;
        }
    }
    return {};
}

// > * @ T: the marks of the cel before, again on the next frames, moved.
QString Script::readMotion(const QString &op, QStringList words)
{
    QStringList tracks;
    if (op == QLatin1String("T")) {
        const int colon = int(words.indexOf(QStringLiteral(":")));
        if (colon < 3 || colon > 34)
            return QStringLiteral("T dx dy channels : samples");
        tracks = words.mid(2, colon - 2);
        words = words.mid(0, 2) + words.mid(colon + 1);
    }
    QVector<double> v;
    if (!numbers(words, &v))
        return QStringLiteral("%1 takes numbers").arg(op);
    int repeat = op == QLatin1String("*") ? (v.isEmpty() ? 0 : int(v.takeFirst())) : 1;
    if (op == QLatin1String("T")) {
        if (v.size() < 2 || (v.size() - 2) % tracks.size())
            return QStringLiteral("incomplete samples: %1 numbers for %2 channels").arg(v.size() - 2).arg(tracks.size());
        repeat = int((v.size() - 2) / tracks.size());
    }
    if (m_steps.isEmpty() || m_steps.last().cels.isEmpty() || m_steps.last().cels.last().marks.isEmpty())
        return QStringLiteral("%1 repeats the marks of the frame before: draw some first").arg(op);
    if (repeat < 1 || repeat > 10000)
        return QStringLiteral("count 1..10000");
    const QVector<Mark> source = m_steps.last().cels.last().marks;
    int coords = 0;
    for (const Mark &m : source)
        coords += 2 * int(m.points.size());
    QVector<QVector<int>> channels; // Which coordinates each sample moves
    for (const QString &track : std::as_const(tracks)) {
        const int axis = track.startsWith(QLatin1Char('x')) ? 0 : track.startsWith(QLatin1Char('y')) ? 1 : -1;
        if (axis < 0)
            return QStringLiteral("channel %1: x or y, then point numbers, as in y2,5").arg(track);
        QVector<int> at;
        if (track.size() == 1) {
            for (int n = axis; n < coords; n += 2)
                at << n;
        } else {
            int previous = 0;
            for (const QString &token : track.mid(1).split(QLatin1Char(','))) {
                const int n = token.toInt();
                if (n <= previous || n > coords / 2)
                    return QStringLiteral("channel %1: rising point numbers 1..%2").arg(track).arg(coords / 2);
                at << 2 * (n - 1) + axis;
                previous = n;
            }
        }
        channels << at;
    }
    if (op == QLatin1String("@")) {
        if (v.size() < 5 || (v.size() - 2) % 3)
            return QStringLiteral("@ dx dy (point dx dy)+");
        QVector<double> all(coords);
        for (int i = 0; i < coords; ++i)
            all[i] = v[i % 2];
        for (int i = 2; i < v.size(); i += 3) {
            const int at = (int(v[i]) - 1) * 2;
            if (at < 0 || at >= coords)
                return QStringLiteral("point %1 is not 1..%2").arg(v[i]).arg(coords / 2);
            all[at] = v[0] + v[i + 1];
            all[at + 1] = v[1] + v[i + 2];
        }
        v = std::move(all);
    } else if (channels.isEmpty() && v.size() != 2 && v.size() != coords) {
        return QStringLiteral("%1 dx dy, or one pair for each of the %2 points").arg(op).arg(coords / 2);
    }
    QVector<Mark> marks = source;
    for (int i = 0; i < repeat; ++i) {
        QVector<double> by = v;
        if (!channels.isEmpty()) {
            by = QVector<double>(coords);
            for (int j = 0; j < coords; ++j)
                by[j] = v[j % 2];
            for (int j = 0; j < channels.size(); ++j)
                for (int at : std::as_const(channels[j]))
                    by[at] += v[2 + i * channels.size() + j];
        }
        nextCel(m_frame + 1);
        int k = 0;
        for (Mark &m : marks) {
            for (QPointF &p : m.points) {
                p += QPointF(by[k], by[k + 1]);
                if (by.size() > 2)
                    k += 2;
            }
            if (by.size() == 2) {
                m.style.from += QPointF(by[0], by[1]);
                m.style.to += QPointF(by[0], by[1]);
            }
            if (QString why = addMark(m); !why.isEmpty())
                return why;
        }
    }
    return {};
}

QString Script::read(const QString &text)
{
    if (text.size() > kMaxScript)
        return QStringLiteral("the script has %1 letters, %2 at most. Split it").arg(text.size()).arg(kMaxScript);
    static const QSet<QString> marks { "P", "S", "s", "C", "F", "O", "D", "R" };
    static const QSet<QString> styles { "col", "sz", "op", "soft", "t", "cap", "join", "mode", "out", "fill",
        "in", "tag", "br" };
    static const QSet<QString> motions { ">", "*", "@", "T" };
    for (const QString &raw : text.split(QLatin1Char('\n'))) {
        ++m_line;
        const QString line = raw.simplified();
        if (line.isEmpty() || line.startsWith(QLatin1String("//")))
            continue;
        const QString op = line.section(QLatin1Char(' '), 0, 0);
        const QString rest = line.section(QLatin1Char(' '), 1);
        const QStringList words = rest.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        QString why;
        bool ok = false;
        const int n = words.value(0).toInt(&ok);
        if (marks.contains(op)) {
            Mark mark;
            why = readMark(op, rest, &mark);
            if (why.isEmpty())
                why = addMark(std::move(mark));
        } else if (styles.contains(op)) {
            why = readStyle(op, words, rest);
        } else if (op == QLatin1String("grid")) {
            if (m_total || !ok || n < 1 || n > 100000)
                why = QStringLiteral("grid N (1..100000) stands before the first mark");
            else
                m_grid = n;
        } else if (m_pose) {
            why = QStringLiteral("pose path expected, not \"%1\"").arg(op.left(20));
        } else if (motions.contains(op)) {
            why = readMotion(op, words);
        } else if (op == QLatin1String("use") || op == QLatin1String("cycle") || op == QLatin1String("tween")) {
            why = readPoses(op, words);
        } else if (op == QLatin1String("ly") || op == QLatin1String("ly+")) {
            why = readLayer(op, words);
        } else if (op == QLatin1String("live") && words.isEmpty()) {
            m_live = true;
        } else if (op == QLatin1String("check") && words.isEmpty()) {
            m_check = true;
        } else if (op == QLatin1String("held") && words.isEmpty()) {
            m_held = true;
        } else if (op == QLatin1String("new") && words.isEmpty()) {
            m_fresh = true;
        } else if (op == QLatin1String("mask")) {
            if (words.value(0) == QLatin1String("end"))
                m_mask.clear();
            else if (words.value(0) == QLatin1String("hide") || words.value(0) == QLatin1String("show"))
                m_mask = words[0];
            else
                why = QStringLiteral("mask hide|show, then marks, then mask end");
        } else if (op == QLatin1String("art")) {
            const int level = words.size() == 1 ? artLevel(words[0]) : -1;
            if (level < 0)
                why = QStringLiteral("art line|colour|over|under: the level of the drawing that the next marks go to");
            else
                m_art = ArtLayer(level);
        } else if (op == QLatin1String("len")) {
            if (!ok || n < m_length || n > 24000) {
                why = QStringLiteral("len only extends: %1..24000").arg(m_length);
            } else {
                m_length = n;
                m_steps << Step { m_line, {}, {}, n };
            }
        } else if (op == QLatin1String("fr") || op == QLatin1String("+")) {
            const int frame = op == QLatin1String("+") ? m_frame + 1 : n - 1;
            if ((op == QLatin1String("fr") && !ok) || frame < 0 || frame >= m_length)
                why = QStringLiteral("frame %1 is outside 1-%2. len N makes the scene longer")
                          .arg(frame + 1)
                          .arg(m_length);
            else
                nextCel(frame);
        } else if (const Operations *group = findOperations(op, line); group && group->how == Read::Page) {
            m_steps << Step { m_line, {}, line, 0 };
            m_steps.last().cels << Cel { 0, -1, 0, false, {}, {} };
            // What follows goes to whatever is current on that page then.
            m_layer = 0;
            m_newLayer = -1;
            m_frame = 0;
            m_paged = true;
        } else if (group) {
            // Lines whose names or quoted texts keep their spaces are taken as written.
            const QString taken = group->asWritten ? op + QLatin1Char(' ') + raw.trimmed().mid(op.size()).trimmed() : line;
            m_steps << Step { m_line, {}, taken, 0, m_style.ink };
            // It works on what is current then.
            m_steps.last().cels << Cel { m_layer, m_newLayer, m_frame, false, {}, {} };
            // Where the layers change, what follows takes the current one.
            if (group->how == Read::Layers || (group->how == Read::MayMakeLayers && makesLayers(words))
                || op == QLatin1String("shot")) {
                m_layer = 0;
                m_newLayer = -1;
                m_madeLayers = m_madeLayers || group->how == Read::MayMakeLayers;
            }
        } else {
            why = QStringLiteral("unknown verb \"%1\". wp_help lists the verbs and topics").arg(op.left(20));
        }
        if (!why.isEmpty())
            return why;
    }
    if (m_steps.isEmpty())
        return QStringLiteral("no strokes: nothing to do in this script");
    if (!m_pose && m_total && (!m_doc.selection().isEmpty() || m_doc.editingMask() || m_doc.currentSubLayer())) {
        m_line = 1;
        return QStringLiteral("exit selection/mask/sub-layer editing first: a selection or mask edit is open "
                              "on the desktop. run edit.deselect asks the user");
    }
    return {};
}

// ---- Drawing -----------------------------------------------------------------------

void Script::open()
{
    if (m_open)
        return;
    m_open = true;
    m_repaint.start();
    m_doc.beginMacro(tr("MCP drawing"));
}

QString Script::beginCel(Cel &c)
{
    open();
    if (c.newLayer >= 0) {
        NewLayer &n = m_layers[c.newLayer];
        if (!n.uid) {
            const Scene &scene = m_doc.scene();
            auto layer = std::make_unique<Layer>(LayerType::Drawing, scene.uniqueLayerName(n.name));
            layer->exposure.resize(scene.frameCount);
            layer->artMode.fill(n.vector ? ArtMode::Vector : ArtMode::Bitmap);
            LayerChange change;
            for (const QString &o : std::as_const(n.options))
                if (QString why; !layerOption(m_doc, o, &change, &why))
                    return why;
            for (const auto &apply : std::as_const(change.apply))
                apply(*layer);
            n.uid = m_doc.insertLayer(std::move(layer), m_doc.rootLayer()->uid, 0, tr("MCP drawing"))->uid;
            if (QString why = moveLayer(m_doc, n.uid, change); !why.isEmpty())
                return why;
        }
        c.layer = n.uid;
    }
    if (!c.layer && (m_paged || m_madeLayers))
        c.layer = m_doc.currentLayerUid();
    if (!m_doc.layer(c.layer))
        return QStringLiteral("layer L%1 is gone").arg(c.layer);
    m_doc.setCurrentLayer(c.layer);
    m_doc.setCurrentArtLayer(c.art);
    m_doc.setCurrentFrame(c.frame);
    const Layer *layer = m_doc.layer(c.layer);
    m_usedLayer = c.layer;
    m_usedVector = layer->artMode[int(c.art)] == ArtMode::Vector;
    if (c.marks.isEmpty())
        return {};

    const Scene &scene = m_doc.scene();
    Place place;
    bool invertible = false;
    place.toStage = QTransform::fromScale(scene.width / m_grid, scene.height / m_grid)
        * scene.cameraToOutput(c.frame).inverted();
    const QTransform world = layer->worldTransform(c.frame);
    place.toLocal = world.inverted(&invertible);
    if (!invertible)
        return QStringLiteral("layer L%1 is scaled to nothing").arg(c.layer);
    place.stageScale = std::max(1e-6, std::sqrt(std::abs(world.determinant())));
    place.mode = layer->artMode[int(c.art)];
    place.lockAlpha = layer->lockAlpha;
    m_toGrid = (place.toStage * place.toLocal).inverted();
    if (!c.mask.isEmpty()) {
        // What is painted into a mask either hides or shows.
        LayerMask mask;
        if (layer->mask) {
            mask = *layer->mask;
        } else {
            mask.outsideVisible = c.mask == QLatin1String("hide");
        }
        place.mode = ArtMode::Bitmap;
        place.lockAlpha = false;
        if (!mask.linked)
            place.toLocal = {};
        const bool paints = (c.mask == QLatin1String("hide")) == mask.outsideVisible;
        for (Mark &m : c.marks)
            if (!paints)
                m.style.mode = Style::Mode::Erase;
        m_maskEdit = std::move(mask);
    } else {
        if (c.fresh || !m_doc.currentDrawing()) {
            // Never let the desktop's Extend on Draw preference change an earlier cel.
            Drawing cel;
            cel.name = layer->nextDrawingName();
            while (layer->exposure.contains(cel.name) || layer->findDrawing(cel.name))
                cel.name += QLatin1Char('_');
            m_doc.setDrawing(c.layer, cel, tr("MCP drawing"));
            m_doc.exposeDrawing(c.layer, c.frame, c.frame, cel.name);
        }
        m_drawing = m_doc.currentDrawing()->name;
        m_batch = std::make_unique<DrawingBatch>(m_doc, c.layer, m_drawing, tr("MCP drawing"));
    }
    const ColorId current = m_doc.currentColor();
    const QColor ink = scene.palettes.colorOf(current);
    m_marker = std::make_unique<Marker>(
        place,
        [this, current, ink](const QColor &c) {
            return c == ink ? current : m_doc.scene().palettes.idFor(c);
        },
        ink);
    return {};
}

void Script::markDone(const Mark &mark)
{
    ++m_done;
    for (const Placed &p : m_marker->placed().mid(m_seen)) {
        if (p.uid) {
            m_made << p.uid;
            ++(p.fill ? m_fills : m_lines);
            if (!mark.tag.isEmpty())
                m_memory->tags[mark.tag] << p.uid;
        }
        m_bounds |= m_toGrid.mapRect(p.bounds);
    }
    m_seen = int(m_marker->placed().size());
}

void Script::finishCel(Cel &c)
{
    m_marker.reset();
    m_seen = 0;
    if (m_maskEdit) {
        m_doc.modifyLayer(c.layer, tr("MCP drawing"),
            [mask = std::move(*m_maskEdit)](Layer &l) mutable { l.mask = std::move(mask); });
        m_maskEdit.reset();
    }
    if (m_batch) {
        m_batch.reset();
        m_doc.notifyDrawingChanged(c.layer, m_drawing);
    }
}

bool Script::step(int ms)
{
    QElapsedTimer slice;
    slice.start();
    const auto timeUp = [&]() { return ms >= 0 && slice.elapsed() >= ms; };
    const AgentScope origin(&m_doc);
    while (!m_finished) {
        if (m_step >= m_steps.size())
            return finish({});
        Step &s = m_steps[m_step];
        const auto fail = [&](QString why) {
            if (why.endsWith(QLatin1Char('.')) && !why.endsWith(QLatin1String("..")))
                why.chop(1); // The answer goes on with a full stop of its own
            return finish(QStringLiteral("E%1: %2").arg(s.line).arg(why));
        };
        if (s.length) {
            open();
            const Scene &scene = m_doc.scene();
            if (s.length != scene.frameCount)
                m_doc.setSceneSettings(scene.width, scene.height, scene.fps, s.length, scene.backgroundColor);
            ++m_step;
            continue;
        }
        if (!s.operation.isEmpty()) {
            // Work on the layer and frame that the script had chosen by then.
            Cel &where = s.cels.first();
            const Operations &group = operationsFor(s.operation);
            if (group.opens)
                open(); // Part of the script's one step
            if (where.newLayer >= 0 || where.layer) {
                if (QString why = beginCel(where); !why.isEmpty())
                    return fail(why);
            }
            const Reply r = group.run({ m_ctx, m_doc, s.operation, where.frame, m_grid, s.ink, *m_memory, &m_made });
            if (r.error)
                return fail(r.text);
            if (const QString note = r.text.mid(2).trimmed(); !note.isEmpty() && m_notes.size() < 20)
                m_notes << note;
            ++m_step;
            if (timeUp())
                return false;
            continue;
        }
        if (m_cel >= s.cels.size()) {
            m_cel = 0;
            ++m_step;
            continue;
        }
        Cel &c = s.cels[m_cel];
        if (c.marks.isEmpty()) {
            if (QString why = beginCel(c); !why.isEmpty())
                return fail(why);
            ++m_cel;
            continue;
        }
        if (!m_marker) {
            if (QString why = beginCel(c); !why.isEmpty())
                return fail(why);
            m_mark = 0;
        }
        Journal *journal = Journal::active(&m_doc);
        while (m_mark < c.marks.size()) {
            const Mark &mark = c.marks[m_mark];
            const Layer *layer = m_doc.layer(c.layer);
            Drawing *drawing = m_maskEdit || !layer ? nullptr : const_cast<Layer *>(layer)->findDrawing(m_drawing);
            if (!m_maskEdit && !drawing)
                return fail(QStringLiteral("the drawing was removed meanwhile"));
            {
                ArtContent &art = m_maskEdit ? m_maskEdit->art : drawing->layer(c.art);
                if (!m_marking)
                    m_marker->start(art, mark);
                m_marking = !m_marker->step(art, ms < 0 ? -1 : std::max(1, ms - int(slice.elapsed())));
                if (!m_marking) {
                    markDone(mark);
                    if (journal && !m_maskEdit && mark.kind != Mark::Kind::Shape) {
                        // A recording also wants the pen's movements.
                        const Scene &scene = m_doc.scene();
                        journal->stroke(QStringLiteral("pencil"),
                            penPath(mark, QTransform::fromScale(scene.width / m_grid, scene.height / m_grid)
                                    * scene.cameraToOutput(c.frame).inverted()));
                    }
                }
            }
            // Show progress, but spend at most a fifth of the time on it.
            if (!m_maskEdit && (m_live || m_repaint.elapsed() >= m_nextRepaint)) {
                const qint64 before = m_repaint.elapsed();
                m_doc.notifyDrawingChanged(c.layer, m_drawing);
                if (m_ctx.canvas && m_ctx.canvas->isVisible() && !m_ctx.canvas->window()->isMinimized())
                    m_ctx.canvas->repaint();
                const qint64 cost = m_repaint.elapsed() - before;
                m_repaint.restart();
                // A page that takes long to paint is shown when the script is done.
                m_nextRepaint = m_live ? 0 : cost > 30 ? std::numeric_limits<qint64>::max() : std::max<qint64>(100, 5 * cost);
            }
            if (!m_marking)
                ++m_mark;
            if (timeUp())
                return false;
        }
        finishCel(c);
        ++m_cel;
        if (timeUp())
            return false;
    }
    return true;
}

bool Script::finish(const QString &error)
{
    m_finished = true;
    m_marker.reset();
    m_maskEdit.reset();
    m_batch.reset();
    QUndoStack *stack = m_doc.undoStack();
    // Without any step another project was opened: there is nothing to take back.
    if (m_open && stack->count() > 0) {
        m_doc.endMacro();
        if (!error.isEmpty()) {
            // Take everything back, without leaving a step to redo: the stack
            // throws an obsolete step away, but does not undo it first.
            if (stack->index() > 0) {
                auto *step = const_cast<QUndoCommand *>(stack->command(stack->index() - 1));
                step->undo();
                step->setObsolete(true);
                stack->undo();
            }
        }
    }
    if (!error.isEmpty()) {
        m_reply = { error + (m_open ? QStringLiteral(". Nothing was changed") : QString()), true };
        return true;
    }
    // A script that only changes things leaves `last` as it was.
    if (!m_made.isEmpty())
        m_memory->last = m_made;
    m_reply = { summary() };
    return true;
}

void Script::cancel(const QString &why)
{
    if (!m_finished)
        finish(why);
}

QString Script::summary() const
{
    QString out = QStringLiteral("ok %1").arg(m_done);
    if (m_usedLayer)
        out += QStringLiteral(" %1 %2").arg(ids::layer(m_doc, m_usedLayer), m_usedVector ? "vec" : "ras");
    out += QStringLiteral(" F%1").arg(m_doc.currentFrame() + 1);
    if (!m_made.isEmpty())
        out += QStringLiteral(" ids ") + ids::ranges(m_doc, m_made);
    if (!m_bounds.isEmpty())
        out += QStringLiteral(" box %1 %2 %3 %4")
                   .arg(std::lround(m_bounds.x()))
                   .arg(std::lround(m_bounds.y()))
                   .arg(std::lround(m_bounds.width()))
                   .arg(std::lround(m_bounds.height()));
    if (!m_notes.isEmpty())
        out += QLatin1Char('\n') + m_notes.join(QLatin1Char('\n'));
    return out;
}

// ---- Poses, and the whole at once ---------------------------------------------------------

std::optional<Reply> storePose(const AppContext &ctx, const QString &script, Memory &memory)
{
    const QString op = script.section(QRegularExpression(QStringLiteral("\\s")), 0, 0);
    const bool def = op == QLatin1String("def"), seq = op == QLatin1String("seq"), vary = op == QLatin1String("vary");
    if (!def && !seq && !vary)
        return {};
    const QStringList words = script.section(QLatin1Char('\n'), 0, 0).simplified().split(QLatin1Char(' '));
    const QString name = words.value(1);
    if (!isName(name))
        return Reply { QStringLiteral("%1 NAME: letters, digits, _ and -").arg(op), true };
    const QString key = seq ? QLatin1Char(':') + name : name;
    if (memory.poses.size() >= kMaxPoses && !memory.poses.contains(key))
        return Reply { QStringLiteral("%1 poses are stored, the most there can be. Reuse a name").arg(kMaxPoses), true };
    if (seq) {
        const QStringList names = words.value(2).split(QLatin1Char(','));
        for (const QString &n : names)
            if (words.size() != 3 || names.size() > 128 || !memory.poses.contains(n))
                return Reply { QStringLiteral("seq NAME A,B,...: unknown pose \"%1\"").arg(n.left(32)), true };
        memory.poses.insert(key, words[2]);
        return Reply { QStringLiteral("ok ") + name };
    }
    QString body = script.section(QLatin1Char('\n'), 1);
    if (vary) {
        // A copy with some points moved. Changing the base later leaves it alone.
        const QString base = words.value(2);
        if (words.size() < 4 || !memory.poses.contains(base) || base.startsWith(QLatin1Char(':')))
            return Reply { QStringLiteral("vary NAME BASE y1,2=delta ... (BASE from def)"), true };
        QVector<QStringList> lines;
        QVector<QPair<int, int>> points;
        for (const QString &line : memory.poses.value(base).split(QLatin1Char('\n'))) {
            const QStringList w = line.simplified().split(QLatin1Char(' '));
            const QString &verb = w.first();
            if (verb == QLatin1String("s") || verb == QLatin1String("D"))
                return Reply { QStringLiteral("vary needs absolute points: the base uses %1").arg(verb), true };
            if (verb.size() == 1 && QStringLiteral("FOPSC").contains(verb)) {
                int point = 0;
                for (int i = 1; i < w.size(); ++point) {
                    points << qMakePair(int(lines.size()), i);
                    i += verb == QLatin1String("S") || (verb == QLatin1String("C") && point % 3 == 0) ? 3 : 2;
                }
            }
            lines << w;
        }
        QSet<int> used;
        for (const QString &entry : words.mid(3)) {
            const QStringList parts = entry.split(QLatin1Char('='));
            const int axis = entry.startsWith(QLatin1Char('x')) ? 0 : entry.startsWith(QLatin1Char('y')) ? 1 : -1;
            bool ok = false;
            const double delta = parts.value(1).toDouble(&ok);
            if (!ok || axis < 0 || parts.size() != 2)
                return Reply { QStringLiteral("vary: \"%1\" is not like y2,3=-5").arg(entry.left(32)), true };
            for (const QString &token : parts.first().mid(1).split(QLatin1Char(','))) {
                const int i = token.toInt();
                if (i < 1 || i > points.size() || used.contains(2 * i + axis))
                    return Reply { QStringLiteral("vary: point %1 is not 1..%2, or named twice").arg(token.left(12)).arg(points.size()), true };
                used.insert(2 * i + axis);
                const auto [line, column] = points[i - 1];
                QString &value = lines[line][column + axis];
                value = QString::number(value.toDouble() + delta);
            }
        }
        QStringList out;
        for (const QStringList &w : std::as_const(lines))
            out << w.join(QLatin1Char(' '));
        body = out.join(QLatin1Char('\n'));
    }
    if (const QString why = Script::checkPose(ctx, body); !why.isEmpty())
        return Reply { why, true };
    memory.poses.insert(key, body);
    return Reply { QStringLiteral("ok ") + name };
}

QString Script::checkPose(const AppContext &ctx, const QString &body)
{
    QString why;
    const Script reader(ctx, body, &why);
    return why;
}

Reply draw(Document &doc, const QString &script, CanvasView *canvas, QMap<QString, QString> *library)
{
    AppContext ctx;
    ctx.doc = &doc;
    ctx.canvas = canvas;
    Memory memory;
    if (library)
        memory.poses = *library;
    Reply reply;
    if (const auto stored = library ? storePose(ctx, script, memory) : std::nullopt) {
        reply = *stored;
        *library = memory.poses;
    } else {
        Script run(ctx, script, &memory);
        run.step(-1);
        reply = run.reply();
    }
    return reply;
}

QString syntax()
{
    return QStringLiteral(
        "One operation a line, all lines one undo step, on error nothing changes. Page 0..1000 both ways "
        "(grid N first for another), decimals fine.\n"
        "Layers: ly+ NAME vec|ras [op=60 blend=multiply clip in=ID above=ID]; ly ID; lay ID options.\n"
        "Frames: fr N, + next, len N, held, new.\n"
        "Shapes (filled): D svg-path; F x y ...; O x1 y1 x2 y2; R x y w h [corner].\n"
        "Lines: P x y ...; S x y pressure0-9 ...; C x y p (cx cy cx cy x y p)+. They curve through their points.\n"
        "Style, stays: col #RRGGBB[AA]; sz px [thinnest px]; op 0-100; fill lin x1 y1 x2 y2 0 #a 1 #b | rad cx cy r 0 #a 1 #b "
        "| none | on | odd; out #c px | none; br ID [flow=.3 hard=0 ...] | -; soft px, in PATH|none and mode "
        "over|behind|erase on ras; cap, join; tag NAME.\n"
        "Edit by id, tag or last: move IDS dx dy; turn IDS deg; size IDS %; paint IDS #c; width IDS px; rep ID "
        "MARK; z IDS top|bottom|up|down; cp IDS dx dy; rm IDS.\n"
        "Comics: panel, tone, lines (wp_help comic). Painted art and page: filter, colours, trace, inbetween, align, "
        "canvas (art). The cut: cut, flag, ease, timeline, playback, correction, layerset, optimize (cut).\n"
        "Rulers: ruler X Y DEG [step=15 golden=PX layer=ID]; ruler list; ruler rm N|all.\n"
        "Also: fx+ ID key=v, mask hide|show ... mask end, live; get WHAT; check (alone: faults of the picture; "
        "among lines: only test); workspace NAME.\n"
        "Selection area: sel rect|poly|lasso X Y ... [add|sub|and], sel fill|clear|copy|invert|none|grow|feather N.\n"
        "More: wp_help art|cut|layers|brushes|selection|shading|animation|rig|lettering|3d|nodes|nature|production|files|desktop.");
}

QString syntaxMore(const QString &topic)
{
    static const QMap<QString, QString> all {
        { "rig", rigHelp() },
        { "art", artHelp() },
        { "cut",
            QStringLiteral(
                "cut title|episode|part|scene|cut|artist|memo TEXT, cut slate 1; flag FRAME NAME|-; ease FROM TO OUT% IN% "
                "shapes the keys of the current layer; playback normal|reverse|pingpong|offset N|fixed FRAME; correction "
                "director|episode|chief|ROLE [AUTHOR]; layerset save|show|remove NAME, layerset render; background "
                "#RRGGBB; timeline add|show|rename|remove NAME; retime FRAMES [FPS]; stretch FROM TO LENGTH; celfx FROM TO "
                "EFFECT k=v and celmove FROM TO DX DY [SCALE% DEG] change the drawings of those frames; optimize drops "
                "unused and doubled drawings and colours; check [FRAME] finds usual faults, "
                "check spec NAME holds the project against delivery rules (an error lists the names).") },
        { "layers",
            QStringLiteral(
                "ly+ NAME vec|ras options makes a layer on top; vec holds lines and fills you can edit by id, ras "
                "holds paint. A drawing has four levels: art line (usual), art colour under it, art over, art under choose where "
                "the next marks go; colouring and line commands need fills on colour and outlines on line. lay ID|. options changes one: op=0-100 blend=NAME clip lock alpha (keeps "
                "transparency) draft ref hide show in=GROUP above=ID below=ID; a minus turns off (-clip). lay- ID "
                "removes. add group NAME makes a group. mask hide, marks, mask end: paints away parts of the "
                "layer (mask show: only what is painted stays); soft and op work there. fx+ gaussian-like and 73 "
                "other effects: wp_help fx; fx 0 radius=8 @12 sets a keyframe on frame 12; fx- 0. "
                "Look at one layer: wp_see layer ID. Pages (parts, slides): pg N, pg+ [NAME], pg-, pg height PX, "
                "pg name TEXT, pg notes TEXT; wp_get pages, wp_see strip true.") },
        { "brushes",
            QStringLiteral(
                "br ID chooses a brush for P S C lines, br - the plain pencil. Settings after it, for this script "
                "only: %1. sz after br changes its size too. On ras layers brushes have texture, soft edges, "
                "build-up (flow) and mixing; on vec layers they give the line its width. Pressure 0-9 follows the "
                "brush. t MS after a line sets how long the gesture took. List: wp_help brush, wp_get brush ID.") },
        { "selection",
            QStringLiteral(
                "sel rect X Y W H, sel poly X Y X Y X Y ..., sel lasso X Y ... (magnetic: keeps to the edges of "
                "what is drawn, so rough points a little outside a shape are enough); add|sub|and at the end "
                "combines. Then sel fill (current colour), clear, copy (pixels to a new layer), invert, grow|shrink|feather "
                "PX, none. Replies give the box. While something is selected marks are refused: end with sel "
                "none. set view.snapToObjects 1 makes moves on the desktop snap; run view.selectionBar toggles "
                "the bar under a selection.") },
        { "shading",
            QStringLiteral(
                "Soft shadow on a character: draw the flats on a vec layer, then ly+ Shade ras clip blend=multiply, "
                "col, soft 20, D or a br airbrush line: clip keeps it inside the flats below. Light: blend=screen "
                "or addglow. fill lin/rad ramps for skies, metal, cheeks; stops may be transparent (#RRGGBBAA). in "
                "PATH limits paint to a shape, mode erase takes away, fx+ blur radius=6 softens a whole layer.") },
        { "animation",
            QStringLiteral(
                "> dx dy repeats the frame's marks on the next, moved (or one pair a point); * N dx dy N times; "
                "@ dx dy (point dx dy)+ with single points moved more; T dx dy channels : samples, e.g. T 1 0 y y2,5 "
                ": 0 3 1 -3. Used again and again (a wing beat, a tree): sym+ NAME turns the current layer into a "
                "symbol, sym NAME at X Y scale=.5 loop|once|hold=F places it; wp_get symbols. def NAME, then marks: a pose; vary NAME BASE y1,3=2; use NAME dx dy [%]; cycle A,B "
                "frames x y dx dy; tween A B frames x y dx dy; seq NAME A,B. hold END keeps a drawing. key FRAME "
                "x|y|rot|sx|sy|opacity VALUE moves the layer, cam the camera. Camera: cam look X Y ZOOM% keys "
                "this frame; cam follow ID|off close= dead= border=bg from= to=; cam preset push-in|pan-right|"
                "handheld... from= to=; wp_get cam. Far layers: key FRAME z 1000. "
                "Sound: snd+ NAME.wav [at=F] [gain=100] [track=NAME] brings a file of the MCP folder; snd N at=F from=F len=F gain=80 "
                "fade=4,12 split=F del; trk N|NAME gain= mute|unmute solo|unsolo name= del; mouths TRACK on=LAYER "
                "to=CLOSED,SMALL,OPEN,WIDE,ROUND,TEETH shows drawings by what is said; wp_get sound. Shots are pages: shot split F, "
                "shot join N, shot len N F, shot does|says|note N TEXT, wp_get shots. render NAME.mp4 [A-B] has the sound. "
                "note FROM TO PAN|T.U.|TEXT|- marks frames.") },
        { "comic",
            QStringLiteral(
                "Panels: panel X1 Y1 X2 Y2 [gap=px[,px] line=px|none round=px hand=0-100 col=#c] makes a framed "
                "folder and chooses its empty layer: what you draw next stays inside. panel layout "
                "one|two|three|four|six|top-wide|bottom-wide|slant|strip-even|strip-beats|strip-pairs fills the "
                "page. panel cut ID X1 Y1 X2 Y2 parts it along a line; panel join ID ID; panel set ID line= "
                "round= hand=; panel list. Screentone: tone [dots|lines|crosses|sand] [lpi= angle= density=grey|0-100 col=#c] "
                "shows the current layer as a screen (paint it in grey; darker is denser); tone off. Effect lines, on an "
                "adjustable layer of their own, in col: lines focus X Y RX RY [count= length= vary= width= taper= "
                "bundle= style=flash shape=box]; lines speed X1 Y1 X2 Y2 [half=px bend=px style=rain gap=].") },
        { "nodes",
            QStringLiteral(
                "Compositing with nodes, for finishing a shot; layers stay the normal way. nodes make builds the graph "
                "that gives the layers' picture; nodes look NAME adds a finished look (softGlow window dusk rain memory "
                "neon oldFilm focus); nodes tidy, nodes remove. wp_get nodes lists ids (n3...). node+ TYPE [NAME] "
                "[key=value]: layer layer=L3, blend mode=screen strength=60, matte from=0 grow=4 soften=8 invert=on, "
                "colour fill=1 colour=#ffd090 colour2=#00000000 angle=40, move x= y= turn= size=, time mode=0 shift=-2, "
                "switch which=2, output NAME (a further pass in exports), group of=n2,n3, or any effect id (glow "
                "radius=30). Lines in the same breath: below= above= mask= picture=nID; into=nID puts it into the line "
                "before that node (into= the output changes the whole picture). link FROM TO [input]; unlink TO "
                "[input]; node ID key=value [@FRAME] off on delete. See one node: wp_see node=nID. A glow from one "
                "layer only, nT being what feeds the output: node+ layer layer=L3 (n11); node+ glow picture=n11 "
                "(n12); node+ blend mode=screen below=nT above=n12 into=nOUT.") },
        { "lettering",
            QStringLiteral(
                "On vec layers. Speech balloon: bal X1 Y1 X2 Y2 \"TEXT\" [shape=oval|round|box|cloud|burst|wavy|"
                "whisper|none tail=X,Y|none style=speech|thought|shout|whisper|narration|sfx size=px font=\"NAME\" "
                "bold italic align= fit=balloon|text|off out=#c,px col=#c fill=#c line=#c lw=px]. The balloon grows "
                "to its words unless fit says otherwise. Plain text, X Y its top left: txt X Y SIZE \"TEXT\" [font= "
                "bold italic align=left|centre|right width=px out=#c,px vertical col=#c]. Coordinates are grid units, "
                "sizes page pixels; \\n is a new line, \\\" a quote. The reply's ids name them: say ID \"NEW\" changes "
                "the words and fits again; move turn size cp z rm act on the whole balloon; obj ID describes it; "
                "wp_get texts [PAGE|all] lists every text, for translation.") },
        { "files",
            QStringLiteral(
                "Written to the MCP folder that the user chose; replies name the file. render NAME.png [FRAME|A-B] "
                "[x2 or 3840x2160] [alpha] [layer=ID] at full size; render NAME.mp4|mov|webm|gif|apng|webp|wav [A-B] [x0.5] a film or its sound; render "
                "NAME.jpg|psd|svg|tga|tif|exr|cels [A-B] pictures, NAME.xdts|csv|pdf the timesheet, NAME.oca|tnz|wpkg for "
                "other studios, NAME.cbz|epub [rtl] a comic book, NAME.png|jpg|pdf strip [height=1280], NAME.pdf|png slides, NAME.pdf storyboard. import "
                "NAME.ext brings in a picture (sequence for numbered ones, fill, linked), a comic book, film, psd (cels|flatten), clip, xdts, "
                "tnz, oca, fla, wpkg, a colour set or brushes. save PATH the project gets this file (save: again; autosave on 20|off; save copy NAME); "
                "new illustration|animation|webtoon|slides [WxH] [fps=24] [frames=48] starts a project, open NAME.wpro opens one, "
                "each in a tab of its own (discard at the end: in place of the one in front); wp_get projects lists the tabs, "
                "tab N|NAME shows one, close [N] [discard] closes one; bring NAME.wpro [turn|strip|scenes] [hold=48] [fit=width|whole|none] "
                "[pages=1-5] puts the pages of a drawing or webtoon into this animation. checkpoint [NAME], restore NAME, checkpoints. Large ones answer when done. wp_see is for looking.") },
    };
    const QString text = all.value(topic);
    return topic == QLatin1String("brushes") ? text.arg(brushKeys()) : text;
}

} // namespace wp::agent
