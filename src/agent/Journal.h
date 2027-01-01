#pragma once
#include "agent/ProjectState.h"
#include "panels/PanelRegistry.h"
#include "tools/Tool.h"

#include <QElapsedTimer>
#include <QPointer>
#include <QSemaphore>

#include <atomic>
#include <functional>
#include <map>
#include <memory>

namespace wp::agent {
struct Step {
    int number = 0, frame = 0, undo = 0;
    qint64 ms = 0;
    bool ai = false, checkpoint = false;
    QString action;
    QByteArray delta, hash, pen;
    Blobs blobs; // Pictures that `delta` mentions for the first time
    // While recording: what to draw for this step's picture (may be null).
    std::shared_ptr<const Scene> picture;
};

class Replay {
public:
    // Where to look for pictures that are not in the steps themselves.
    using Find = ProjectState::Find;
    explicit Replay(Find find = {})
        : m_find(std::move(find))
    {
    }
    void setSource(Find find) { m_find = std::move(find); }
    bool apply(const Step &step);
    // The same for a step that changed something, when all steps between it
    // and the last one changed nothing and are left out.
    bool applyChange(const Step &step);
    // Everything but the drawings, as text, and a number that moves with it.
    QByteArray outline() const;
    quint64 outlineRevision() const;
    QByteArray project() const; // The whole project file at this step
    std::unique_ptr<Scene> scene(int frame) const; // Enough of it to draw `frame`
    int number() const { return m_number; }

private:
    bool take(const Step &step, bool gaps);
    Find m_find;
    Blobs m_blobs;
    ProjectState m_parts;
    QByteArray m_state; // Older recordings: the whole project as one text
    QByteArray m_hash;
    mutable std::shared_ptr<const Scene> m_old; // Parsed m_state
    quint64 m_oldRevision = 0;
    int m_number = 0;
};

// Records every change of a document. The UI thread only notes what changed,
// sharing the artwork; `run` decides where the rest happens (serializing,
// drawing pictures and the sink). Without it everything runs at once.
class Journal : public QObject {
public:
    using Sink = std::function<bool(const Step &)>;
    // Must run the jobs one after another in order.
    using Executor = std::function<void(std::function<void()>)>;
    Journal(AppContext c, Sink sink, Executor run = {});
    ~Journal() override;
    static Journal *active(Document *doc);
    bool good() const { return m_good && (!m_work || m_work->good); }
    bool paused() const { return m_paused; }
    int count() const { return m_count; } // Steps so far, written or still waiting
    void pause(bool on);
    void note(QString action);
    void checkpoint(QString action);
    // A stroke drawn for a connected client: the pen's movements, without a
    // copy of the artwork. The picture follows when its undo step is complete.
    void stroke(const QString &tool, const QVector<ToolEvent> &points);
    static void dispatch(Tool *tool, void (Tool::*method)(const ToolEvent &), const ToolEvent &e);
    static QVector<ToolEvent> decode(const QByteArray &bytes);
    bool ai = false;

private:
    // Shared with the jobs, which may outlive the journal.
    struct Work {
        Sink sink;
        ProjectState state;
        QByteArray hash;
        std::atomic<bool> good { true };
        std::atomic<int> waiting { 0 };
        QSemaphore room { kMaxWaitingKb };
    };
    // Artwork that waiting steps may keep alive. When this is full the window
    // waits: pictures are dropped long before that, strokes never.
    static constexpr int kMaxWaitingKb = 256 * 1024;
    void append(QString action, bool changed = false, bool full = false, QByteArray pen = { });
    StateChange takeChange(bool full);
    static int heldKb(const StateChange &change);
    std::shared_ptr<const Scene> pictureOfNow() const;
    QString strokeLine(const QString &tool) const;
    static void process(Work &work, Step &step, StateChange &change);

    QPointer<Document> m_doc;
    Executor m_run;
    std::shared_ptr<Work> m_work;
    // The drawings of the previous step, sharing their artwork with it.
    struct KnownLayer {
        quint64 generation = 0;
        std::map<QString, Drawing> drawings;
    };
    std::map<std::pair<QString, Uid>, KnownLayer> m_known;
    quint64 m_sceneGeneration = 0;
    QElapsedTimer m_clock;
    qint64 m_last = 0, m_full = 0, m_view = -100;
    int m_count = 0;
    bool m_good = false, m_paused = false, m_inTool = false;
    QVector<ToolEvent> m_points;
};

class AgentScope {
public:
    explicit AgentScope(Document *d);
    ~AgentScope();

private:
    QPointer<Journal> m_journal;
    QPointer<Document> m_doc;
    bool m_previous = false;
};
} // namespace wp::agent
