#include "agent/Dataset.h"
#include "app/CommandRegistry.h"
#include "core/Document.h"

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
#include <QUuid>
#include <QVBoxLayout>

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
            if (!out.isEmpty() && !exportReplay(db, out, timing.currentIndex()))
                fail(&dlg);
        });
        QObject::connect(&dataset, &QPushButton::clicked, &dlg, [&] {
            timer.stop();
            if (QMessageBox::question(&dlg, QObject::tr("Export training data?"),
                    QObject::tr("This creates a separate local copy of the project, input, notes "
                                "and pictures. Only export work you have rights to use. Review "
                                "text and images for personal information before sharing. Deleting "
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
            if (!out.isEmpty()
                && !exportDataset(
                    db, out + "/lesson-" + QFileInfo(path).baseName(), lesson, rating))
                fail(&dlg);
        });
        show(1);
        dlg.exec();
    }

    class Training : public QObject {
    public:
        explicit Training(AppContext ctx)
            : QObject(ctx.window)
            , c(ctx)
        {
            setObjectName("wpTraining");
            connect(c.doc, &Document::documentReset, this, [this] { stop(false); });
            connect(&health, &QTimer::timeout, this, [this] {
                if (journal && (!journal->good() || !db->good())) {
                    stop(false);
                    fail(c.window);
                }
            });
        }
        void stop(bool finish)
        {
            health.stop();
            if (journal && finish && !journal->paused())
                journal->checkpoint("end");
            journal.reset();
            bool saved = !db || db->flush();
            db.reset();
            if (badge)
                badge->deleteLater();
            badge = nullptr;
            if (finish && !saved)
                fail(c.window);
        }
        void toggle()
        {
            if (!journal)
                return;
            journal->pause(!journal->paused());
            badge->setText(journal->paused() ? tr("Recording paused") : tr("Recording · Pause"));
        }
        void note()
        {
            if (!journal || journal->paused())
                return;
            bool ok;
            auto text = QInputDialog::getText(
                c.window, tr("Intent"), tr("What are you drawing?"), QLineEdit::Normal, { }, &ok);
            if (ok && journal && !text.isEmpty())
                journal->note("note " + text.left(512));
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
            start.setVisible(!journal);
            adult.setVisible(!journal);
            stopBtn.setVisible(bool(journal));
            pause.setVisible(bool(journal));
            view.setEnabled(!journal);
            remove.setEnabled(!journal);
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
                if (!adult.isChecked() || journal || root().isEmpty()
                    || QFileInfo(root()).isSymLink() || !QDir().mkpath(root())) {
                    fail(&dlg);
                    return;
                }
                auto path = root() + "/" + QUuid::createUuid().toString(QUuid::Id128) + ".db";
                db = std::make_unique<Store>(path, true);
                if (db->good())
                    journal = std::make_unique<Journal>(c, [this](const Step &s) {
                        static const QStringList phases = { "construction", "rough", "line",
                            "flats", "shadow", "highlight", "effects", "timing" };
                        return db->append(s, c.doc->scene(), phases.value(phase));
                    });
                if (!journal || !journal->good()) {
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
        int phase = 0;
        QPointer<QPushButton> badge;
        std::unique_ptr<Store> db;
        std::unique_ptr<Journal> journal;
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
