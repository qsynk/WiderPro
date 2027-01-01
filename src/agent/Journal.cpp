#include "agent/Journal.h"

#include "app/ActionManager.h"
#include "app/Preferences.h"
#include "canvas/CanvasView.h"
#include "core/BrushLibrary.h"
#include "core/Document.h"
#include "core/DrawingDelta.h"
#include "io/ProjectIO.h"
#include "tools/ToolManager.h"
#include "tools/inkpaint/FillOps.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QIODevice>
#include <QJsonDocument>
#include <QTimer>

#include <set>
#include <utility>

namespace wp::agent {
namespace {
    QHash<Document *, Journal *> journals;
    QByteArray digest(const QByteArray &state)
    {
        return QCryptographicHash::hash(state, QCryptographicHash::Sha256);
    }

    QByteArray encode(const QVector<ToolEvent> &points)
    {
        QByteArray bytes;
        QDataStream s(&bytes, QIODevice::WriteOnly);
        s.setVersion(QDataStream::Qt_6_5);
        for (const auto &p : points)
            s << p.stagePos << p.viewPos << p.pressure << p.rawPressure << p.tiltX << p.tiltY
              << p.rotation << p.isTablet << p.isEraserTip << int(p.button) << int(p.buttons)
              << int(p.modifiers) << p.timestampMs;
        return bytes;
    }
}

QVector<ToolEvent> Journal::decode(const QByteArray &bytes)
{
    QDataStream s(bytes);
    s.setVersion(QDataStream::Qt_6_5);
    QVector<ToolEvent> out;
    while (!s.atEnd()) {
        ToolEvent p;
        int button = 0, buttons = 0, mods = 0;
        s >> p.stagePos >> p.viewPos >> p.pressure >> p.rawPressure >> p.tiltX >> p.tiltY
            >> p.rotation >> p.isTablet >> p.isEraserTip >> button >> buttons >> mods
            >> p.timestampMs;
        if (s.status() != QDataStream::Ok)
            return { };
        p.button = Qt::MouseButton(button);
        p.buttons = Qt::MouseButtons(buttons);
        p.modifiers = Qt::KeyboardModifiers(mods);
        out << p;
    }
    return out;
}

bool Replay::apply(const Step &s)
{
    if (s.number <= 0 || (!s.checkpoint && (s.number != m_number + 1 || !m_number)))
        return false;
    if (ProjectState::isEncoded(s.delta) || (s.delta.isEmpty() && m_state.isEmpty())) {
        // The hash of a step covers its bytes and, through the previous hash,
        // everything since the checkpoint. A step without changes keeps it.
        const auto hash = s.delta.isEmpty() ? m_hash
            : digest(s.checkpoint ? s.delta : m_hash + s.delta);
        if (hash.isEmpty() || hash != s.hash)
            return false;
        const auto find = [&](const QByteArray &id) {
            auto png = s.blobs.value(id);
            if (png.isEmpty())
                png = m_blobs.value(id);
            return png.isEmpty() && m_find ? m_find(id) : png;
        };
        if (!s.delta.isEmpty() && !m_parts.apply(s.delta, find))
            return false;
        m_blobs.insert(s.blobs);
        m_state.clear();
        m_hash = hash;
        m_number = s.number;
        return true;
    }
    // Recordings from before the format above: one text for the whole project.
    auto next = m_state;
    if (s.checkpoint)
        next = s.delta;
    else if (!s.delta.isEmpty()) {
        QDataStream stream(s.delta);
        quint32 first = 0, last = 0;
        stream >> first >> last;
        if (stream.status() != QDataStream::Ok || qint64(first) + last > next.size())
            return false;
        next = next.left(first) + s.delta.mid(8) + next.right(last);
    }
    if (next.isEmpty() || digest(next) != s.hash)
        return false;
    m_state = std::move(next);
    m_parts = {};
    m_hash = s.hash;
    m_number = s.number;
    return true;
}

QByteArray Replay::project() const
{
    return m_state.isEmpty() ? m_parts.projectJson() : m_state;
}

std::unique_ptr<Scene> Replay::scene(int frame) const
{
    return m_state.isEmpty()
        ? m_parts.scene(frame)
        : io::sceneFromJson(QJsonDocument::fromJson(m_state).object());
}

Journal *Journal::active(Document *doc)
{
    return journals.value(doc);
}
AgentScope::AgentScope(Document *d)
    : m_journal(Journal::active(d))
{
    if (m_journal) {
        m_previous = m_journal->ai;
        m_journal->ai = true;
    }
}
AgentScope::~AgentScope()
{
    if (m_journal)
        m_journal->ai = m_previous;
}

Journal::Journal(AppContext c, Sink sink, Executor run)
    : m_doc(c.doc)
    , m_run(std::move(run))
{
    auto *d = c.doc;
    if (!d || !sink || active(d))
        return;
    m_work = std::make_shared<Work>();
    m_work->sink = std::move(sink);
    m_clock.start();
    m_good = true;
    journals.insert(d, this);
    connect(d, &QObject::destroyed, this, [this, d] {
        journals.remove(d);
        m_good = false;
    });
    connect(d, &Document::projectReplaced, this, [this] { m_good = false; });
    checkpoint("start");
    connect(d->undoStack(), &QUndoStack::indexChanged, this, [this](int index) {
        if (!m_inTool)
            append("edit " + QString::number(index), true);
    });
    connect(d, &Document::currentFrameChanged, this,
        [this](int f) { note("fr " + QString::number(f + 1)); });
    connect(d, &Document::currentLayerChanged, this,
        [this](Uid l) { note("ly " + QString::number(l)); });
    connect(d, &Document::currentColorChanged, this,
        [this](ColorId i) { note("cur " + QString::number(i)); });
    connect(d, &Document::currentArtLayerChanged, this,
        [this](ArtLayer a) { note("art " + QString::number(int(a))); });
    connect(d, &Document::onionSkinChanged, this, [this, d] {
        auto o = d->onionSkin();
        note(
            QString("onion %1 %2 %3 %4").arg(o.enabled).arg(o.previous).arg(o.next).arg(o.opacity));
    });
    connect(d, &Document::viewOptionsChanged, this, [this, d] {
        auto v = d->viewOptions();
        note(QString("view grid %1 guides %2 light %3")
                .arg(v.showGrid)
                .arg(v.showGuides)
                .arg(v.lightTable));
    });
    if (c.canvas)
        connect(c.canvas, &CanvasView::viewChanged, this, [this, v = c.canvas] {
            if (m_clock.elapsed() - m_view < 50)
                return;
            m_view = m_clock.elapsed();
            auto xf = v->stageToView();
            note(QString("view %1 %2 %3 %4 %5")
                    .arg(xf.dx())
                    .arg(xf.dy())
                    .arg(v->zoom())
                    .arg(v->rotation())
                    .arg(v->isMirrored()));
        });
    if (c.tools)
        connect(c.tools, &ToolManager::currentToolChanged, this, [this](Tool *t) {
            if (t)
                note("tool " + t->id());
        });
    for (const auto &info : ActionManager::instance()->all())
        if (info.action)
            connect(info.action, &QAction::triggered, this,
                [this, id = info.id] { note("run " + id); });
    connect(BrushLibrary::instance(), &BrushLibrary::currentPresetChanged, this,
        [this](QString, QString id) { note("br " + id); });
    connect(BrushLibrary::instance(), &BrushLibrary::presetChanged, this, [this](QString id) {
        if (!good() || m_paused)
            return;
        if (auto *b = BrushLibrary::instance()->preset(id)) {
            auto o = b->toJson();
            for (auto k : o.keys())
                if (!o.value(k).isDouble() && !o.value(k).isBool())
                    o.remove(k);
            note("brush " + QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)));
        }
    });
    auto *prefs = Preferences::instance();
    connect(prefs, &Preferences::changed, this, [this, prefs](QString key) {
        const auto v = prefs->value(key);
        if (key == "pen/pressureCurve")
            note("set pref.pen/pressureCurve "
                + QString::fromUtf8(
                    QJsonDocument(prefs->pressureCurve().toJson()).toJson(QJsonDocument::Compact)));
        else if (key == "appearance/theme" || key == "onion/previous" || key == "onion/next")
            note("set pref." + key + " " + v.toString());
        else if ((key.startsWith("pen/") || key.startsWith("drawing/") || key.startsWith("view/")
                     || key.startsWith("appearance/") || key.startsWith("editing/")
                     || key.startsWith("scene/"))
            && (v.typeId() == QMetaType::Double || v.typeId() == QMetaType::Int
                || v.typeId() == QMetaType::Bool))
            note("set pref." + key + " "
                + (v.typeId() == QMetaType::Bool ? QString::number(v.toBool()) : v.toString()));
    });
}

Journal::~Journal()
{
    if (active(m_doc) == this)
        journals.remove(m_doc);
}

void Journal::pause(bool on)
{
    if (on == m_paused)
        return;
    m_points.clear();
    m_paused = on;
    if (!on)
        checkpoint("resume");
}
void Journal::note(QString action)
{
    append(action);
}
void Journal::checkpoint(QString action)
{
    append(action, true, true);
}

// Compares the drawings with those of the previous step. Unchanged artwork is
// recognised by its shared data, and layers whose change counter did not move
// are skipped, so this costs microseconds in a project of any size.
StateChange Journal::takeChange(bool full)
{
    StateChange change;
    change.checkpoint = full;
    const Scene &scene = m_doc->scene();
    const bool everything = full || m_doc->sceneGeneration() != m_sceneGeneration;
    m_sceneGeneration = m_doc->sceneGeneration();
    if (full)
        m_known.clear();
    std::set<std::pair<QString, Uid>> seen;
    const auto keep = [](Drawing d) {
        // Paths compute and store their bounds when first asked, so another
        // thread needs its own copies.
        fillops::detachDrawingPaths(d);
        return d;
    };
    const auto visit = [&](const Scene &s) {
        s.forEachLayer([&](Layer *layer) {
            const auto id = std::pair(s.timelineName, layer->uid);
            const auto generation = m_doc->layerGeneration(layer->uid);
            KnownLayer &known = m_known[id];
            if (everything)
                seen.insert(id);
            else if (known.generation == generation)
                return;
            known.generation = generation;
            for (auto it = known.drawings.begin(); it != known.drawings.end();) {
                if (layer->drawings.contains(it->first)) {
                    ++it;
                } else {
                    change.drawings.append(
                        StateChange::Item { { s.timelineName, layer->uid, it->first }, std::nullopt });
                    it = known.drawings.erase(it);
                }
            }
            for (const auto &[name, drawing] : layer->drawings) {
                const auto old = known.drawings.find(name);
                if (old != known.drawings.end() && sameArtwork(old->second, drawing))
                    continue;
                known.drawings.insert_or_assign(name, drawing);
                change.drawings.append(
                    StateChange::Item { { s.timelineName, layer->uid, name }, keep(drawing) });
            }
        });
    };
    visit(scene);
    for (const auto &[name, other] : scene.otherTimelines)
        visit(*other);
    if (everything) { // Deleted layers and timelines
        for (auto it = m_known.begin(); it != m_known.end();) {
            if (seen.contains(it->first)) {
                ++it;
                continue;
            }
            for (const auto &[name, drawing] : it->second.drawings)
                change.drawings.append(
                    StateChange::Item { { it->first.first, it->first.second, name }, std::nullopt });
            it = m_known.erase(it);
        }
    }
    auto copy = scene.snapshotForFrame(m_doc->currentFrame());
    fillops::detachScenePaths(*copy);
    change.scene = std::move(copy);
    return change;
}

// About how much artwork `change` keeps alive once the document moves on.
int Journal::heldKb(const StateChange &change)
{
    qint64 bytes = 16 * 1024;
    const auto add = [&](const ArtContent &art) {
        bytes += art.bitmap.image.sizeInBytes()
            + (art.strokes.size() + art.fills.size()) * qint64(sizeof(VectorStroke));
    };
    if (!change.checkpoint) // A checkpoint shares the document's own artwork
        for (const auto &item : change.drawings) {
            if (!item.drawing)
                continue;
            for (const ArtContent &art : item.drawing->art)
                add(art);
            for (const auto &[uid, art] : item.drawing->subArt)
                add(art);
        }
    return int(std::min<qint64>(bytes / 1024, kMaxWaitingKb));
}

void Journal::process(Work &work, Step &step, StateChange &change)
{
    if (!work.good)
        return;
    if (change.scene) {
        step.delta = work.state.encode(change, &step.blobs);
        if (step.delta.isEmpty()) {
            work.good = false;
            return;
        }
        work.hash = digest(step.checkpoint ? step.delta : work.hash + step.delta);
    }
    step.hash = work.hash;
    if (!work.sink(step))
        work.good = false;
}

void Journal::append(QString action, bool changed, bool full, QByteArray pen)
{
    if (!good() || m_paused || !m_doc)
        return;
    const auto now = m_clock.elapsed();
    full |= now - m_full >= 600000;
    Step step;
    step.number = ++m_count;
    step.frame = m_doc->currentFrame();
    step.undo = m_doc->undoStack()->index();
    step.ms = now - m_last;
    step.ai = ai;
    step.action = action;
    step.checkpoint = full;
    step.pen = std::move(pen);
    m_last = now;
    StateChange change;
    if (changed || full) {
        if (full)
            m_full = now;
        change = takeChange(full);
        // One picture per stroke and checkpoint. In a fast batch (a script
        // draws hundreds of strokes per second) only some strokes get one.
        if (full || (!step.pen.isEmpty() && m_work->waiting < 8))
            step.picture = change.scene;
    }
    const int kb = heldKb(change);
    m_work->room.acquire(kb);
    ++m_work->waiting;
    auto job = [work = m_work, kb, step = std::move(step), change = std::move(change)]() mutable {
        process(*work, step, change);
        step = {};
        change = {};
        --work->waiting;
        work->room.release(kb);
    };
    if (m_run)
        m_run(std::move(job));
    else
        job();
}

void Journal::dispatch(Tool *tool, void (Tool::*method)(const ToolEvent &), const ToolEvent &e)
{
    QPointer<Journal> j = active(tool->document());
    if (!j || !j->good() || j->m_paused) {
        (tool->*method)(e);
        return;
    }
    if (method == &Tool::press || method == &Tool::doubleClick)
        j->m_points.clear();
    j->m_points.append(e);
    auto id = tool->id();
    j->m_inTool = true;
    (tool->*method)(e);
    if (!j)
        return;
    j->m_inTool = false;
    if (method == &Tool::release || method == &Tool::doubleClick) {
        auto points = std::exchange(j->m_points, { });
        if (points.isEmpty())
            return;
        const auto curve = Preferences::instance()->pressureCurve().toJson();
        j->append(QString("S#%1 %2 seed=12345 curve=").arg(j->m_count + 1).arg(id)
                + QString::fromUtf8(QJsonDocument(curve).toJson(QJsonDocument::Compact)),
            true, false, encode(points));
    }
}
} // namespace wp::agent
