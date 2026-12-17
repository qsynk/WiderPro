// File > Import > Video as Reference Layer, and File > New from Movie.

#include <cmath>
#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/Preferences.h"
#include "app/StatusTask.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "io/export/ExportWriters.h"
#include "io/import/VideoImport.h"
#include "app/PlaybackController.h"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QMessageBox>
#include <QPointer>
#include <QSpinBox>
#include <QVBoxLayout>

namespace wp {

namespace {

QString videoFilter()
{
    return QObject::tr("Video (*.mp4 *.mov *.m4v *.mkv *.avi *.webm *.mpg *.mpeg *.wmv *.gif);;All files (*)");
}

class VideoOptionsDialog : public QDialog {
    Q_OBJECT

public:
    VideoOptionsDialog(bool newScene, double durationSeconds, QWidget *parent)
        : QDialog(parent)
    {
        setWindowTitle(newScene ? tr("New Scene from Movie") : tr("Import Video"));
        auto *root = new QVBoxLayout(this);
        auto *form = new QFormLayout;
        root->addLayout(form);
        m_start = new QDoubleSpinBox(this);
        m_start->setRange(0, 86400);
        m_start->setDecimals(2);
        m_start->setSuffix(tr(" s"));
        m_end = new QDoubleSpinBox(this);
        m_end->setRange(0, 86400);
        m_end->setDecimals(2);
        m_end->setSuffix(tr(" s"));
        m_end->setSpecialValueText(tr("End of video"));
        m_end->setToolTip(durationSeconds > 0 ? tr("The video is %1 s long.").arg(durationSeconds, 0, 'f', 2)
                                              : QString());
        m_step = new QSpinBox(this);
        m_step->setRange(1, 24);
        m_step->setToolTip(tr("Takes every Nth frame (at the scene rate) and holds it for N frames: 2 draws on twos."));
        form->addRow(tr("Start"), m_start);
        form->addRow(tr("End"), m_end);
        form->addRow(tr("Every Nth frame"), m_step);
        if (!newScene) {
            m_extend = new QCheckBox(tr("Extend the scene to fit the video"), this);
            form->addRow(m_extend);
        }
        m_reference = new QCheckBox(tr("Reference layer"), this);
        m_reference->setChecked(true);
        m_draft = new QCheckBox(tr("Draft layer (not exported)"), this);
        m_draft->setChecked(true);
        form->addRow(m_reference);
        form->addRow(m_draft);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        root->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    }

    void fill(io::VideoImportOptions &o) const
    {
        o.startSeconds = m_start->value();
        o.endSeconds = m_end->value() > m_start->value() ? m_end->value() : 0;
        o.step = m_step->value();
        o.extendScene = m_extend && m_extend->isChecked();
        o.markReference = m_reference->isChecked();
        o.markDraft = m_draft->isChecked();
    }

private:
    QDoubleSpinBox *m_start = nullptr;
    QDoubleSpinBox *m_end = nullptr;
    QSpinBox *m_step = nullptr;
    QCheckBox *m_extend = nullptr;
    QCheckBox *m_reference = nullptr;
    QCheckBox *m_draft = nullptr;
};

void runVideoImport(const AppContext &ctx, bool newScene)
{
    if (!ctx.doc || !ctx.window)
        return;
    const QString ffmpeg = io::findFfmpeg();
    if (ffmpeg.isEmpty()) {
        QMessageBox::warning(ctx.window, QObject::tr("Import Video"), io::ffmpegMissingMessage());
        return;
    }
    Preferences *prefs = Preferences::instance();
    const QString start = prefs->value(QStringLiteral("import/dir"), prefs->lastDirectory()).toString();
    const QString path = QFileDialog::getOpenFileName(ctx.window,
        newScene ? QObject::tr("New Scene from Movie") : QObject::tr("Import Video"), start,
        videoFilter());
    if (path.isEmpty())
        return;
    prefs->setValue(QStringLiteral("import/dir"), QFileInfo(path).absolutePath());
    const io::VideoInfo info = io::probeVideo(path, ffmpeg);
    if (!info.ok) {
        QMessageBox::warning(ctx.window, QObject::tr("Import Video"), info.error);
        return;
    }
    VideoOptionsDialog dlg(newScene, info.duration, ctx.window);
    if (dlg.exec() != QDialog::Accepted)
        return;
    io::VideoImportOptions o;
    o.ffmpeg = ffmpeg;
    o.newScene = newScene;
    dlg.fill(o);
    const Scene &sc = ctx.doc->scene();
    if (!newScene) {
        o.target = QSize(sc.width, sc.height);
        o.sceneFps = sc.fps;
        o.placeAtFrame = ctx.doc->currentFrame();
        o.sceneFrameLimit = std::max(0, sc.frameCount - o.placeAtFrame);
    }

    Document *doc = ctx.doc;
    auto *job = new io::VideoImportJob(path, o, doc->editSerial(), ctx.window);
    const int w = sc.width, h = sc.height, fc = sc.frameCount;
    const double fps = sc.fps;
    QObject::connect(doc, &Document::documentReset, job, &io::VideoImportJob::cancel);
    auto *task = new StatusTask(ctx.window, QObject::tr("Importing video..."), [job]() { job->cancel(); });
    // Estimated frame count for the progress bar (the exact count is only known at the end).
    {
        const double rate = newScene || o.sceneFps <= 0 ? std::max(1.0, info.fps) : o.sceneFps;
        const double endS = o.endSeconds > 0 ? std::min(o.endSeconds, info.duration) : info.duration;
        const int expected = std::max(1,
            int(std::ceil(std::max(0.0, endS - o.startSeconds) * rate / std::max(1, o.step))));
        QObject::connect(job, &io::VideoImportJob::progress, task,
            [task, expected](int n) { task->setProgress(std::min(n, expected), expected); });
    }
    QPointer<Document> docGuard(doc);
    QPointer<QMainWindow> window(ctx.window);
    QObject::connect(job, &io::VideoImportJob::finished, ctx.window,
        [=]() {
            const io::VideoDecoded &r = job->result();
            QString message;
            if (!docGuard || !window) {
                message = QObject::tr("Video import dropped: the document was closed.");
            } else if (r.cancelled) {
                message = QObject::tr("Video import cancelled.");
            } else if (!r.ok()) {
                message = QObject::tr("Video import failed.");
                QMessageBox::warning(window, QObject::tr("Import Video"), r.error);
            } else {
                // The decoded frames only depend on the scene's size, rate and length: an edit
                // elsewhere does not invalidate them, a change to those (or "New", which replaces
                // everything) does.
                const Scene &now = docGuard->scene();
                const bool geometrySame = now.width == w && now.height == h && now.fps == fps
                    && now.frameCount == fc;
                const bool stale = docGuard->editSerial() != job->serial();
                if (stale && (job->options().newScene || !geometrySame)) {
                    message = QObject::tr("Video import dropped: the scene changed while it was being decoded.");
                } else if (job->options().newScene
                    && !(qobject_cast<MainWindow *>(window) && qobject_cast<MainWindow *>(window)->maybeSave())) {
                    message = QObject::tr("Video import cancelled.");
                } else {
                    if (job->options().newScene) {
                        if (auto *mwin = qobject_cast<MainWindow *>(window); mwin && mwin->playback())
                            mwin->playback()->stop();
                    }
                    QString err;
                    Layer *l = io::applyVideoImport(docGuard, job->path(), r, job->options(), &err);
                    if (l) {
                        message = QObject::tr("Imported %1 frames from %2.")
                                      .arg(r.frames.size())
                                      .arg(QFileInfo(job->path()).fileName());
                        if (job->options().newScene)
                            if (auto *mwin = qobject_cast<MainWindow *>(window); mwin && mwin->canvas())
                                mwin->canvas()->resetView();
                    } else {
                        message = QObject::tr("Video import failed.");
                        QMessageBox::warning(window, QObject::tr("Import Video"), err);
                    }
                }
            }
            task->finish(message);
            job->deleteLater();
        });
    job->start();
}

} // namespace

WP_REGISTER_COMMAND({ "file.importVideo",
    QT_TRANSLATE_NOOP("wp::Commands", "&Video as Reference Layer..."), "File/Import", 330, {},
    [](const AppContext &ctx) { runVideoImport(ctx, false); }, {}, {}, "actions/import" })
WP_REGISTER_COMMAND({ "file.newFromMovie", QT_TRANSLATE_NOOP("wp::Commands", "New Scene from &Movie..."),
    "File", 105, {}, [](const AppContext &ctx) { runVideoImport(ctx, true); }, {}, {},
    "actions/import" })

} // namespace wp

#include "VideoImportCommands.moc"
