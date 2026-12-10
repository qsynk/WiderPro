// File > Import > Timesheet (XDTS) and File > Export Timesheet (XDTS).

#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "io/xdts/Xdts.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMainWindow>
#include <QMessageBox>

namespace wp {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::Xdts", s);
}

QString startDir(const AppContext &ctx)
{
    const QString p = ctx.doc ? ctx.doc->filePath() : QString();
    return p.isEmpty() ? QDir::homePath() : QFileInfo(p).absolutePath();
}

void importXdtsCommand(const AppContext &ctx)
{
    const QString path = QFileDialog::getOpenFileName(ctx.window, tr("Import Timesheet"),
        startDir(ctx), tr("Digital Timesheet (*.xdts);;All files (*)"));
    if (path.isEmpty())
        return;
    const xdts::ImportResult r = xdts::importFile(ctx.doc, path);
    if (!r.ok)
        QMessageBox::warning(ctx.window, tr("Import Timesheet"), r.error);
}

void exportXdtsCommand(const AppContext &ctx)
{
    const QString base = ctx.doc->filePath().isEmpty()
        ? QStringLiteral("timesheet")
        : QFileInfo(ctx.doc->filePath()).completeBaseName();
    QString path = QFileDialog::getSaveFileName(ctx.window, tr("Export Timesheet"),
        QDir(startDir(ctx)).filePath(base + QStringLiteral(".xdts")),
        tr("Digital Timesheet (*.xdts)"));
    if (path.isEmpty())
        return;
    if (QFileInfo(path).suffix().isEmpty())
        path += QStringLiteral(".xdts");
    QString err;
    if (!xdts::exportFile(ctx.doc->scene(), path, &err))
        QMessageBox::warning(ctx.window, tr("Export Timesheet"), err);
}

} // namespace

WP_REGISTER_COMMAND({ "file.importXdts", QT_TRANSLATE_NOOP("wp::Commands", "&Timesheet (XDTS)..."),
    "File/Import", 340, {}, [](const AppContext &ctx) { importXdtsCommand(ctx); }, {}, {},
    "timesheet/timesheet" })
WP_REGISTER_COMMAND({ "file.exportXdts",
    QT_TRANSLATE_NOOP("wp::Commands", "Export Time&sheet (XDTS)..."), "File", 560, {},
    [](const AppContext &ctx) { exportXdtsCommand(ctx); }, {}, {}, "timesheet/timesheet" })

} // namespace wp
