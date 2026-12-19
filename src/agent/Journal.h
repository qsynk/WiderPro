#pragma once
#include "panels/PanelRegistry.h"
#include "tools/Tool.h"

#include <QElapsedTimer>
#include <QPointer>

#include <functional>

namespace wp::agent {
struct Step {
    int number = 0, frame = 0, undo = 0;
    qint64 ms = 0;
    bool ai = false, checkpoint = false;
    QString action;
    QByteArray delta, hash, pen;
};

class Replay {
public:
    bool apply(const Step &step);
    const QByteArray &project() const { return m_state; }
    int number() const { return m_number; }

private:
    QByteArray m_state;
    int m_number = 0;
};

class Journal : public QObject {
public:
    using Sink = std::function<bool(const Step &)>;
    Journal(AppContext c, Sink sink);
    ~Journal() override;
    static Journal *active(Document *doc);
    bool good() const { return m_good; }
    bool paused() const { return m_paused; }
    void pause(bool on);
    void note(QString action);
    void checkpoint(QString action);
    void change(QString action) { append(action, true); }
    static void dispatch(Tool *tool, void (Tool::*method)(const ToolEvent &), const ToolEvent &e);
    static QVector<ToolEvent> decode(const QByteArray &bytes);
    bool ai = false;

private:
    void append(QString action, bool changed = false, bool full = false, QByteArray pen = { });
    QPointer<Document> m_doc;
    Sink m_sink;
    QByteArray m_state, m_hash;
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
