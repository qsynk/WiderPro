#include "AnimateImport.h"
#include "app/CommandRegistry.h"
#include "app/Preferences.h"
#include "core/Document.h"

#include <QCheckBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QMainWindow>
#include <QMessageBox>
#include <QProgressDialog>
#include <QtConcurrent>
namespace wp {
namespace {
    void importAnimate(const AppContext &ctx)
    {
        if (!ctx.doc)
            return;
        auto *prefs = Preferences::instance();
        const auto title = QObject::tr("Import Adobe Animate");
        const auto path = QFileDialog::getOpenFileName(ctx.window, title,
            prefs->value("import/dir", prefs->lastDirectory()).toString(),
            QObject::tr("Adobe Animate (*.fla *.xfl DOMDocument.xml)"));
        if (path.isEmpty())
            return;
        prefs->setValue("import/dir", QFileInfo(path).absolutePath());
        const auto revision = ctx.doc->revision();
        io::AnimateImport result;
        std::atomic_bool cancel { false };
        QProgressDialog bar(QObject::tr("Reading Animate layers and images…"),
            QObject::tr("Cancel"), 0, 0, ctx.window);
        bar.setWindowModality(Qt::WindowModal);
        QFutureWatcher<QString> watcher;
        QEventLoop loop;
        QObject::connect(&bar, &QProgressDialog::canceled, &loop, [&] { cancel.store(true); });
        QObject::connect(&watcher, &QFutureWatcherBase::finished, &loop, &QEventLoop::quit);
        bar.show();
        watcher.setFuture(
            QtConcurrent::run([&] { return io::readAnimate(path, result, &cancel); }));
        if (!watcher.isFinished())
            loop.exec();
        watcher.waitForFinished();
        bar.reset();
        if (cancel.load())
            return;
        auto error = watcher.result();
        if (!error.isEmpty()) {
            QMessageBox::warning(ctx.window, title, error);
            return;
        }
        QMessageBox box(QMessageBox::Question, title,
            QObject::tr(
                "Add %1 top-level layers and use the Animate canvas (%2 × %3), background, and "
                "frame rate (%4 fps)? The animation spans %5 frames. Artwork becomes raster cels. "
                "Scripts are ignored.")
                .arg(result.layers.size())
                .arg(result.size.width())
                .arg(result.size.height())
                .arg(result.fps)
                .arg(result.duration),
            QMessageBox::Ok | QMessageBox::Cancel, ctx.window);
        box.setDefaultButton(QMessageBox::Cancel);
        if (!result.warnings.isEmpty()) {
            box.setInformativeText(
                QObject::tr("Some content needs attention. See details before importing."));
            box.setDetailedText(result.warnings.join('\n'));
        }
        if (result.duration < ctx.doc->scene().frameCount) {
            auto *trim = new QCheckBox(
                QObject::tr("Shorten the existing timeline to %1 frames (removes later exposures)")
                    .arg(result.duration),
                &box);
            box.setCheckBox(trim);
        }
        if (box.exec() != QMessageBox::Ok)
            return;
        if (ctx.doc->revision() != revision) {
            QMessageBox::warning(
                ctx.window, title, QObject::tr("The document changed. Import again."));
            return;
        }
        const bool keep = !box.checkBox() || !box.checkBox()->isChecked();
        if (!io::applyAnimate(*ctx.doc, std::move(result), keep))
            QMessageBox::warning(ctx.window, title,
                QObject::tr("The combined layer and timeline size exceeds the import limit."));
    }
}
WP_REGISTER_COMMAND(
    { "file.importAnimate", QT_TRANSLATE_NOOP("wp::Commands", "Adobe Animate (.fla, .xfl)..."),
        "File/Import", 356, { }, importAnimate, { }, { }, "actions/import" })
}
