// File > Export > Review Package and File > Import > Review Result (mark retakes).

#include "app/CommandRegistry.h"
#include "app/Preferences.h"
#include "app/StatusTask.h"
#include "core/Document.h"
#include "io/review/ReviewPackage.h"
#include "io/spec/SpecCheckDialog.h"
#include "tools/inkpaint/FillOps.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QMainWindow>
#include <QMessageBox>
#include <QPointer>
#include <QThread>
#include <QUrl>
#include <QVBoxLayout>

#include <atomic>
#include <memory>

namespace wp {

namespace {

void runReviewPackage(const AppContext &ctx)
{
    if (!ctx.doc || !ctx.window)
        return;
    Preferences *prefs = Preferences::instance();
    QDialog dlg(ctx.window);
    dlg.setWindowTitle(QObject::tr("Review Package"));
    auto *root = new QVBoxLayout(&dlg);
    auto *form = new QFormLayout;
    root->addLayout(form);
    auto *lineTest = new QComboBox(&dlg);
    lineTest->addItems({ QObject::tr("MP4 video (image sequence without FFmpeg)"),
        QObject::tr("Image sequence"), QObject::tr("None") });
    lineTest->setCurrentIndex(prefs->value(QStringLiteral("review/lineTest"), 0).toInt());
    auto *kind = new QComboBox(&dlg);
    kind->addItems({ QObject::tr("Folder"), QObject::tr("Zip file") });
    kind->setCurrentIndex(prefs->value(QStringLiteral("review/zip"), false).toBool() ? 1 : 0);
    auto *pdf = new QCheckBox(QObject::tr("Timesheet PDF"), &dlg);
    pdf->setChecked(true);
    auto *xdts = new QCheckBox(QObject::tr("Timesheet XDTS"), &dlg);
    xdts->setChecked(true);
    form->addRow(QObject::tr("Line test"), lineTest);
    form->addRow(QObject::tr("Write to"), kind);
    form->addRow(pdf);
    form->addRow(xdts);
    auto *buttons = new QDialogButtonBox(&dlg);
    buttons->addButton(QObject::tr("Choose Location..."), QDialogButtonBox::AcceptRole);
    buttons->addButton(QDialogButtonBox::Cancel);
    root->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted)
        return;
    prefs->setValue(QStringLiteral("review/lineTest"), lineTest->currentIndex());
    prefs->setValue(QStringLiteral("review/zip"), kind->currentIndex() == 1);

    const QString startDir = ctx.doc->filePath().isEmpty()
        ? prefs->lastDirectory()
        : QFileInfo(ctx.doc->filePath()).absolutePath();
    QString base = ctx.doc->scene().cut.cut.trimmed().isEmpty() ? ctx.doc->scene().name.trimmed()
                                                                : ctx.doc->scene().cut.cut.trimmed();
    if (base.isEmpty())
        base = QStringLiteral("cut");
    QString path;
    if (kind->currentIndex() == 1) {
        path = QFileDialog::getSaveFileName(ctx.window, QObject::tr("Review Package"),
            QDir(startDir).filePath(base + QStringLiteral("_review.zip")),
            QObject::tr("Zip (*.zip)"));
        if (!path.isEmpty() && !path.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive))
            path += QStringLiteral(".zip");
    } else {
        path = QFileDialog::getExistingDirectory(ctx.window, QObject::tr("Review Package Folder"), startDir);
        if (!path.isEmpty())
            path = QDir(path).filePath(base + QStringLiteral("_review"));
    }
    if (path.isEmpty())
        return;
    if (!specGateAllows(ctx.doc, ctx.window))
        return;

    io::ReviewOptions o;
    o.path = path;
    o.lineTest = io::LineTestKind(lineTest->currentIndex());
    o.timesheetPdf = pdf->isChecked();
    o.xdts = xdts->isChecked();
    if (prefs->value(QStringLiteral("spec/checkBeforeExport"), false).toBool()) {
        const auto presets = io::loadSpecPresets();
        const QString want = prefs->value(QStringLiteral("spec/preset")).toString();
        for (const io::SpecPreset &p : presets)
            if (p.name == want || !o.runSpecCheck) {
                o.spec = p;
                o.runSpecCheck = true;
            }
    }

    // Written on a worker thread from a snapshot of the scene.
    std::shared_ptr<Scene> snap = fillops::snapshotScene(ctx.doc->scene());
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    auto result = std::make_shared<io::ReviewResult>();
    QThread *thread = QThread::create([snap, o, cancel, result]() {
        io::ReviewResult r;
        io::writeReviewPackage(*snap, o,
            [cancel](int, int) { return !cancel->load(); }, &r);
        *result = r;
    });
    auto *task = new StatusTask(ctx.window, QObject::tr("Writing review package..."),
        [cancel]() { *cancel = true; });
    QPointer<QMainWindow> window(ctx.window);
    QObject::connect(thread, &QThread::finished, ctx.window, [=]() {
        if (result->cancelled) {
            task->finish(QObject::tr("Review package cancelled."));
        } else if (!result->ok) {
            task->finish(QObject::tr("Review package failed."));
            if (window)
                QMessageBox::warning(window, QObject::tr("Review Package"), result->error);
        } else {
            task->finish(QObject::tr("Review package written: %1").arg(QFileInfo(o.path).fileName()));
            if (window && !result->violations.isEmpty())
                QMessageBox::information(window, QObject::tr("Review Package"),
                    QObject::tr("The package was written. The spec check found %1 problem(s); see "
                                "spec-report.txt.")
                        .arg(result->violations.size()));
        }
        thread->disconnect(window ? window.data() : nullptr);
        thread->deleteLater();
    });
    // Never let the window (or the app) go away under a running writer.
    QObject::connect(ctx.window, &QObject::destroyed, thread, [thread, cancel]() {
        cancel->store(true);
        thread->wait();
        delete thread;
    });
    thread->start();
}

void runApplyReview(const AppContext &ctx)
{
    if (!ctx.doc || !ctx.window)
        return;
    Preferences *prefs = Preferences::instance();
    const QString path = QFileDialog::getOpenFileName(ctx.window, QObject::tr("Read Review Result"),
        prefs->lastDirectory(), QObject::tr("Review (review.json *.zip);;All files (*)"));
    if (path.isEmpty())
        return;
    const io::ReviewFile r = io::loadReviewFile(path);
    if (!r.ok) {
        QMessageBox::warning(ctx.window, QObject::tr("Read Review Result"), r.error);
        return;
    }
    const io::ReviewApplyResult a = io::applyReview(ctx.doc, r);
    QString msg;
    if (!a.changed())
        msg = QObject::tr("The review asks for no retakes of this cut (or they are already marked).");
    else
        msg = QObject::tr("%1 drawing(s) marked for retake%2.")
                  .arg(a.drawingsMarked)
                  .arg(a.memoChanged ? QObject::tr("; the retake note was added to the cut memo") : QString());
    if (!a.unmatched.isEmpty())
        msg += QStringLiteral("\n\n") + QObject::tr("Not found in this scene: %1").arg(a.unmatched.join(QStringLiteral(", ")));
    QMessageBox::information(ctx.window, QObject::tr("Read Review Result"), msg);
}

} // namespace

WP_REGISTER_COMMAND({ "file.reviewPackage", QT_TRANSLATE_NOOP("wp::Commands", "&Review Package..."),
    "File", 540, {}, [](const AppContext &ctx) { runReviewPackage(ctx); }, {}, {},
    "actions/export" })
WP_REGISTER_COMMAND({ "file.applyReview", QT_TRANSLATE_NOOP("wp::Commands", "Review &Result (mark retakes)..."),
    "File/Import", 340, {}, [](const AppContext &ctx) { runApplyReview(ctx); }, {}, {},
    "actions/import" })

} // namespace wp
