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
    QByteArray project() const; // The whole project file at this step
    std::unique_ptr<Scene> scene(int frame) const; // Enough of it to draw `frame`
    int number() const { return m_number; }

private:
    Find m_find;
    Blobs m_blobs;
    ProjectState m_parts;
    QByteArray m_state; // Older recordings: the whole project as one text
    QByteArray m_hash;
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
    void pause(bool on);
    void note(QString action);
    void checkpoint(QString action);
    void change(QString action) { append(action, true); }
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
    // Artwork that waiting steps may keep alive. Strokes on a line layer are
    // small, so a script can queue thousands and the window never waits.
    static constexpr int kMaxWaitingKb = 1024 * 1024;
    void append(QString action, bool changed = false, bool full = false, QByteArray pen = { });
    StateChange takeChange(bool full);
    static int heldKb(const StateChange &change);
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
    bool m_previous = false;
};
} // namespace wp::agent
