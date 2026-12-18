#include "Timelapse.h"
#include "app/CommandRegistry.h"

#include <QDialog>
#include <QFileDialog>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHideEvent>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QSpinBox>
#include <QtConcurrent>

#include <atomic>

namespace wp::io {
namespace {
    class TimelapseDialog final : public QDialog {
    public:
        TimelapseDialog(Timelapse *take, QWidget *owner)
            : QDialog(owner, Qt::Tool)
            , m_take(take)
        {
            setObjectName("timelapseDialog");
            setWindowTitle(tr("Timelapse"));
            auto *form = new QFormLayout(this);
            auto *note = new QLabel(
                tr("Captures the rendered artwork after edits, including any output slate. "
                   "Up to 960 px, 1,800 frames or 128 MiB of PNG data in memory. "
                   "Closing this window pauses capture. Export before opening another project or "
                   "quitting."));
            note->setWordWrap(true);
            form->addRow(note);
            m_status = new QLabel;
            m_status->setTextFormat(Qt::PlainText);
            m_status->setWordWrap(true);
            form->addRow(m_status);
            m_interval = new QSpinBox;
            m_interval->setRange(1, 60);
            m_interval->setValue(2);
            form->addRow(tr("Seconds between samples"), m_interval);
            m_fps = new QSpinBox;
            m_fps->setRange(1, 50);
            m_fps->setValue(12);
            form->addRow(tr("Playback (fps)"), m_fps);
            m_record = new QPushButton;
            m_record->setObjectName("toggleTimelapse");
            m_record->setAutoDefault(false);
            m_discard = new QPushButton(tr("Discard…"));
            m_discard->setAutoDefault(false);
            form->addRow(m_record, m_discard);
            m_save = new QPushButton(tr("Export animation…"));
            form->addRow(m_save);
            connect(m_record, &QPushButton::clicked, this, [this] {
                if (m_take->recording())
                    m_take->pause();
                else
                    m_take->start(m_interval->value() * 1000);
            });
            connect(m_discard, &QPushButton::clicked, this, [this] {
                m_take->pause();
                if (QMessageBox::question(this, tr("Discard timelapse"),
                        tr("Discard all captured frames? This cannot be undone."),
                        QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
                    == QMessageBox::Yes)
                    m_take->discard();
            });
            connect(m_save, &QPushButton::clicked, this, [this] { save(); });
            connect(take, &Timelapse::changed, this, [this] { refresh(); });
            connect(take, &QObject::destroyed, this, &QObject::deleteLater);
            refresh();
            resize(380, sizeHint().height());
        }

    protected:
        void hideEvent(QHideEvent *e) override
        {
            if (m_take)
                m_take->pause();
            QDialog::hideEvent(e);
        }

    private:
        void refresh()
        {
            auto &frames = m_take->frames();
            bool active = m_take->recording();
            m_interval->setEnabled(!active);
            m_record->setText(active ? tr("Pause")
                    : frames.count() ? tr("Resume")
                                     : tr("Start recording"));
            m_discard->setEnabled(active || frames.count());
            m_save->setEnabled(frames.count() > 0);
            QString state = active ? tr("Recording") : frames.count() ? tr("Paused") : tr("Off");
            m_status->setText(tr("%1 · %2 frames · %3 MiB")
                                  .arg(state)
                                  .arg(frames.count())
                                  .arg(frames.bytes() / 1048576., 0, 'f', 2)
                + (m_take->error().isEmpty() ? QString() : "\n" + m_take->error()));
        }
        void save()
        {
            m_take->pause();
            QFileDialog chooser(this, tr("Export timelapse"));
            const auto gif = tr("Animated GIF (*.gif)");
            chooser.setNameFilters({ tr("Animated PNG (*.apng)"), gif });
            chooser.setAcceptMode(QFileDialog::AcceptSave);
            chooser.setDefaultSuffix("apng");
            connect(&chooser, &QFileDialog::filterSelected, &chooser, [&](const QString &filter) {
                chooser.setDefaultSuffix(filter == gif ? "gif" : "apng");
            });
            if (chooser.exec() != QDialog::Accepted || chooser.selectedFiles().isEmpty())
                return;
            const auto path = chooser.selectedFiles().first();
            const auto ext = QFileInfo(path).suffix().toLower();
            if (ext != "gif" && ext != "apng") {
                QMessageBox::warning(this, windowTitle(), tr("Choose a .gif or .apng file."));
                return;
            }
            auto format
                = ext == "gif" ? TimelapseFrames::Format::Gif : TimelapseFrames::Format::Apng;
            const auto frames = m_take->frames();
            const auto fps = m_fps->value();
            std::atomic_bool cancel { false };
            QProgressDialog bar(tr("Exporting timelapse…"), tr("Cancel"), 0, frames.count(), this);
            bar.setWindowModality(Qt::WindowModal);
            bar.setAutoClose(false);
            bar.setAutoReset(false);
            QFutureWatcher<QString> watcher;
            QEventLoop loop;
            connect(&bar, &QProgressDialog::canceled, &loop, [&] { cancel.store(true); });
            connect(&watcher, &QFutureWatcherBase::finished, &loop, &QEventLoop::quit);
            bar.show();
            watcher.setFuture(QtConcurrent::run([&] {
                return frames.write(path, format, fps, [&](int done, int) {
                    QMetaObject::invokeMethod(
                        &bar, [&bar, done] { bar.setValue(done); }, Qt::QueuedConnection);
                    return !cancel.load();
                });
            }));
            if (!watcher.isFinished())
                loop.exec();
            watcher.waitForFinished();
            bar.reset();
            if (!cancel.load() && !watcher.result().isEmpty())
                QMessageBox::warning(this, windowTitle(), watcher.result());
        }
        QPointer<Timelapse> m_take;
        QLabel *m_status;
        QSpinBox *m_fps, *m_interval;
        QPushButton *m_record, *m_discard, *m_save;
    };
    void showTimelapse(const AppContext &c)
    {
        if (!c.doc || !c.window)
            return;
        auto *take = c.doc->findChild<Timelapse *>();
        if (!take)
            take = new Timelapse(*c.doc);
        auto *dialog = c.window->findChild<QDialog *>("timelapseDialog");
        if (!dialog)
            dialog = new TimelapseDialog(take, c.window);
        dialog->show();
        dialog->raise();
        dialog->activateWindow();
    }
}
WP_REGISTER_COMMAND({ "file.timelapse", QT_TRANSLATE_NOOP("wp::Commands", "Timelapse Recording…"),
    "File", 545, { }, showTimelapse })
}
