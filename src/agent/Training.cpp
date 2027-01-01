#include "agent/replay/Library.h"
#include "agent/replay/RecordButton.h"
#include "agent/replay/RecordingsWindow.h"
#include "agent/Store.h"
#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/Preferences.h"
#include "app/StatusTask.h"
#include "core/Document.h"
#include "widgets/kit/Kit.h"

#include <QApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QCheckBox>
#include <QDialog>
#include <QDir>
#include <QInputDialog>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QStorageInfo>
#include <QStatusBar>
#include <QThread>
#include <QUuid>
#include <QVBoxLayout>

#include <atomic>
#include <utility>
#include <vector>

namespace wp::agent {
namespace {
    QString root()
    {
        return recordingsRoot();
    }
    // One recording: a journal on the UI thread and a thread that serializes
    // its steps and owns the database. Drawing never waits for the disk.
    class Recording {
    public:
        Recording(AppContext c, const QString &path, std::function<QString()> phase)
            : m_path(path)
            , m_worker(new QObject)
            , m_store(std::make_shared<std::unique_ptr<Store>>())
        {
            m_worker->moveToThread(&m_thread);
            m_thread.setObjectName("wpRecording");
            m_thread.start(QThread::LowPriority);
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
                    // The writer gives the window a few milliseconds to finish
                    // what it is doing before it takes a processor.
                    QMetaObject::invokeMethod(
                        worker,
                        [worker, job = std::move(job)] {
                            if (!worker->property("busy").toBool()) {
                                QThread::msleep(5);
                                worker->setProperty("busy", true);
                                QTimer::singleShot(0, worker, [worker] { worker->setProperty("busy", false); });
                            }
                            job();
                        },
                        Qt::QueuedConnection);
                });
        }
        ~Recording()
        {
            close({ });
            m_thread.wait();
        }
        Journal *journal() const { return m_journal.get(); }
        const QString &path() const { return m_path; }
        // Ends the recording. The remaining steps are written in the
        // background; `done` then runs on that thread and is told how many
        // steps are in the file.
        void close(std::function<void(int)> done)
        {
            m_journal.reset();
            if (std::exchange(m_closed, true))
                return; // The worker object may be gone already
            m_thread.setPriority(QThread::NormalPriority); // Nothing is drawn that it could disturb
            QMetaObject::invokeMethod(
                m_worker,
                [this, store = m_store, worker = m_worker, done = std::move(done)] {
                    int steps = 0;
                    if (*store) {
                        (*store)->flush();
                        steps = (*store)->saved();
                    }
                    store->reset();
                    if (done)
                        done(steps);
                    worker->deleteLater();
                    m_thread.quit();
                },
                Qt::QueuedConnection);
        }
        bool finished() const { return m_thread.isFinished(); }

    private:
        QString m_path;
        QThread m_thread;
        QObject *m_worker; // Lives in the thread and is deleted there
        bool m_closed = false;
        std::shared_ptr<std::unique_ptr<Store>> m_store; // Used only in the thread
        std::unique_ptr<Journal> m_journal;
    };

    const char *const kConsent = "training/consent"; // The date it was given
    const char *const kEveryProject = "training/everyProject";

    bool consented()
    {
        return !Preferences::instance()->value(kConsent).toString().isEmpty();
    }

    QString phaseName(int n)
    {
        static const char *const names[] = { QT_TRANSLATE_NOOP("wp::Training", "Construction"),
            QT_TRANSLATE_NOOP("wp::Training", "Rough"), QT_TRANSLATE_NOOP("wp::Training", "Line art"),
            QT_TRANSLATE_NOOP("wp::Training", "Flats"), QT_TRANSLATE_NOOP("wp::Training", "Shadow"),
            QT_TRANSLATE_NOOP("wp::Training", "Highlight"), QT_TRANSLATE_NOOP("wp::Training", "Effects"),
            QT_TRANSLATE_NOOP("wp::Training", "Timing") };
        return QCoreApplication::translate("wp::Training", names[std::clamp(n, 0, 7)]);
    }
    QStringList phaseNames()
    {
        QStringList out;
        for (int i = 0; i < 8; ++i)
            out << phaseName(i);
        return out;
    }

    class Training : public QObject {
    public:
        explicit Training(AppContext ctx)
            : QObject(ctx.window)
            , c(ctx)
        {
            setObjectName("wpTraining");
            // Another project ends the recording of this one, complete and with
            // its last picture. Who forgot to stop is still recorded there.
            connect(c.doc, &Document::projectAboutToBeReplaced, this, [this] {
                goOn = journal() && !paused();
                stop();
            });
            connect(c.doc, &Document::projectReplaced, this, [this] {
                QTimer::singleShot(0, this, [this, again = std::exchange(goOn, false)] {
                    if (again)
                        begin();
                    else
                        autoStart();
                });
            });
            connect(qApp, &QCoreApplication::aboutToQuit, this, [this] { finish(); });
            health.setInterval(500);
            connect(&health, &QTimer::timeout, this, [this] { tick(); });
            ensureButton();
        }
        ~Training() override
        {
            recording.reset();
            closing.clear();
        }
        Journal *journal() const { return recording ? recording->journal() : nullptr; }
        bool paused() const { return journal() && journal()->paused(); }
        // One click: start, or stop what is running.
        void toggleRecording()
        {
            if (journal())
                stop();
            else if (consented())
                begin();
            else
                open();
        }
        void autoStart()
        {
            if (!journal() && consented() && Preferences::instance()->value(kEveryProject, false).toBool())
                begin();
        }

        bool begin()
        {
            if (journal())
                return true;
            std::erase_if(closing, [](const auto &r) { return r->finished(); });
            const QString folder = root();
            if (folder.isEmpty() || QFileInfo(folder).isSymLink() || !QDir().mkpath(folder)) {
                warn(tr("The folder for recordings cannot be used: %1").arg(QDir::toNativeSeparators(folder)));
                return false;
            }
            const auto path = folder + "/" + QUuid::createUuid().toString(QUuid::Id128) + ".db";
            recording = std::make_unique<Recording>(c, path, [this] {
                static const QStringList phases = { "construction", "rough", "line", "flats",
                    "shadow", "highlight", "effects", "timing" };
                return phases.value(phase);
            });
            if (!journal() || !journal()->good()) {
                recording.reset();
                removeRecording(path);
                warnWrite();
                return false;
            }
            const QString file = c.doc->filePath();
            setRecordingName(path, file.isEmpty() ? c.doc->scene().name : QFileInfo(file).completeBaseName());
            recordingPath = path;
            seconds = 0;
            clock.start();
            health.start();
            update();
            say(tr("Recording started"));
            return true;
        }

        // Ends the recording. What is still waiting is written in the background,
        // and then it is compared with what was drawn: nobody should find out
        // later that a part is missing.
        void stop()
        {
            health.stop();
            if (!recording)
                return;
            Journal *j = journal();
            if (j && !j->paused())
                j->checkpoint("end");
            const int drawn = j ? j->count() : 0;
            say(tr("Saving the recording..."));
            recording->close([self = QPointer(this), drawn](int saved) {
                QMetaObject::invokeMethod(
                    qApp,
                    [self, drawn, saved] {
                        if (!self)
                            return;
                        if (saved < drawn)
                            self->warnWrite(saved, drawn);
                        else
                            self->say(self->journal()
                                    ? tr("Recording saved: %1 steps. This project is recorded too.")
                                          .arg(QLocale().toString(saved))
                                    : tr("Recording saved: %1 steps").arg(QLocale().toString(saved)));
                    },
                    Qt::QueuedConnection);
            });
            closing.push_back(std::move(recording));
            update();
        }
        // Before the program ends: waits for the last steps, and says so.
        void finish()
        {
            stop();
            QElapsedTimer waiting;
            waiting.start();
            std::unique_ptr<QLabel> notice;
            while (!saving().isEmpty()) {
                if (!notice && waiting.elapsed() > 400) {
                    notice = std::make_unique<QLabel>(tr("Saving the recording..."));
                    notice->setWindowTitle(QStringLiteral("WiderPro"));
                    notice->setMargin(kit::px(24));
                    notice->show();
                }
                QCoreApplication::processEvents();
                QThread::msleep(10);
            }
            QCoreApplication::processEvents(); // A warning, if there is one
        }
        // The recordings that are stopped but not completely written.
        QStringList saving() const
        {
            QStringList out;
            for (const auto &r : closing)
                if (!r->finished())
                    out << r->path();
            return out;
        }
        void togglePause()
        {
            auto *j = journal();
            if (!j)
                return;
            if (!j->paused())
                seconds += clock.elapsed();
            else
                clock.restart();
            j->pause(!j->paused());
            update();
        }
        void note()
        {
            if (!journal() || journal()->paused())
                return;
            bool ok;
            auto text = QInputDialog::getText(
                c.window, tr("Add a Note"), tr("What are you drawing?"), QLineEdit::Normal, { }, &ok);
            if (ok && journal() && !text.isEmpty())
                journal()->note("note " + text.left(512));
        }
        // The list of recordings: one window, which does not hold up drawing.
        void browse()
        {
            if (!recordings) {
                recordings = new RecordingsWindow(
                    [this] { return recording ? QStringList(recordingPath) : QStringList(); }, c.window);
                recordings->setSaving([this] { return saving(); });
            }
            recordings->show();
            recordings->raise();
            recordings->activateWindow();
        }

        // Consent, and the settings of recording.
        void open()
        {
            QDialog dlg(c.window);
            dlg.setWindowTitle(tr("Recording"));
            dlg.setProperty("wpPersonOnly", true); // Nobody can agree for them
            QVBoxLayout layout(&dlg);
            const bool agreed = consented();
            QLabel info(tr("WiderPro can record how you draw: pen strokes with pressure, the tools "
                           "and commands you use, settings, and pictures of the project. It stays on "
                           "this computer, not encrypted, until you export or delete it. Nothing is "
                           "uploaded and no model is trained."));
            info.setWordWrap(true);
            info.setMinimumWidth(kit::px(400));
            layout.addWidget(&info);
            auto *adult = agreed ? nullptr
                                 : new QCheckBox(tr("I am 18 or older and agree to local recording."), &dlg);
            if (adult)
                layout.addWidget(adult);
            QLabel since;
            since.setProperty("dim", true);
            if (agreed) {
                since.setText(tr("You agreed on %1.")
                        .arg(QLocale().toString(QDateTime::fromString(
                                 Preferences::instance()->value(kConsent).toString(), Qt::ISODate).date(),
                            QLocale::ShortFormat)));
                layout.addWidget(&since);
            }
            QPushButton start(journal() ? tr("Stop recording") : tr("Turn on recording"), &dlg);
            start.setEnabled(agreed);
            start.setDefault(true);
            if (adult)
                connect(adult, &QCheckBox::toggled, &start, &QPushButton::setEnabled);
            connect(&start, &QPushButton::clicked, &dlg, [&] {
                if (journal()) {
                    stop();
                } else {
                    if (!consented()) {
                        if (!adult || !adult->isChecked())
                            return;
                        Preferences::instance()->setValue(
                            kConsent, QDateTime::currentDateTime().toString(Qt::ISODate));
                    }
                    if (!begin())
                        return;
                }
                dlg.accept();
            });
            kit::Choice phases(tr("Phase"), &dlg);
            phases.addItems(phaseNames());
            phases.setCurrentIndex(phase);
            connect(&phases, &QComboBox::currentIndexChanged, &dlg, [this](int n) { phase = n; });
            layout.addWidget(&phases);
            kit::Toggle every(tr("Record every project"), &dlg);
            QPushButton withdraw(tr("Withdraw my agreement"), &dlg);
            if (agreed) {
                every.setChecked(Preferences::instance()->value(kEveryProject, false).toBool());
                connect(&every, &QCheckBox::toggled, &dlg, [](bool on) {
                    Preferences::instance()->setValue(kEveryProject, on);
                });
                connect(&withdraw, &QPushButton::clicked, &dlg, [&] {
                    stop();
                    Preferences::instance()->setValue(kConsent, QString());
                    Preferences::instance()->setValue(kEveryProject, false);
                    say(tr("Agreement withdrawn. Your recordings are still on this computer."));
                    dlg.accept();
                });
                layout.addWidget(&every);
            } else {
                every.hide();
                withdraw.hide();
            }
            QPushButton view(tr("Recordings…"), &dlg), close(tr("Close"), &dlg);
            layout.addWidget(&start);
            layout.addWidget(&view);
            layout.addWidget(&withdraw);
            layout.addWidget(&close);
            for (auto *b : { &view, &withdraw, &close })
                b->setAutoDefault(false);
            connect(&close, &QPushButton::clicked, &dlg, &QDialog::reject);
            connect(&view, &QPushButton::clicked, &dlg, [&] {
                dlg.accept();
                browse();
            });
            dlg.exec();
        }

    private:
        void ensureButton()
        {
            if (button || !c.window)
                return;
            button = new RecordButton(c.window);
            showIndicator(c.window, button);
            connect(button, &QAbstractButton::clicked, this, [this] { toggleRecording(); });
            QMenu *menu = button->menu();
            connect(menu, &QMenu::aboutToShow, this, [this, menu] {
                menu->clear();
                menu->addAction(journal() ? tr("Stop Recording") : tr("Start Recording"), this,
                    [this] { toggleRecording(); });
                menu->addAction(paused() ? tr("Resume") : tr("Pause"), this, [this] { togglePause(); })
                    ->setEnabled(journal() != nullptr);
                menu->addAction(tr("Add a Note…"), this, [this] { note(); })
                    ->setEnabled(journal() && !paused());
                auto *phases = menu->addMenu(tr("Phase"));
                for (int i = 0; i < 8; ++i) {
                    auto *a = phases->addAction(phaseName(i), this, [this, i] { phase = i; });
                    a->setCheckable(true);
                    a->setChecked(phase == i);
                }
                menu->addSeparator();
                menu->addAction(tr("Recordings…"), this, [this] { browse(); });
                auto *every = menu->addAction(tr("Record Every Project"), this, [this](bool on) {
                    Preferences::instance()->setValue(kEveryProject, on);
                    autoStart();
                });
                every->setCheckable(true);
                every->setEnabled(consented());
                every->setChecked(Preferences::instance()->value(kEveryProject, false).toBool());
                menu->addAction(tr("Recording Settings…"), this, [this] { open(); });
            });
        }
        void update()
        {
            if (!button)
                return;
            auto *j = journal();
            if (!j)
                button->setState(RecordButton::State::Idle, 0);
            else
                button->setState(j->paused() ? RecordButton::State::Paused : RecordButton::State::Recording,
                    (seconds + (j->paused() ? 0 : clock.elapsed())) / 1000);
        }
        void tick()
        {
            if (auto *j = journal(); j && !j->good())
                stop(); // Warns, as steps are missing
            else
                update();
        }
        void say(const QString &text)
        {
            if (auto *window = qobject_cast<MainWindow *>(c.window))
                window->showStatus(text, 3000);
        }
        void warn(const QString &text)
        {
            QMessageBox::warning(c.window, tr("Recording"), text);
        }
        void warnWrite(int saved = 0, int drawn = 0)
        {
            const QStorageInfo disk(root());
            const QString what = saved > 0
                ? tr("The recording is not complete: %1 of %2 steps could be written.")
                      .arg(QLocale().toString(saved), QLocale().toString(drawn))
                : tr("The recording stopped because it could not be written.");
            warn(what
                + tr("\n\nFolder: %1\nFree space: %2 MB")
                      .arg(QDir::toNativeSeparators(root()))
                      .arg(disk.isValid() ? disk.bytesAvailable() / (1024 * 1024) : 0));
        }

        AppContext c;
        QTimer health;
        QElapsedTimer clock; // Since the last start or resume
        qint64 seconds = 0; // Recorded before that, in milliseconds
        std::atomic<int> phase { 0 }; // Also read by the recording thread
        QPointer<RecordButton> button;
        std::unique_ptr<Recording> recording;
        QString recordingPath;
        bool goOn = false; // While one project takes the place of another
        QPointer<RecordingsWindow> recordings;
        std::vector<std::unique_ptr<Recording>> closing; // Stopped, still writing
    };

    Training *training(AppContext c)
    {
        if (auto *existing = c.window->findChild<QObject *>("wpTraining"))
            return static_cast<Training *>(existing);
        return new Training(c);
    }

    // Puts the record button into a main window as soon as it is shown, and
    // starts recording there when the artist asked for every project.
    class Watcher : public QObject {
    public:
        using QObject::QObject;
        bool eventFilter(QObject *watched, QEvent *event) override
        {
            if (event->type() == QEvent::Show && watched->isWidgetType()
                && static_cast<QWidget *>(watched)->isWindow()) {
                if (auto *window = qobject_cast<MainWindow *>(watched);
                    window && !window->findChild<QObject *>("wpTraining"))
                    QTimer::singleShot(0, window,
                        [window] { training(window->context())->autoStart(); });
            }
            return false;
        }
    };
    void watchWindows()
    {
        qApp->installEventFilter(new Watcher(qApp));
    }
}
Q_COREAPP_STARTUP_FUNCTION(watchWindows)
WP_REGISTER_COMMAND({ "training.record", QT_TRANSLATE_NOOP("wp::Commands", "Record"), "Window", 860,
    "Ctrl+F9", [](const AppContext &c) { training(c)->toggleRecording(); }, { },
    [](const AppContext &c) { return training(c)->journal() != nullptr; }, "actions/record" })
WP_REGISTER_COMMAND({ "training.recordings", QT_TRANSLATE_NOOP("wp::Commands", "Recordings..."),
    "Window", 861, { }, [](const AppContext &c) { training(c)->browse(); } })
WP_REGISTER_COMMAND({ "training.manage", QT_TRANSLATE_NOOP("wp::Commands", "Recording Settings..."),
    "Window", 862, { }, [](const AppContext &c) { training(c)->open(); } })
WP_REGISTER_COMMAND(
    { "training.pause", QT_TRANSLATE_NOOP("wp::Commands", "Pause or Resume Recording"), "Window",
        863, "Ctrl+Alt+Pause", [](const AppContext &c) { training(c)->togglePause(); } })
WP_REGISTER_COMMAND({ "training.note", QT_TRANSLATE_NOOP("wp::Commands", "Add a Recording Note..."),
    "Window", 864, "Ctrl+Alt+N", [](const AppContext &c) { training(c)->note(); } })
}
