#include "TimesheetCsv.h"
#include "app/CommandRegistry.h"
#include "core/Document.h"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QMainWindow>
#include <QMessageBox>
#include <QProgressDialog>
#include <QtConcurrent>

#include <atomic>

namespace wp {
namespace {
    void exportCsv(const AppContext &ctx)
    {
        if (!ctx.doc)
            return;
        const auto title = QObject::tr("Export Timesheet as CSV");
        const QFileInfo source(ctx.doc->filePath());
        QFileDialog chooser(ctx.window, title,
            ctx.doc->filePath().isEmpty() ? QDir::homePath() : source.absolutePath(),
            QObject::tr("CSV (*.csv)"));
        chooser.setAcceptMode(QFileDialog::AcceptSave);
        chooser.setDefaultSuffix("csv");
        chooser.selectFile(ctx.doc->filePath().isEmpty()
                ? "timesheet.csv"
                : source.completeBaseName() + "-timesheet.csv");
        if (chooser.exec() != QDialog::Accepted || chooser.selectedFiles().isEmpty())
            return;
        const auto path = chooser.selectedFiles().first();
        const io::TimesheetCsv sheet(ctx.doc->scene());
        std::atomic_bool cancelled { false };
        QString error;
        QFutureWatcher<bool> watcher;
        QProgressDialog progress(title, QObject::tr("Cancel"), 0, 0, ctx.window);
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(250);
        QEventLoop loop;
        QObject::connect(
            &progress, &QProgressDialog::canceled, &loop, [&] { cancelled.store(true); });
        QObject::connect(&watcher, &QFutureWatcherBase::finished, &loop, &QEventLoop::quit);
        progress.setValue(0);
        watcher.setFuture(QtConcurrent::run([&] {
            return sheet.write(path, &error, [&](int, int) { return !cancelled.load(); });
        }));
        if (!watcher.isFinished())
            loop.exec();
        watcher.waitForFinished();
        progress.reset();
        if (!watcher.result() && !error.isEmpty())
            QMessageBox::warning(ctx.window, title, error);
    }
}
WP_REGISTER_COMMAND(
    { "timesheet.exportCsv", QT_TRANSLATE_NOOP("wp::Commands", "Export Timesheet as CSV..."),
        "Timeline", 710, { }, exportCsv })
}
