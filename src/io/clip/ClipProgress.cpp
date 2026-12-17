#include "io/clip/ClipProgress.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QProgressDialog>
#include <QtConcurrent>

#include <atomic>

namespace wp::io {

bool readClipFileWithProgress(QWidget *parent, const QString &path, clip::ClipDocument *out, QString *error)
{
    std::atomic<bool> cancel(false);
    QString workerError;
    QFutureWatcher<bool> watcher;
    QProgressDialog dialog(QCoreApplication::translate("wp::io::Clip", "Reading %1...")
                               .arg(QFileInfo(path).fileName()),
        QCoreApplication::translate("wp::io::Clip", "Cancel"), 0, 0, parent);
    dialog.setWindowModality(Qt::WindowModal);
    dialog.setMinimumDuration(300);
    QObject::connect(&dialog, &QProgressDialog::canceled, [&cancel] { cancel.store(true); });

    QEventLoop loop;
    QObject::connect(&watcher, &QFutureWatcher<bool>::finished, &loop, &QEventLoop::quit);
    watcher.setFuture(QtConcurrent::run([&] { return clip::readClipFile(path, out, &workerError, &cancel); }));
    if (!watcher.isFinished())
        loop.exec();
    dialog.reset();
    const bool ok = watcher.result();
    if (!ok && error)
        *error = workerError;
    return ok;
}

} // namespace wp::io
