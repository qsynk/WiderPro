// Timeline > Export Timesheet as PDF.

#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "panels/timesheet/TimesheetPdf.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMainWindow>
#include <QMessageBox>

namespace wp {

namespace {

void exportPdfCommand(const AppContext &ctx)
{
    auto tr = [](const char *s) { return QCoreApplication::translate("wp::Timesheet", s); };
    const QString docPath = ctx.doc->filePath();
    const QString dir = docPath.isEmpty() ? QDir::homePath() : QFileInfo(docPath).absolutePath();
    const QString base = docPath.isEmpty()
        ? QStringLiteral("timesheet")
        : QFileInfo(docPath).completeBaseName() + QStringLiteral("-timesheet");
    QString path = QFileDialog::getSaveFileName(ctx.window, tr("Export Timesheet as PDF"),
        QDir(dir).filePath(base + QStringLiteral(".pdf")), tr("PDF (*.pdf)"));
    if (path.isEmpty())
        return;
    if (QFileInfo(path).suffix().isEmpty())
        path += QStringLiteral(".pdf");
    QString err;
    if (!exportTimesheetPdf(ctx.doc->scene(), path, &err))
        QMessageBox::warning(ctx.window, tr("Export Timesheet as PDF"), err);
}

} // namespace

WP_REGISTER_COMMAND({ "timesheet.exportPdf",
    QT_TRANSLATE_NOOP("wp::Commands", "Export Timesheet as &PDF..."), "Timeline", 700, {},
    [](const AppContext &ctx) { exportPdfCommand(ctx); }, {}, {}, "timesheet/pdf" })

} // namespace wp
