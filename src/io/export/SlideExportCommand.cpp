// "Export Slides...": PDF, pictures or a video, chosen on a small card.

#include "io/export/SlideExportCommand.h"

#include "app/CommandRegistry.h"
#include "app/Preferences.h"
#include "app/StatusTask.h"
#include "core/Document.h"
#include "io/export/ExportWriters.h"
#include "io/export/PageExport.h"
#include "io/export/SlideExport.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/Kit.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QLineEdit>
#include <QMainWindow>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QThread>
#include <QVBoxLayout>

namespace wp {

namespace {

    const char *const kWhere = "export/slidesFolder";

    class SlideExportCard : public QDialog {
        Q_DECLARE_TR_FUNCTIONS(wp::SlideExportCard)

    public:
        enum Kind { Pdf, Pictures, Video };

        SlideExportCard(const QString &folder, const QString &name, QWidget *parent)
            : QDialog(parent)
        {
            setWindowTitle(tr("Export Slides"));
            auto *root = new QVBoxLayout(this);
            auto *form = new OptionsForm(this);
            form->addButtonRow(tr("As"), { tr("PDF"), tr("Pictures"), tr("Video") }, 0, [this](int i) {
                kind = Kind(i);
                update();
            });
            m_notes = form->addCheck(tr("With the notes"), false, [this](bool on) { notes = on; });
            m_seconds = form->addSlider(tr("Seconds for a slide"), 1, 30, seconds, 0,
                [this](double v) { seconds = v; });
            m_note = form->addNote(ffmpegNote());
            root->addWidget(form);
            auto *row = new QHBoxLayout;
            m_path = new QLineEdit(QDir(folder).filePath(name), this);
            auto *browse = new kit::IconButton(QStringLiteral("actions/folder"), tr("Choose where"), this);
            connect(browse, &QToolButton::clicked, this, [this] {
                const QString chosen = QFileDialog::getSaveFileName(this, tr("Export Slides"), m_path->text());
                if (!chosen.isEmpty())
                    m_path->setText(chosen);
            });
            row->addWidget(m_path, 1);
            row->addWidget(browse);
            root->addLayout(row);
            auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
            m_ok = buttons->button(QDialogButtonBox::Ok);
            m_ok->setText(tr("Export"));
            connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
            connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
            root->addWidget(buttons);
            setMinimumWidth(kit::px(360));
            update();
        }

        QString path() const
        {
            const QFileInfo info(m_path->text());
            const char *const suffix[] = { "pdf", "png", "mp4" };
            return info.dir().filePath(info.completeBaseName() + QLatin1Char('.') + QLatin1String(suffix[kind]));
        }

        Kind kind = Pdf;
        bool notes = false;
        double seconds = 4;

    private:
        static QString ffmpegNote()
        {
            return tr("Video needs FFmpeg, which was not found. Install it or set its path in Preferences.");
        }
        void update()
        {
            const bool missing = kind == Video && io::findFfmpeg().isEmpty();
            m_notes->setEnabled(kind == Pdf);
            m_seconds->setEnabled(kind == Video);
            m_note->setVisible(missing);
            m_ok->setEnabled(!missing);
        }

        QWidget *m_notes, *m_seconds, *m_note;
        QPushButton *m_ok;
        QLineEdit *m_path;
    };

    void runVideo(const AppContext &ctx, const io::Slides &slides, const QString &path, double seconds)
    {
        auto cancel = std::make_shared<std::atomic<bool>>(false);
        auto *main = ctx.window;
        const QPointer<StatusTask> task(
            new StatusTask(main, QObject::tr("Exporting video"), [cancel] { *cancel = true; }));
        auto error = std::make_shared<QString>();
        auto ok = std::make_shared<bool>(false);
        const double fps = ctx.doc->scene().fps;
        QThread *thread = QThread::create([=]() {
            *ok = io::exportSlidesVideo(slides, path, seconds, fps, *cancel, [task](int done, int total) {
                if (task)
                    QMetaObject::invokeMethod(task.data(), [task, done, total] {
                        if (task)
                            task->setProgress(done, total);
                    });
            }, error.get());
        });
        thread->setParent(main);
        QObject::connect(thread, &QThread::finished, main, [=]() {
            if (task)
                task->finish(*ok ? QObject::tr("Video exported")
                        : *cancel ? QObject::tr("Export cancelled")
                                  : QObject::tr("Export failed"));
            if (!*ok && !*cancel)
                QMessageBox::warning(main, QObject::tr("Export Slides"), *error);
            thread->deleteLater();
        });
        QObject::connect(main, &QObject::destroyed, thread, [cancel] { *cancel = true; }, Qt::DirectConnection);
        thread->start(QThread::LowPriority);
    }

} // namespace

void exportSlidesOf(const AppContext &ctx, const QVector<int> &which)
{
    if (!ctx.doc || !ctx.window)
        return;
    const QString file = ctx.doc->filePath();
    const QString folder = Preferences::instance()
                               ->value(QLatin1String(kWhere), file.isEmpty() ? QDir::homePath() : QFileInfo(file).path())
                               .toString();
    const QString name = (file.isEmpty() ? QStringLiteral("slides") : QFileInfo(file).completeBaseName())
        + QStringLiteral(".pdf");
    SlideExportCard card(folder, name, ctx.window);
    if (card.exec() != QDialog::Accepted)
        return;
    const QString path = card.path();
    Preferences::instance()->setValue(QLatin1String(kWhere), QFileInfo(path).path());
    const io::Slides slides = io::snapshotPages(ctx.doc->scene(), which);
    if (card.kind == SlideExportCard::Video) {
        runVideo(ctx, slides, path, card.seconds);
        return;
    }
    QString error;
    const bool ok = card.kind == SlideExportCard::Pdf
        ? io::exportSlidesPdf(slides, path, card.notes, &error)
        : io::exportSlidePictures(slides, path, nullptr, &error);
    if (!ok)
        QMessageBox::warning(ctx.window, QObject::tr("Export Slides"), error);
}

WP_REGISTER_COMMAND({ "slides.export", QT_TRANSLATE_NOOP("wp::Commands", "Export S&lides..."), "File", 523, {},
    [](const AppContext &ctx) { exportSlidesOf(ctx, {}); },
    [](const AppContext &ctx) { return ctx.doc && ctx.doc->scene().kind != ProjectKind::Animation; }, {},
    "actions/export" })

} // namespace wp
