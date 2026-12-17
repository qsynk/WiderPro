#include "app/CommandRegistry.h"
#include "io/FileObjects.h"
#include "io/import/ImageImport.h"

#include <QDialog>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QMainWindow>
#include <QMessageBox>
#include <QProgressDialog>
#include <QtConcurrent/QtConcurrentRun>

#include <utility>

namespace wp {
namespace {

    bool linked(const AppContext &ctx)
    {
        const auto *l = ctx.doc ? ctx.doc->currentLayer() : nullptr;
        return l && !l->fileSource.isEmpty() && !l->isEffectivelyLocked();
    }

    enum class Operation { Insert, Reload, Relink };

    void readObject(const AppContext &ctx, Operation op)
    {
        if (!ctx.doc || (op != Operation::Insert && !linked(ctx)))
            return;
        auto &doc = *ctx.doc;
        const auto serial = doc.editSerial();
        const auto uid = doc.currentLayerUid();
        QString path = op == Operation::Insert ? QString() : doc.currentLayer()->fileSource;
        if (op != Operation::Reload) {
            const QString filter
                = QObject::tr("File objects (%1 *.psd *.psb);;All files (*)")
                      .arg(QStringLiteral("*.")
                          + io::supportedImageSuffixes().join(QStringLiteral(" *.")));
            path = QFileDialog::getOpenFileName(ctx.window,
                QObject::tr("Link Image or Photoshop File"),
                path.isEmpty() ? QFileInfo(doc.filePath()).absolutePath() : path, filter);
        }
        if (path.isEmpty())
            return;
        const QSize size(doc.scene().width, doc.scene().height);
        QProgressDialog progress(QObject::tr("Reading %1…").arg(QFileInfo(path).fileName()),
            QObject::tr("Cancel"), 0, 0, ctx.window);
        QFutureWatcher<std::pair<BitmapCanvas, QString>> watcher;
        QObject::connect(&watcher, &QFutureWatcherBase::finished, &progress, &QDialog::accept);
        watcher.setFuture(QtConcurrent::run([path, size] {
            QString error;
            const auto result = io::readFileObject(path, size, &error);
            return std::make_pair(result, error);
        }));
        if (!watcher.isFinished() && progress.exec() != QDialog::Accepted)
            return;
        if (serial != doc.editSerial())
            return;
        const auto [bitmap, error] = watcher.result();
        if (bitmap.isNull()) {
            QMessageBox::warning(ctx.window, QObject::tr("File Object"),
                error.isEmpty() ? QObject::tr("The source contains no readable image.") : error);
            return;
        }
        if (op == Operation::Insert)
            io::insertFileObject(doc, path, bitmap);
        else if (!io::replaceFileObject(doc, uid, path, bitmap))
            QMessageBox::warning(ctx.window, QObject::tr("File Object"),
                QObject::tr("The linked drawing is unavailable."));
    }
} // namespace

WP_REGISTER_COMMAND(
    { "file.importObject", QT_TRANSLATE_NOOP("wp::Commands", "Link Image or Photoshop File…"),
        "File/Import", 331, { }, [](const AppContext &c) { readObject(c, Operation::Insert); } })
WP_REGISTER_COMMAND({ "layer.reloadObject", QT_TRANSLATE_NOOP("wp::Commands", "Reload File Object"),
    "Layer/File Object", 341, { }, [](const AppContext &c) { readObject(c, Operation::Reload); },
    linked })
WP_REGISTER_COMMAND({ "layer.relinkObject",
    QT_TRANSLATE_NOOP("wp::Commands", "Relink File Object…"), "Layer/File Object", 342, { },
    [](const AppContext &c) { readObject(c, Operation::Relink); }, linked })
WP_REGISTER_COMMAND(
    { "layer.embedObject", QT_TRANSLATE_NOOP("wp::Commands", "Remove Link and Keep Artwork"),
        "Layer/File Object", 343, { },
        [](const AppContext &c) {
            if (linked(c))
                c.doc->modifyLayer(
                    c.doc->currentLayerUid(), QObject::tr("Remove File Link"), [](Layer &l) {
                        l.fileSource.clear();
                        l.fileDrawing.clear();
                    });
        },
        linked })

} // namespace wp
