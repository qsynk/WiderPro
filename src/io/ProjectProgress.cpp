#include "io/ProjectProgress.h"

#include "core/Scene.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QProgressDialog>
#include <QSemaphore>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>

#include <atomic>

namespace wp::io {

bool runWithProgress(QWidget *parent, const QString &label,
    const std::function<bool(const Progress &)> &job, bool *cancelled)
{
    std::atomic<bool> cancel { false };
    std::atomic<int> done { 0 };
    QSemaphore finished;
    const auto future = QtConcurrent::run([&] {
        const bool ok = job([&](double part) {
            done = int(part * 1000);
            return !cancel;
        });
        finished.release();
        return ok;
    });
    // Nothing on screen changes for a quick job, and no event can interfere.
    if (!finished.tryAcquire(1, 200)) {
        QProgressDialog dialog(
            label, QCoreApplication::translate("wp::io", "Cancel"), 0, 1000, parent);
        dialog.setWindowModality(Qt::ApplicationModal);
        dialog.setMinimumDuration(0);
        dialog.setAutoClose(false);
        dialog.setAutoReset(false);
        dialog.setValue(done);
        dialog.show();
        QObject::connect(&dialog, &QProgressDialog::canceled, [&] { cancel = true; });
        QEventLoop loop;
        QFutureWatcher<bool> watcher;
        QObject::connect(&watcher, &QFutureWatcher<bool>::finished, &loop, &QEventLoop::quit);
        QTimer tick;
        QObject::connect(&tick, &QTimer::timeout, &dialog, [&] {
            if (!cancel)
                dialog.setValue(done);
        });
        tick.start(50);
        watcher.setFuture(future);
        if (!watcher.isFinished())
            loop.exec();
    }
    const bool ok = future.result();
    if (cancelled)
        *cancelled = cancel && !ok;
    return ok;
}

std::unique_ptr<Scene> loadSceneWithProgress(QWidget *parent, const QString &path, QString *error)
{
    std::unique_ptr<Scene> scene;
    QString message;
    bool cancelled = false;
    runWithProgress(parent,
        QCoreApplication::translate("wp::io", "Opening %1...").arg(QFileInfo(path).fileName()),
        [&](const Progress &progress) {
            scene = loadScene(path, &message, progress);
            return scene != nullptr;
        },
        &cancelled);
    if (error)
        *error = cancelled ? QString() : message;
    return scene;
}

bool saveSceneWithProgress(QWidget *parent, const Scene &scene, const QString &path, QString *error)
{
    // The dialog is modal, but timers and scripts still run: save a copy.
    const std::unique_ptr<Scene> copy = scene.snapshot();
    QString message;
    bool cancelled = false;
    const bool ok = runWithProgress(parent,
        QCoreApplication::translate("wp::io", "Saving %1...").arg(QFileInfo(path).fileName()),
        [&](const Progress &progress) { return saveScene(*copy, path, &message, progress); },
        &cancelled);
    if (error)
        *error = cancelled ? QString() : message;
    return ok;
}

} // namespace wp::io
