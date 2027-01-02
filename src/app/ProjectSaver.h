#pragma once

// Writes projects on a thread of its own, one at a time, from a copy of the
// scene, so that drawing goes on. A save stops a running autosave; a save asked
// for while one is running waits behind it with the newest state.

#include "io/ProjectContainer.h"

#include <QFuture>
#include <QFutureWatcher>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QThreadPool>
#include <QTimer>

#include <atomic>
#include <memory>

class QMainWindow;

namespace wp {

class StatusTask;

class ProjectSaver : public QObject {
    Q_OBJECT

public:
    struct Request {
        QString path;
        std::shared_ptr<const Scene> scene;
        quint64 serial = 0; // Document::editSerial() of that state
        quint64 document = 0; // Which document it was
        bool autosave = false;
        bool numbered = false; // Never replaces a file
        // What was written of this project last; that of the saver when empty.
        std::shared_ptr<io::SaveCache> cache;
        bool quiet = false; // Asked by a connected app: no message box
    };
    struct Result {
        Request request;
        bool ok = false;
        bool cancelled = false;
        QString error;
    };

    explicit ProjectSaver(QMainWindow *window);
    ~ProjectSaver() override; // Writes what is still waiting

    // What was written last, to take unchanged drawings from. Opening a file
    // fills one; a new document starts a new one.
    void setCache(std::shared_ptr<io::SaveCache> cache) { m_cache = std::move(cache); }

    void save(Request request);
    // Only when nothing else is being written.
    bool autosave(Request request);

    bool isSaving() const; // A save, not an autosave, is running or waiting
    bool isBusy() const { return m_running; }
    // Where the newest save of this document goes; empty when none is under way.
    QString pendingPath(quint64 document) const;

    // Stops an autosave, without waiting.
    void cancelAutosave();
    // Stops it and waits until nothing writes that file any more.
    void stopAutosave();

    // Waits with a dialog that stays alive. False when a save failed or the
    // user cancelled.
    bool wait(QWidget *parent);

signals:
    void finished(const wp::ProjectSaver::Result &result);

private:
    void start();
    void done();
    void showTask();

    QPointer<QMainWindow> m_window;
    std::shared_ptr<io::SaveCache> m_cache;
    QThreadPool m_pool;
    QFutureWatcher<Result> m_watcher;
    QList<Request> m_waiting;
    Request m_current;
    bool m_running = false;
    bool m_failed = false; // Since wait() last looked
    std::shared_ptr<std::atomic<bool>> m_cancel;
    std::shared_ptr<std::atomic<int>> m_permille;
    std::unique_ptr<StatusTask> m_task;
    QTimer m_tick;
    int m_ticks = 0;
};

} // namespace wp
