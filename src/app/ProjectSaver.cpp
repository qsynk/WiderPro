#include "app/ProjectSaver.h"

#include "app/StatusTask.h"

#include <QEventLoop>
#include <QFileInfo>
#include <QMainWindow>
#include <QProgressDialog>
#include <QtConcurrent/QtConcurrentRun>

namespace wp {

namespace {
    constexpr int kTickMs = 80;
}

ProjectSaver::ProjectSaver(QMainWindow *window)
    : QObject(window)
    , m_window(window)
    , m_cache(std::make_shared<io::SaveCache>())
{
    m_pool.setMaxThreadCount(1);
    connect(&m_watcher, &QFutureWatcher<Result>::finished, this, &ProjectSaver::done);
    m_tick.setInterval(kTickMs);
    connect(&m_tick, &QTimer::timeout, this, &ProjectSaver::showTask);
}

ProjectSaver::~ProjectSaver()
{
    disconnect(&m_watcher, nullptr, this, nullptr);
    m_task.reset();
    if (m_running && m_current.autosave && m_cancel)
        *m_cancel = true;
    m_pool.waitForDone();
    for (const Request &r : std::as_const(m_waiting))
        io::saveProject(*r.scene, r.path, { r.cache.get(), r.numbered });
}

void ProjectSaver::save(Request request)
{
    if (!request.cache)
        request.cache = m_cache;
    cancelAutosave();
    for (Request &r : m_waiting)
        if (r.document == request.document && r.path == request.path) {
            r = std::move(request);
            return;
        }
    m_waiting.append(std::move(request));
    start();
}

bool ProjectSaver::autosave(Request request)
{
    if (m_running || !m_waiting.isEmpty())
        return false;
    request.autosave = true;
    if (!request.cache)
        request.cache = m_cache;
    m_waiting.append(std::move(request));
    start();
    return true;
}

void ProjectSaver::start()
{
    if (m_running || m_waiting.isEmpty())
        return;
    m_current = m_waiting.takeFirst();
    m_running = true;
    m_cancel = std::make_shared<std::atomic<bool>>(false);
    m_permille = std::make_shared<std::atomic<int>>(0);
    m_ticks = 0;
    if (!m_current.autosave)
        m_tick.start();
    m_watcher.setFuture(QtConcurrent::run(&m_pool,
        [request = m_current, cancel = m_cancel, part = m_permille] {
            Result result { request };
            result.ok = io::saveProject(*request.scene, request.path,
                { request.cache.get(), request.numbered }, &result.error, [&](double done) {
                    *part = int(done * 1000);
                    return !*cancel;
                });
            result.cancelled = !result.ok && *cancel;
            return result;
        }));
}

void ProjectSaver::done()
{
    if (!m_running)
        return;
    const Result result = m_watcher.result();
    m_running = false;
    m_tick.stop();
    m_task.reset();
    if (!result.request.autosave && !result.ok)
        m_failed = true;
    m_current = {};
    m_watcher.setFuture({}); // Its result holds the copy of the scene
    start();
    emit finished(result);
}

// Only for saves that take a moment; quick ones just say "Saved".
void ProjectSaver::showTask()
{
    if (!m_running || m_current.autosave || ++m_ticks * kTickMs < 240)
        return;
    if (!m_task && m_window)
        m_task = std::make_unique<StatusTask>(m_window,
            tr("Saving %1").arg(QFileInfo(m_current.path).fileName()),
            [cancel = m_cancel] { *cancel = true; });
    if (m_task)
        m_task->setProgress(*m_permille, 1000);
}

bool ProjectSaver::isSaving() const
{
    return (m_running && !m_current.autosave) || (!m_waiting.isEmpty());
}

QString ProjectSaver::pendingPath(quint64 document) const
{
    for (auto it = m_waiting.crbegin(); it != m_waiting.crend(); ++it)
        if (it->document == document && !it->autosave)
            return it->path;
    return m_running && !m_current.autosave && m_current.document == document ? m_current.path
                                                                              : QString();
}

void ProjectSaver::cancelAutosave()
{
    m_waiting.removeIf([](const Request &r) { return r.autosave; });
    if (m_running && m_current.autosave && m_cancel)
        *m_cancel = true;
}

void ProjectSaver::stopAutosave()
{
    cancelAutosave();
    if (m_running && m_current.autosave) {
        m_pool.waitForDone();
        done(); // The watcher's own signal then finds nothing running
    }
}

bool ProjectSaver::wait(QWidget *parent)
{
    if (!isSaving()) {
        m_failed = false;
        return true;
    }
    m_failed = false;
    QEventLoop loop;
    bool cancelled = false;
    const auto check = [&] {
        if (!isSaving())
            loop.quit();
    };
    // Queued: our own handler of the result runs first.
    const auto connection = connect(this, &ProjectSaver::finished, &loop, check,
        Qt::QueuedConnection);
    std::unique_ptr<QProgressDialog> dialog;
    QTimer tick;
    tick.setInterval(kTickMs);
    int ticks = 0;
    connect(&tick, &QTimer::timeout, &loop, [&] {
        if (!isSaving()) {
            loop.quit();
            return;
        }
        if (cancelled || ++ticks * kTickMs < 240)
            return;
        if (!dialog) {
            dialog = std::make_unique<QProgressDialog>(
                tr("Saving %1...").arg(QFileInfo(m_current.path).fileName()), tr("Cancel"), 0,
                1000, parent);
            dialog->setWindowModality(Qt::ApplicationModal);
            dialog->setAutoClose(false);
            dialog->setAutoReset(false);
            dialog->setMinimumDuration(0);
            connect(dialog.get(), &QProgressDialog::canceled, &loop, [&] {
                cancelled = true;
                m_waiting.clear();
                if (m_cancel)
                    *m_cancel = true;
            });
            dialog->show();
        }
        if (m_permille)
            dialog->setValue(*m_permille);
    });
    tick.start();
    loop.exec();
    disconnect(connection);
    return !cancelled && !m_failed;
}

} // namespace wp
