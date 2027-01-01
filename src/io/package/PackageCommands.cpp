// File > Save as Package / Open Package (.wpkg).

#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/PlaybackController.h"
#include "app/Preferences.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "io/ProjectProgress.h"
#include "io/package/Package.h"

#include <QApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>

namespace wp {

namespace {

const QString &packageFilter()
{
    static const QString f = QObject::tr("WiderPro Package (*.wpkg)");
    return f;
}

void savePackageCommand(const AppContext &ctx)
{
    if (!ctx.doc)
        return;
    Preferences *prefs = Preferences::instance();
    const Document *doc = ctx.doc;
    QString dir = doc->filePath().isEmpty() ? prefs->lastDirectory()
                                            : QFileInfo(doc->filePath()).absolutePath();
    QString base = doc->filePath().isEmpty() ? doc->scene().name
                                             : QFileInfo(doc->filePath()).completeBaseName();
    if (base.trimmed().isEmpty())
        base = QObject::tr("Untitled");
    QString path = QFileDialog::getSaveFileName(ctx.window, QObject::tr("Save as Package"),
        QStringLiteral("%1/%2.%3").arg(dir, base, QLatin1String(io::kPackageExtension)),
        packageFilter());
    if (path.isEmpty())
        return;
    if (QFileInfo(path).suffix().compare(QLatin1String(io::kPackageExtension), Qt::CaseInsensitive)
        != 0)
        path += QLatin1Char('.') + QLatin1String(io::kPackageExtension);
    QString error;
    // On a worker, from a copy: a large project takes a while.
    const std::unique_ptr<Scene> copy = doc->scene().snapshot();
    bool cancelled = false;
    const bool ok = io::runWithProgress(
        ctx.window, QObject::tr("Saving %1...").arg(QFileInfo(path).fileName()),
        [&](const io::Progress &progress) {
            return io::savePackage(*copy, path, &error, [&] { return progress(0); });
        },
        &cancelled);
    if (cancelled)
        return;
    if (!ok) {
        QMessageBox::warning(ctx.window, QObject::tr("Save as Package"),
            QObject::tr("Could not save %1.\n%2").arg(QFileInfo(path).fileName(), error));
        return;
    }
    if (auto *w = qobject_cast<MainWindow *>(ctx.window))
        w->showStatus(QObject::tr("Saved package %1").arg(QFileInfo(path).fileName()));
}

void openPackageCommand(const AppContext &ctx)
{
    if (!ctx.doc)
        return;
    auto *w = qobject_cast<MainWindow *>(ctx.window);
    if (w && !w->maybeSave())
        return;
    Preferences *prefs = Preferences::instance();
    const QString path = QFileDialog::getOpenFileName(ctx.window, QObject::tr("Open Package"),
        prefs->lastDirectory(), packageFilter() + QObject::tr(";;All files (*)"));
    if (path.isEmpty())
        return;
    QString error;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    std::unique_ptr<Scene> scene = io::loadPackage(path, &error);
    QApplication::restoreOverrideCursor();
    if (!scene) {
        QMessageBox::warning(ctx.window, QObject::tr("Open Package"),
            QObject::tr("Could not open %1.\n%2").arg(QFileInfo(path).fileName(), error));
        return;
    }
    if (ctx.playback)
        ctx.playback->stop();
    // A package is not a .wpro file: the scene opens untitled so Save asks where to put it.
    ctx.doc->resetScene(std::move(scene));
    if (ctx.canvas)
        ctx.canvas->resetView();
    prefs->setLastDirectory(QFileInfo(path).absolutePath());
    if (w)
        w->showStatus(QObject::tr("Opened package %1").arg(QFileInfo(path).fileName()));
}

} // namespace

WP_REGISTER_COMMAND({ "file.openPackage", QT_TRANSLATE_NOOP("wp::Commands", "Open Package (.wpkg)..."),
    "File", 120, {}, [](const AppContext &ctx) { openPackageCommand(ctx); }, {}, {},
    "actions/folder" })
WP_REGISTER_COMMAND({ "file.savePackage",
    QT_TRANSLATE_NOOP("wp::Commands", "Save as Package (.wpkg)..."), "File", 220, {},
    [](const AppContext &ctx) { savePackageCommand(ctx); }, {}, {}, "actions/export" })

} // namespace wp
