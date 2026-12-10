// File > Import > OpenToonz Scene.

#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/Preferences.h"
#include "core/Document.h"
#include "io/opentoonz/OpenToonzImport.h"

#include <QApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>

namespace wp {

namespace {

void importOpenToonz(const AppContext &ctx)
{
    if (!ctx.doc)
        return;
    Preferences *prefs = Preferences::instance();
    const QString path = QFileDialog::getOpenFileName(ctx.window,
        QObject::tr("Import OpenToonz Scene"),
        prefs->value(QStringLiteral("import/dir"), prefs->lastDirectory()).toString(),
        QObject::tr("OpenToonz Scenes (*.tnz);;All files (*)"));
    if (path.isEmpty())
        return;
    prefs->setValue(QStringLiteral("import/dir"), QFileInfo(path).absolutePath());

    io::OtzImportReport report;
    QString error;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = io::importOpenToonzScene(ctx.doc, path, &report, &error);
    QApplication::restoreOverrideCursor();
    if (!ok) {
        QMessageBox::warning(ctx.window, QObject::tr("Import OpenToonz Scene"),
            QObject::tr("Could not import %1.\n%2").arg(QFileInfo(path).fileName(), error));
        return;
    }
    if (!report.placeholders.isEmpty() || !report.warnings.isEmpty()) {
        QMessageBox box(QMessageBox::Information, QObject::tr("Import OpenToonz Scene"),
            QObject::tr("Imported %1 layers and %2 drawings (%3 loaded from image files).\n\n"
                        "%4 level(s) could not be read (vector and Toonz raster levels are not "
                        "supported); empty drawings with the right names were created for them.")
                .arg(report.layers)
                .arg(report.drawings)
                .arg(report.loaded)
                .arg(report.placeholders.size()),
            QMessageBox::Ok, ctx.window);
        box.setDetailedText((report.placeholders + report.warnings).join(QLatin1Char('\n')));
        box.exec();
    } else if (auto *w = qobject_cast<MainWindow *>(ctx.window)) {
        w->showStatus(QObject::tr("Imported %1 layers, %2 drawings from %3")
                          .arg(report.layers)
                          .arg(report.drawings)
                          .arg(QFileInfo(path).fileName()));
    }
}

} // namespace

WP_REGISTER_COMMAND({ "file.importOpenToonz",
    QT_TRANSLATE_NOOP("wp::Commands", "OpenToonz Scene (.tnz)..."), "File/Import", 350, {},
    [](const AppContext &ctx) { importOpenToonz(ctx); }, {}, {}, "actions/import" })

} // namespace wp
