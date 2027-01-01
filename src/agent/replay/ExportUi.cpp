#include "agent/replay/ExportUi.h"

#include "agent/Dataset.h"
#include "agent/replay/Library.h"
#include "agent/replay/ReplayVideo.h"
#include "app/Preferences.h"
#include "io/export/ExportWriters.h"
#include "widgets/kit/Kit.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QMessageBox>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QLabel>
#include <QStandardPaths>
#include <QThread>
#include <QUrl>
#include <QVBoxLayout>

#include <atomic>
#include <memory>

namespace wp::agent {
namespace {
    QString said(const char *text)
    {
        return QCoreApplication::translate("wp::RecordingExport", text);
    }

    // The main window: closing a replay or the list does not end an export.
    QWidget *outermost(QWidget *widget)
    {
        while (widget && widget->parentWidget())
            widget = widget->parentWidget();
        return widget ? widget->window() : nullptr;
    }

    // A small window of its own with the progress and the time left. Closing
    // it, or Cancel, stops the work. Nothing waits for it: drawing goes on.
    class Running : public QDialog {
    public:
        // `job` runs on a thread; what it returns is shown on the window's
        // thread afterwards.
        Running(QWidget *parent, const QString &title,
            std::function<std::function<void()>(const io::Progress &)> job)
            : QDialog(outermost(parent))
        {
            setWindowTitle(title);
            setAttribute(Qt::WA_DeleteOnClose);
            auto *layout = new QVBoxLayout(this);
            auto *bar = new QProgressBar(this);
            bar->setRange(0, 1000);
            bar->setMinimumWidth(kit::px(320));
            auto *left = new QLabel(said("Starting…"), this);
            left->setProperty("dim", true);
            auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
            layout->addWidget(bar);
            layout->addWidget(left);
            layout->addWidget(buttons);
            connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

            auto state = std::make_shared<State>();
            m_state = state;
            QPointer<Running> self(this);
            QElapsedTimer clock;
            clock.start();
            m_thread = QThread::create([state, self, job = std::move(job), clock] {
                int shown = -1;
                auto done = job([&](double part) {
                    const int now = int(part * 1000);
                    if (now != shown) {
                        shown = now;
                        const qint64 ms = clock.elapsed();
                        QMetaObject::invokeMethod(qApp, [self, now, ms] {
                            if (self)
                                self->progress(now, ms);
                        });
                    }
                    return !state->cancel.load();
                });
                QMetaObject::invokeMethod(qApp, [self, done = std::move(done), state] {
                    if (self)
                        self->hide();
                    if (!state->cancel && done)
                        done();
                    if (self)
                        self->close();
                });
            });
            connect(m_thread, &QThread::finished, m_thread, &QObject::deleteLater);
            m_bar = bar;
            m_left = left;
            m_thread->start();
            show();
        }
        ~Running() override
        {
            m_state->cancel = true;
            if (m_thread)
                m_thread->wait();
        }

    private:
        struct State {
            std::atomic<bool> cancel { false };
        };
        void progress(int permille, qint64 ms)
        {
            m_bar->setValue(permille);
            if (permille > 20 && ms > 1000) {
                const qint64 seconds = ms * (1000 - permille) / permille / 1000;
                m_left->setText(seconds >= 90 ? said("About %1 minutes left").arg((seconds + 30) / 60)
                                              : said("About %1 seconds left").arg(seconds + 1));
            }
        }
        std::shared_ptr<State> m_state;
        QPointer<QThread> m_thread;
        QProgressBar *m_bar = nullptr;
        QLabel *m_left = nullptr;
    };

    void tell(QWidget *parent, const QString &title, const QString &text, const QString &folder)
    {
        QMessageBox box(QMessageBox::Information, title, text, QMessageBox::Ok, parent);
        box.setTextFormat(Qt::PlainText);
        QPushButton *show = folder.isEmpty() ? nullptr : box.addButton(said("Show in Folder"), QMessageBox::ActionRole);
        box.exec();
        if (show && box.clickedButton() == show)
            QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    }

    QString startFolder()
    {
        const auto dir = Preferences::instance()->value("export/dir").toString();
        if (!dir.isEmpty() && QFileInfo(dir).isDir())
            return dir;
        const auto movies = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
        return movies.isEmpty() || !QFileInfo(movies).isDir() ? QDir::homePath() : movies;
    }

    QString fileName(const QString &database)
    {
        QString name = recordingName(database).trimmed();
        for (QChar &c : name)
            if (QStringLiteral("\\/:*?\"<>|").contains(c) || c < ' ')
                c = '_';
        return name.isEmpty() ? said("recording") : name.left(80);
    }
}

void exportRecordingVideo(QWidget *parent, const QString &database)
{
    QDialog dlg(parent);
    dlg.setWindowTitle(said("Export Video"));
    auto *layout = new QVBoxLayout(&dlg);
    const bool ffmpeg = !io::findFfmpeg().isEmpty();
    const auto choice = [&](const QString &label, const QStringList &items, const QString &key, int def) {
        auto *c = new kit::Choice(label, &dlg);
        c->addItems(items);
        c->setCurrentIndex(std::clamp(Preferences::instance()->value(key, def).toInt(), 0, int(items.size()) - 1));
        c->setMinimumWidth(kit::px(380));
        layout->addWidget(c);
        return c;
    };
    QStringList formats { said("MP4") };
    if (ffmpeg)
        formats << said("Lossless");
    auto *format = choice(said("Format"), formats, "recording/videoFormat", 0);
    auto *size = choice(said("Size"), { said("1080p"), said("Project"), said("Vertical") }, "recording/videoSize", 0);
    auto *length = choice(said("Length"), { said("30 s"), said("60 s"), said("3 min"), said("As drawn") },
        "recording/videoLength", 1);
    auto *rate = choice(said("Frames a second"), { "24", "30", "60" }, "recording/videoRate", 1);
    auto *pen = new kit::Toggle(said("Show the pen"), &dlg);
    pen->setChecked(Preferences::instance()->value("recording/videoPen", true).toBool());
    layout->addWidget(pen);
    auto *hold = new kit::Toggle(said("Hold the finished picture at the end"), &dlg);
    hold->setChecked(Preferences::instance()->value("recording/videoHold", true).toBool());
    layout->addWidget(hold);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dlg);
    buttons->addButton(said("Export…"), QDialogButtonBox::AcceptRole);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted)
        return;

    VideoOptions o;
    o.lossless = format->currentIndex() == 1;
    o.size = VideoOptions::Size(size->currentIndex());
    o.seconds = QList<double> { 30, 60, 180, 0 }.value(length->currentIndex(), 60);
    o.fps = QList<double> { 24, 30, 60 }.value(rate->currentIndex(), 30);
    o.pen = pen->isChecked();
    o.hold = hold->isChecked() ? 2 : 0;
    auto *prefs = Preferences::instance();
    prefs->setValue("recording/videoFormat", format->currentIndex());
    prefs->setValue("recording/videoSize", size->currentIndex());
    prefs->setValue("recording/videoLength", length->currentIndex());
    prefs->setValue("recording/videoRate", rate->currentIndex());
    prefs->setValue("recording/videoPen", o.pen);
    prefs->setValue("recording/videoHold", hold->isChecked());

    const QString ext = o.lossless ? "mkv" : "mp4";
    o.path = QFileDialog::getSaveFileName(parent, said("Export Video"),
        QDir(startFolder()).filePath(fileName(database) + "." + ext),
        o.lossless ? said("Matroska (*.mkv)") : said("MP4 video (*.mp4)"));
    if (o.path.isEmpty())
        return;
    if (QFileInfo(o.path).suffix().compare(ext, Qt::CaseInsensitive) != 0)
        o.path += "." + ext;
    prefs->setValue("export/dir", QFileInfo(o.path).absolutePath());

    QPointer<QWidget> window(outermost(parent));
    new Running(parent, said("Exporting video"), [database, o, window](const io::Progress &progress) {
        Store store(database, false);
        const VideoResult r = exportReplayVideo(store, o, progress);
        return std::function<void()>([r, window] {
            if (r.cancelled)
                return;
            const QString text = r.pictures ? r.error
                : r.ok ? said("The video is in %1").arg(QDir::toNativeSeparators(r.written))
                       : said("The video was not written.\n%1").arg(r.error);
            tell(window, said("Export Video"), text, r.ok ? QFileInfo(r.written).absolutePath() : QString());
        });
    });
}

void exportRecordingDataset(QWidget *parent, const QString &database)
{
    if (QMessageBox::question(parent, said("Export training data?"),
            said("This creates a separate local copy of the project, input, notes and pictures. Only "
                 "export work you have rights to use. Artist, author, memo and timesheet text is left "
                 "out; review other text and images for personal information before sharing. Deleting "
                 "recordings will not delete exported copies."),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes)
        return;
    bool ok;
    const auto lesson = QInputDialog::getText(
        parent, said("Lesson"), said("Title"), QLineEdit::Normal, fileName(database), &ok);
    if (!ok)
        return;
    const int rating = QInputDialog::getInt(parent, said("Rating"), said("Quality"), 3, 1, 5, 1, &ok);
    if (!ok)
        return;
    const auto out = QFileDialog::getExistingDirectory(parent, said("Dataset parent folder"), startFolder());
    if (out.isEmpty())
        return;
    const QString folder = freeFolderName(QDir(out).filePath("lesson-" + QFileInfo(database).baseName().left(8)));
    QPointer<QWidget> window(outermost(parent));
    new Running(parent, said("Exporting dataset"), [=](const io::Progress &progress) {
        Store store(database, false);
        DatasetResult result;
        const bool done = exportDataset(store, folder, lesson, rating, progress, &result);
        return std::function<void()>([done, result, folder, window] {
            QString text = done ? said("The dataset is in %1").arg(QDir::toNativeSeparators(folder))
                                : said("The dataset was not written.\n%1").arg(result.error);
            if (!result.leftOut.isEmpty())
                text += said("\n\nLeft out, because it could not be read:\n%1")
                            .arg(result.leftOut.mid(0, 8).join('\n'));
            tell(window, said("Export dataset"), text, done ? folder : QString());
        });
    });
}
}
