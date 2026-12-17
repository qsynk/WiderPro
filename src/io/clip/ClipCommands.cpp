// File > Import > Clip Studio Paint (.clip).

#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/Preferences.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "io/clip/ClipProgress.h"
#include "io/clip/ClipScene.h"

#include <QApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>

namespace wp {

namespace clip = io::clip;

namespace {

void importClipCommand(const AppContext &ctx)
{
    if (!ctx.doc)
        return;
    Preferences *prefs = Preferences::instance();
    const QString path = QFileDialog::getOpenFileName(ctx.window,
        QObject::tr("Import Clip Studio Document"),
        prefs->value(QStringLiteral("import/dir"), prefs->lastDirectory()).toString(),
        QObject::tr("Clip Studio Documents (*.clip);;All files (*)"));
    if (path.isEmpty())
        return;
    prefs->setValue(QStringLiteral("import/dir"), QFileInfo(path).absolutePath());

    io::ClipImportReport report;
    QString error;
    clip::ClipDocument clipDoc;
    bool ok = io::readClipFileWithProgress(ctx.window, path, &clipDoc, &error);
    if (ok)
        ok = io::importClipDocument(ctx.doc, clipDoc, io::ClipImportOptions(), &report, &error);
    if (!ok) {
        QMessageBox::warning(ctx.window, QObject::tr("Import Clip Studio Document"),
            QObject::tr("Could not import %1.\n%2").arg(QFileInfo(path).fileName(), error));
        return;
    }
    if (ctx.canvas)
        ctx.canvas->update();
    if (!report.warnings.isEmpty()) {
        QMessageBox box(QMessageBox::Information, QObject::tr("Import Clip Studio Document"),
            QObject::tr("Imported %1 layers and %2 folders with some notes.")
                .arg(report.layers)
                .arg(report.groups),
            QMessageBox::Ok, ctx.window);
        box.setDetailedText(report.warnings.join(QLatin1Char('\n')));
        box.exec();
    } else if (auto *w = qobject_cast<MainWindow *>(ctx.window)) {
        w->showStatus(QObject::tr("Imported %1 layers from %2")
                          .arg(report.layers)
                          .arg(QFileInfo(path).fileName()));
    }
}

} // namespace

WP_REGISTER_COMMAND({ "file.importClip",
    QT_TRANSLATE_NOOP("wp::Commands", "Clip Studio (.clip)..."), "File/Import", 335, {},
    [](const AppContext &ctx) { importClipCommand(ctx); }, {}, {}, "actions/import" })

} // namespace wp
