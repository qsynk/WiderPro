#include "agent/Dataset.h"
#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "io/ProjectProgress.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QInputDialog>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QSlider>
#include <QStandardPaths>
#include <QStatusBar>
#include <QThread>
#include <QUuid>
#include <QVBoxLayout>

#include <atomic>
#include <utility>

namespace wp::agent {
namespace {
    QString root()
    {
        auto path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        return path.isEmpty() ? QString() : path + "/training-v1";
    }
    void fail(QWidget *parent)
    {
        QMessageBox::warning(parent, QObject::tr("Training data"),
            QObject::tr("Operation failed. Check recording integrity, free space and destination. "
                        "Choose a new filename for exports."));
    }
    // Runs an export on a worker thread. A database connection belongs to the
    // thread that opened it, so the job gets its own.
    void exportRecording(QWidget *parent, const QString &label, const QString &path,
        const std::function<bool(const Store &, const io::Progress &)> &job)
    {
        bool cancelled = false;
        const bool ok = io::runWithProgress(
            parent, label,
            [&](const io::Progress &progress) {
                Store store(path, false);
                return store.good() && job(store, progress);
            },
            &cancelled);
        if (!ok && !cancelled)
            fail(parent);
    }
    void viewer(QWidget *parent, const QString &path)
    {
        Store db(path, false);
        if (!db.count()) {
            fail(parent);
            return;
        }
        QDialog dlg(parent);
        dlg.setWindowTitle(QObject::tr("Local replay"));
        QVBoxLayout layout(&dlg);
        QLabel image, status;
        status.setTextFormat(Qt::PlainText);
        QSlider position(Qt::Horizontal);
        position.setRange(1, db.count());
        QComboBox timing;
        timing.addItems(
            { QObject::tr("Original"), QObject::tr("Compressed"), QObject::tr("Fixed") });
        QPushButton play(QObject::tr("Play / pause")), video(QObject::tr("Export lossless video…")),
            dataset(QObject::tr("Export local dataset…"));
        layout.addWidget(&image);
        layout.addWidget(&status);
        layout.addWidget(&position);
        layout.addWidget(&timing);
        layout.addWidget(&play);
        layout.addWidget(&video);
        layout.addWidget(&dataset);
        Replay state;
        QTimer timer;
        auto show = [&](int n) {
            auto step = db.read(n);
            QImage frame;
            if (db.seek(state, n))
                frame = replayImage(state, step, true);
            if (frame.isNull()) {
                timer.stop();
                status.setText(QObject::tr("Replay failed at step %1").arg(n));
                play.setEnabled(false);
                dataset.setEnabled(false);
                video.setEnabled(false);
                return;
            }
            image.setPixmap(QPixmap::fromImage(
                frame.scaled(640, 360, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
            status.setText(
                QString("%1 / %2   %3").arg(n).arg(db.count()).arg(step.action.left(60)));
            if (n >= db.count())
                timer.stop();
            else
                timer.setInterval(replayDelay(db.read(n + 1), timing.currentIndex()));
        };
        QObject::connect(&position, &QSlider::valueChanged, &dlg, show);
        QObject::connect(
            &timer, &QTimer::timeout, &dlg, [&] { position.setValue(position.value() + 1); });
        QObject::connect(&play, &QPushButton::clicked, &dlg, [&] {
            if (timer.isActive())
                timer.stop();
            else if (db.count() > 1) {
                if (position.value() == db.count())
                    position.setValue(1);
                timer.start();
            }
        });
        QObject::connect(&video, &QPushButton::clicked, &dlg, [&] {
            timer.stop();
            auto out = QFileDialog::getSaveFileName(
                &dlg, QObject::tr("New video file"), "replay.mkv", "Matroska (*.mkv)");
            if (!out.isEmpty())
                exportRecording(&dlg, QObject::tr("Exporting video..."), path,
                    [out, mode = timing.currentIndex()](
                        const Store &store, const io::Progress &progress) {
                        return exportReplay(store, out, mode, progress);
                    });
        });
        QObject::connect(&dataset, &QPushButton::clicked, &dlg, [&] {
            timer.stop();
            if (QMessageBox::question(&dlg, QObject::tr("Export training data?"),
                    QObject::tr("This creates a separate local copy of the project, input, notes "
                                "and pictures. Only export work you have rights to use. Artist, "
                                "author, memo and timesheet text is left out; review other text and "
                                "images for personal information before sharing. Deleting "
                                "recordings will not delete exported copies."),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
                != QMessageBox::Yes)
                return;
            bool ok;
            auto lesson = QInputDialog::getText(
                &dlg, QObject::tr("Lesson"), QObject::tr("Title"), QLineEdit::Normal, { }, &ok);
            if (!ok)
                return;
            int rating = QInputDialog::getInt(
                &dlg, QObject::tr("Rating"), QObject::tr("Quality"), 3, 1, 5, 1, &ok);
            if (!ok)
                return;
            auto out
                = QFileDialog::getExistingDirectory(&dlg, QObject::tr("Dataset parent folder"));
            if (!out.isEmpty())
                exportRecording(&dlg, QObject::tr("Exporting dataset..."), path,
                    [folder = out + "/lesson-" + QFileInfo(path).baseName(), lesson, rating](
                        const Store &store, const io::Progress &progress) {
                        return exportDataset(store, folder, lesson, rating, progress);
                    });
        });
        show(1);
        dlg.exec();
    }

    // One recording: a journal on the UI thread and a thread that serializes
    // its steps and owns the database. Drawing never waits for the disk.
    class Recording {
    public:
        Recording(AppContext c, const QString &path, std::function<QString()> phase)
            : m_worker(new QObject)
            , m_store(std::make_shared<std::unique_ptr<Store>>())
        {
            m_worker->moveToThread(&m_thread);
            m_thread.setObjectName("wpRecording");
            m_thread.start();
            // A database connection belongs to the thread that opened it.
            QMetaObject::invokeMethod(
                m_worker,
                [store = m_store, path] {
                    *store = std::make_unique<Store>(path, true);
                    if (!(*store)->good())
                        store->reset();
                },
                Qt::BlockingQueuedConnection);
            if (!*m_store)
                return;
            m_journal = std::make_unique<Journal>(
                c,
                [store = m_store, phase = std::move(phase)](const Step &s) {
                    return (*store)->append(s, s.picture.get(), phase());
                },
                [worker = m_worker](std::function<void()> job) {
                    QMetaObject::invokeMethod(worker, std::move(job), Qt::QueuedConnection);
                });
        }
        ~Recording()
        {
            close({ });
            m_thread.wait();
        }
        Journal *journal() const { return m_journal.get(); }
        // Ends the recording. The remaining steps are written in the
        // background; `done(saved)` then runs on that thread.
        void close(std::function<void(bool)> done)
        {
            m_journal.reset();
            if (std::exchange(m_closed, true))
                return; // The worker object may be gone already
            QMetaObject::invokeMethod(
                m_worker,
                [this, store = m_store, worker = m_worker, done = std::move(done)] {
                    const bool saved = *store && (*store)->flush();
                    store->reset();
                    if (done)
                        done(saved);
                    worker->deleteLater();
                    m_thread.quit();
                },
                Qt::QueuedConnection);
        }
        bool finished() const { return m_thread.isFinished(); }

    private:
        QThread m_thread;
        QObject *m_worker; // Lives in the thread and is deleted there
        bool m_closed = false;
        std::shared_ptr<std::unique_ptr<Store>> m_store; // Used only in the thread
        std::unique_ptr<Journal> m_journal;
    };

    class Training : public QObject {
    public:
        explicit Training(AppContext ctx)
            : QObject(ctx.window)
            , c(ctx)
        {
            setObjectName("wpTraining");
            connect(c.doc, &Document::projectReplaced, this, [this] { stop(false); });
            connect(&health, &QTimer::timeout, this, [this] {
                if (auto *j = journal(); j && !j->good()) {
                    stop(false);
                    fail(c.window);
                }
            });
        }
        ~Training() override { closing.reset(); }
        Journal *journal() const { return recording ? recording->journal() : nullptr; }
        // True while the last steps of a stopped recording are being written.
        bool busy() const { return closing && !closing->finished(); }
        void stop(bool finish)
        {
            health.stop();
            if (auto *j = journal(); j && finish && !j->paused())
                j->checkpoint("end");
            if (recording) {
                closing = std::move(recording);
                closing->close([self = QPointer(this), window = c.window, finish](bool saved) {
                    if (finish && !saved)
                        QMetaObject::invokeMethod(
                            qApp, [self, window] { if (self) fail(window); }, Qt::QueuedConnection);
                });
            }
            if (badge)
                badge->deleteLater();
            badge = nullptr;
        }
        void toggle()
        {
            auto *j = journal();
            if (!j)
                return;
            j->pause(!j->paused());
            badge->setText(j->paused() ? tr("Recording paused") : tr("Recording · Pause"));
        }
        void note()
        {
            if (!journal() || journal()->paused())
                return;
            bool ok;
            auto text = QInputDialog::getText(
                c.window, tr("Intent"), tr("What are you drawing?"), QLineEdit::Normal, { }, &ok);
            if (ok && journal() && !text.isEmpty())
                journal()->note("note " + text.left(512));
        }
        void open()
        {
            QDialog dlg(c.window);
            dlg.setWindowTitle(tr("Training data"));
            QVBoxLayout layout(&dlg);
            QLabel info(tr(
                "Help train drawing AI (optional)\n\nWiderPro can record how you draw (pen "
                "strokes, pressure, tool and menu use, settings and canvas snapshots) and save it "
                "on this computer as training data for AI drawing models. Nothing leaves your "
                "computer unless you export or share it. Recording is off unless you turn it on. "
                "You can pause it at any time, turn it off per project, and delete everything it "
                "has recorded here.\n\nRecording covers this project until stopped or closed. "
                "Checkpoints include the entire project, including edits made during a pause once "
                "you resume. Local recordings are unencrypted. No model is trained by WiderPro."));
            info.setWordWrap(true);
            info.setMinimumWidth(420);
            layout.addWidget(&info);
            QCheckBox adult(tr("I am 18 or older and agree to local recording."));
            QPushButton start(tr("Turn on recording")), stopBtn(tr("Stop recording")),
                pause(tr("Pause / resume")), remove(tr("Delete all recordings…")),
                view(tr("View recordings…")), close(tr("Close"));
            QComboBox phases;
            phases.addItems({ tr("Construction"), tr("Rough"), tr("Line art"), tr("Flats"),
                tr("Shadow"), tr("Highlight"), tr("Effects"), tr("Timing") });
            phases.setCurrentIndex(phase);
            layout.addWidget(&phases);
            layout.addWidget(&adult);
            layout.addWidget(&start);
            layout.addWidget(&pause);
            layout.addWidget(&stopBtn);
            layout.addWidget(&view);
            layout.addWidget(&remove);
            layout.addWidget(&close);
            close.setDefault(true);
            start.setEnabled(false);
            start.setVisible(!journal());
            adult.setVisible(!journal());
            stopBtn.setVisible(journal() != nullptr);
            pause.setVisible(journal() != nullptr);
            view.setEnabled(!journal() && !busy());
            remove.setEnabled(!journal() && !busy());
            connect(&adult, &QCheckBox::toggled, &start, &QPushButton::setEnabled);
            connect(&phases, &QComboBox::currentIndexChanged, &dlg, [this](int n) { phase = n; });
            connect(&close, &QPushButton::clicked, &dlg, &QDialog::reject);
            connect(&pause, &QPushButton::clicked, &dlg, [&] {
                toggle();
                dlg.accept();
            });
            connect(&stopBtn, &QPushButton::clicked, &dlg, [&] {
                stop(true);
                dlg.accept();
            });
            connect(&start, &QPushButton::clicked, &dlg, [&] {
                if (!adult.isChecked() || journal() || busy() || root().isEmpty()
                    || QFileInfo(root()).isSymLink() || !QDir().mkpath(root())) {
                    fail(&dlg);
                    return;
                }
                auto path = root() + "/" + QUuid::createUuid().toString(QUuid::Id128) + ".db";
                recording = std::make_unique<Recording>(c, path, [this] {
                    static const QStringList phases = { "construction", "rough", "line", "flats",
                        "shadow", "highlight", "effects", "timing" };
                    return phases.value(phase);
                });
                if (!journal() || !journal()->good()) {
                    stop(false);
                    fail(&dlg);
                    return;
                }
                badge = new QPushButton(tr("Recording · Pause"), c.window);
                c.window->statusBar()->addPermanentWidget(badge);
                connect(badge, &QPushButton::clicked, this, &Training::toggle);
                health.start(1000);
                dlg.accept();
            });
            connect(&view, &QPushButton::clicked, &dlg, [&] {
                if (root().isEmpty() || !QDir(root()).exists())
                    return;
                auto files = QDir(root()).entryList(
                    { "*.db" }, QDir::Files | QDir::NoSymLinks, QDir::Time);
                if (files.isEmpty())
                    return;
                QStringList labels;
                for (const auto &file : files)
                    labels << QFileInfo(root() + "/" + file).lastModified().toString(Qt::ISODate)
                            + " " + file.left(8);
                auto name = QInputDialog::getItem(
                    &dlg, tr("Recordings"), tr("Choose recording"), labels, 0, false);
                if (labels.contains(name))
                    viewer(&dlg, root() + "/" + files.at(labels.indexOf(name)));
            });
            connect(&remove, &QPushButton::clicked, &dlg, [&] {
                if (!root().isEmpty() && !QFileInfo(root()).isSymLink()
                    && QMessageBox::question(&dlg, tr("Delete recordings"),
                           tr("Permanently delete all local recordings? Exported files stay in "
                              "place."),
                           QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
                        == QMessageBox::Yes) {
                    QDir dir(root());
                    for (auto &name :
                        dir.entryList({ "*.db", "*.db-shm", "*.db-wal", "*.db-journal" },
                            QDir::Files | QDir::NoSymLinks))
                        if (!dir.remove(name)) {
                            fail(&dlg);
                            return;
                        }
                    dlg.accept();
                }
            });
            dlg.exec();
        }

    private:
        AppContext c;
        QTimer health;
        std::atomic<int> phase { 0 }; // Also read by the recording thread
        QPointer<QPushButton> badge;
        std::unique_ptr<Recording> recording;
        std::unique_ptr<Recording> closing; // Stopped, still writing
    };

    Training *training(AppContext c)
    {
        if (auto *existing = c.window->findChild<QObject *>("wpTraining"))
            return static_cast<Training *>(existing);
        return new Training(c);
    }
}
WP_REGISTER_COMMAND({ "training.manage", QT_TRANSLATE_NOOP("wp::Commands", "Training Data..."),
    "Window", 860, { }, [](const AppContext &c) { training(c)->open(); } })
WP_REGISTER_COMMAND(
    { "training.pause", QT_TRANSLATE_NOOP("wp::Commands", "Pause or Resume Recording"), "Window",
        861, "Ctrl+Alt+Pause", [](const AppContext &c) { training(c)->toggle(); } })
WP_REGISTER_COMMAND({ "training.note", QT_TRANSLATE_NOOP("wp::Commands", "Record Intent..."),
    "Window", 862, "Ctrl+Alt+N", [](const AppContext &c) { training(c)->note(); } })
}
