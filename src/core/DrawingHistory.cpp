#include "core/DrawingHistory.h"

#include "core/Document.h"
#include "core/DrawingDelta.h"
#include "core/Scene.h"
#include "io/ProjectContainer.h"

#include <QDateTime>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <atomic>

namespace wp {

namespace {

    std::atomic<qint64> s_limit { qint64(DrawingHistory::kDefaultMegabytes) * 1024 * 1024 };

    QString key(Uid layer, const QString &name) { return QString::number(layer, 16) + QLatin1Char('/') + name; }

    void eachTimeline(const Scene &scene, const std::function<void(const DrawingHistory &)> &fn)
    {
        fn(scene.history);
        for (const auto &[name, other] : scene.otherTimelines)
            fn(other->history);
    }

} // namespace

DrawingState::DrawingState(const Drawing &drawing, Uid layer, const QString &name, qint64 when, quint64 id)
    : layer(layer)
    , name(name)
    , when(when)
    , id(id)
{
    // The copy shares the artwork; whoever edits it next gets their own.
    m_future = QtConcurrent::run(QThreadPool::globalInstance(), [drawing] { return io::packDrawingState(drawing); });
}

DrawingState::DrawingState(const QByteArray &packed, Uid layer, const QString &name, qint64 when, quint64 id)
    : layer(layer)
    , name(name)
    , when(when)
    , id(id)
    , m_packed(packed)
{
}

QByteArray DrawingState::packed() const
{
    if (!m_future.isValid())
        return m_packed;
    QFuture<QByteArray> f = m_future;
    return f.result();
}

std::optional<Drawing> DrawingState::drawing() const
{
    auto d = io::unpackDrawingState(packed());
    if (d)
        d->name = name;
    return d;
}

QVector<DrawingStatePtr> DrawingHistory::of(Uid layer, const QString &name) const
{
    QVector<DrawingStatePtr> out;
    for (auto it = states.crbegin(); it != states.crend(); ++it)
        if ((*it)->layer == layer && (*it)->name == name)
            out << *it;
    return out;
}

void DrawingHistory::rename(Uid layer, const QString &from, const QString &to)
{
    for (DrawingStatePtr &s : states)
        if (s->layer == layer && s->name == from)
            s = std::make_shared<const DrawingState>(s->packed(), layer, to, s->when, s->id);
    if (since.contains(key(layer, from)))
        since.insert(key(layer, to), since.take(key(layer, from)));
}

void DrawingHistory::setLimit(qint64 bytes) { s_limit = std::max<qint64>(bytes, 0); }
qint64 DrawingHistory::limit() { return s_limit; }

namespace history {

    quint64 newId()
    {
        static std::atomic<quint64> next { 1 };
        return next++;
    }

    qint64 bytes(const Scene &scene)
    {
        qint64 total = 0;
        eachTimeline(scene, [&total](const DrawingHistory &h) {
            for (const DrawingStatePtr &s : h.states)
                total += s->bytes();
        });
        return total;
    }

    namespace {

        // Two states of one drawing in a row with the same bytes are one.
        void dropRepeats(DrawingHistory &h)
        {
            QHash<QString, DrawingStatePtr> last;
            for (int i = 0; i < h.states.size(); ++i) {
                const DrawingStatePtr s = h.states[i];
                const QString k = key(s->layer, s->name);
                const DrawingStatePtr before = last.value(k);
                if (before && before->packed() == s->packed())
                    h.states.removeAt(i--);
                else
                    last.insert(k, s);
            }
        }

    } // namespace

    void trim(Scene &scene)
    {
        dropRepeats(scene.history);
        qint64 total = bytes(scene);
        while (total > DrawingHistory::limit()) {
            DrawingHistory *oldest = nullptr;
            const auto look = [&oldest](DrawingHistory &h) {
                if (!h.states.isEmpty() && (!oldest || h.states.first()->when < oldest->states.first()->when))
                    oldest = &h;
            };
            look(scene.history);
            for (auto &[name, other] : scene.otherTimelines)
                look(other->history);
            if (!oldest)
                return;
            total -= oldest->states.first()->bytes();
            oldest->states.removeFirst();
        }
        if (DrawingHistory::limit() == 0) {
            scene.history.states.clear();
            for (auto &[name, other] : scene.otherTimelines)
                other->history.states.clear();
        }
    }

    bool keep(Scene &scene, Uid layer, const QString &name, const Drawing &drawing)
    {
        if (DrawingHistory::limit() <= 0 || drawing.isEmpty())
            return false;
        trim(scene); // What was packed since the last time
        DrawingHistory &h = scene.history;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        h.since.insert(key(layer, name), { now, 0 });
        h.states.append(std::make_shared<const DrawingState>(drawing, layer, name, now, newId()));
        return true;
    }

    void record(Scene &scene, Uid layer, const QString &name, const std::optional<Drawing> &before,
        const std::optional<Drawing> &after)
    {
        if (!before || before->isEmpty() || DrawingHistory::limit() <= 0)
            return;
        DrawingHistory &h = scene.history;
        const auto it = h.since.find(key(layer, name));
        const bool gone = !after || after->isEmpty(); // Deleted or cleared
        if (it != h.since.end() && !gone && ++it->edits < DrawingHistory::kEdits
            && QDateTime::currentMSecsSinceEpoch() - it->when < DrawingHistory::kPause)
            return;
        // Renamed: the drawing is still there under another name.
        if (gone)
            if (const Layer *l = scene.findLayer(layer))
                for (const auto &[other, d] : l->drawings)
                    if (other != name) {
                        Drawing same = d;
                        same.name = before->name;
                        if (sameArtwork(same, *before))
                            return;
                    }
        keep(scene, layer, name, *before);
    }

    DrawingStatePtr find(const Scene &scene, quint64 id)
    {
        for (const DrawingStatePtr &s : scene.history.states)
            if (s->id == id)
                return s;
        return {};
    }

    bool keepCurrent(Document &doc)
    {
        Layer *l = doc.currentLayer();
        const Drawing *d = doc.currentDrawing();
        if (!l || !d)
            return false;
        const auto kept = doc.scene().history.of(l->uid, d->name);
        if (!keep(doc.scene(), l->uid, d->name, *d))
            return false;
        // The same state twice says nothing.
        if (!kept.isEmpty() && kept.first()->packed() == doc.scene().history.states.last()->packed()) {
            doc.scene().history.states.removeLast();
            return false;
        }
        // Worth saving, although no picture changed.
        doc.undoStack()->resetClean();
        doc.notifyDrawingChanged(l->uid, d->name);
        return true;
    }

    bool putBack(Document &doc, quint64 id, QString *why)
    {
        const auto fail = [why](const QString &text) {
            if (why)
                *why = text;
            return false;
        };
        const DrawingStatePtr state = find(doc.scene(), id);
        Layer *l = state ? doc.layer(state->layer) : nullptr;
        if (!l)
            return fail(Document::tr("That version is no longer there."));
        if (l->isEffectivelyLocked())
            return fail(Document::tr("The layer is locked."));
        const auto drawing = state->drawing();
        if (!drawing)
            return fail(Document::tr("That version is damaged."));
        if (const Drawing *now = l->findDrawing(state->name))
            keep(doc.scene(), l->uid, state->name, *now);
        doc.setDrawing(l->uid, *drawing, Document::tr("Put Back Earlier Drawing"));
        return true;
    }

} // namespace history

} // namespace wp
