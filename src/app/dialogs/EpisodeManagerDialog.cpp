#include "app/dialogs/EpisodeManagerDialog.h"

#include "app/MainWindow.h"
#include "app/Preferences.h"
#include "app/CommandRegistry.h"

#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressDialog>
#include <QStandardItemModel>
#include <QPushButton>
#include <QTableWidget>
#include <QThreadPool>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <QPointer>

#include <algorithm>

namespace wp {

namespace {

enum Col { ColThumb, ColCut, ColFile, ColStatus, ColFrames, ColDuration, ColNotes, ColCount };

const QSize kThumb(96, 54);

} // namespace

EpisodeManagerDialog::EpisodeManagerDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Episode Manager"));
    resize(980, 560);
    auto *root = new QVBoxLayout(this);

    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("Episode:")));
    m_title = new QLineEdit;
    m_title->setPlaceholderText(tr("Episode title"));
    top->addWidget(m_title, 1);
    auto *newBtn = new QPushButton(tr("New"));
    auto *openBtn = new QPushButton(tr("Open..."));
    auto *saveBtn = new QPushButton(tr("Save"));
    auto *saveAsBtn = new QPushButton(tr("Save As..."));
    for (QPushButton *b : { newBtn, openBtn, saveBtn, saveAsBtn })
        top->addWidget(b);
    root->addLayout(top);

    m_table = new QTableWidget(0, ColCount);
    m_table->setHorizontalHeaderLabels({ QString(), tr("Cut"), tr("File"), tr("Status"),
        tr("Frames"), tr("Duration"), tr("Notes") });
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setIconSize(kThumb);
    m_table->verticalHeader()->setDefaultSectionSize(kThumb.height() + 6);
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setSectionResizeMode(ColFile, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(ColNotes, QHeaderView::Stretch);
    m_table->setColumnWidth(ColThumb, kThumb.width() + 8);
    m_table->setColumnWidth(ColCut, 70);
    m_table->setColumnWidth(ColStatus, 100);
    m_table->setColumnWidth(ColFrames, 70);
    m_table->setColumnWidth(ColDuration, 90);
    root->addWidget(m_table, 1);

    auto *row = new QHBoxLayout;
    auto *add = new QPushButton(tr("Add Cuts..."));
    auto *remove = new QPushButton(tr("Remove"));
    auto *up = new QPushButton(tr("Move Up"));
    auto *down = new QPushButton(tr("Move Down"));
    auto *open = new QPushButton(tr("Open Cut"));
    auto *summary = new QPushButton(tr("Summary Sheet..."));
    m_renderBtn = new QPushButton(tr("Render Episode..."));
    for (QPushButton *b : { add, remove, up, down, open })
        row->addWidget(b);
    row->addStretch();
    row->addWidget(summary);
    row->addWidget(m_renderBtn);
    root->addLayout(row);
    auto *close = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(close, &QDialogButtonBox::rejected, this, &QDialog::accept);
    root->addWidget(close);

    connect(newBtn, &QPushButton::clicked, this, [this]() {
        if (maybeSave())
            setEpisode({}, {});
    });
    connect(openBtn, &QPushButton::clicked, this, [this]() {
        if (!maybeSave())
            return;
        const QString p = QFileDialog::getOpenFileName(this, tr("Open Episode"),
            Preferences::instance()->lastDirectory(), tr("Episodes (*.wpep)"));
        QString err;
        if (!p.isEmpty() && !openEpisode(p, &err))
            QMessageBox::warning(this, tr("Open Episode"), err);
    });
    auto saveAs = [this]() {
        const QString p = QFileDialog::getSaveFileName(this, tr("Save Episode"),
            m_path.isEmpty() ? Preferences::instance()->lastDirectory() : m_path,
            tr("Episodes (*.wpep)"));
        if (p.isEmpty())
            return;
        QString err;
        if (!saveEpisodeTo(p.endsWith(QLatin1String(".wpep")) ? p : p + QStringLiteral(".wpep"), &err))
            QMessageBox::warning(this, tr("Save Episode"), err);
    };
    connect(saveAsBtn, &QPushButton::clicked, this, saveAs);
    connect(saveBtn, &QPushButton::clicked, this, [this, saveAs]() {
        QString err;
        if (m_path.isEmpty())
            saveAs();
        else if (!saveEpisodeTo(m_path, &err))
            QMessageBox::warning(this, tr("Save Episode"), err);
    });
    connect(add, &QPushButton::clicked, this, &EpisodeManagerDialog::onAddCuts);
    connect(remove, &QPushButton::clicked, this, [this]() { removeCut(currentRow()); });
    connect(up, &QPushButton::clicked, this, [this]() {
        const int r = currentRow();
        if (moveCut(r, -1))
            m_table->selectRow(r - 1);
    });
    connect(down, &QPushButton::clicked, this, [this]() {
        const int r = currentRow();
        if (moveCut(r, 1))
            m_table->selectRow(r + 1);
    });
    connect(open, &QPushButton::clicked, this, &EpisodeManagerDialog::onOpenCut);
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int r, int c) {
        if (c == ColThumb || c == ColFile || c == ColFrames || c == ColDuration)
            onOpenCut();
    });
    connect(summary, &QPushButton::clicked, this, &EpisodeManagerDialog::onSummary);
    connect(m_renderBtn, &QPushButton::clicked, this, &EpisodeManagerDialog::onRender);
    connect(m_title, &QLineEdit::textEdited, this, [this](const QString &t) {
        m_episode.title = t;
        markModified();
    });
    connect(m_table, &QTableWidget::cellChanged, this, [this](int r, int c) {
        if (m_loading || r < 0 || r >= m_episode.cuts.size())
            return;
        const QString text = m_table->item(r, c) ? m_table->item(r, c)->text() : QString();
        io::EpisodeCut &cut = m_episode.cuts[r];
        if (c == ColCut)
            cut.cutNumber = text;
        else if (c == ColStatus)
            cut.status = text;
        else if (c == ColNotes)
            cut.notes = text;
        else
            return;
        markModified();
    });
    updateTitleBar();
}

EpisodeManagerDialog::~EpisodeManagerDialog()
{
    // Workers post to this object and read m_cancel: join every one of them
    // (a cancelled render stops within a frame) before any member goes away.
    m_cancel = true;
    for (QFuture<void> &f : m_workers)
        f.waitForFinished();
}

QString EpisodeManagerDialog::episodeDir() const
{
    return m_path.isEmpty() ? QString() : QFileInfo(m_path).absolutePath();
}

int EpisodeManagerDialog::currentRow() const
{
    return m_table->currentRow();
}

void EpisodeManagerDialog::updateTitleBar()
{
    const QString name = m_path.isEmpty() ? tr("Untitled") : QFileInfo(m_path).fileName();
    setWindowTitle(tr("Episode Manager - %1%2").arg(name, m_modified ? QStringLiteral(" *") : QString()));
}

void EpisodeManagerDialog::markModified()
{
    m_modified = true;
    updateTitleBar();
}

bool EpisodeManagerDialog::maybeSave()
{
    if (!m_modified || m_episode.cuts.isEmpty())
        return true;
    const auto a = QMessageBox::question(this, tr("Episode Manager"),
        tr("Save the changes to this episode?"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (a == QMessageBox::Cancel)
        return false;
    if (a == QMessageBox::Save) {
        QString p = m_path;
        if (p.isEmpty())
            p = QFileDialog::getSaveFileName(this, tr("Save Episode"),
                Preferences::instance()->lastDirectory(), tr("Episodes (*.wpep)"));
        if (p.isEmpty())
            return false;
        QString err;
        if (!saveEpisodeTo(p, &err)) {
            QMessageBox::warning(this, tr("Save Episode"), err);
            return false;
        }
    }
    return true;
}

void EpisodeManagerDialog::setEpisode(const io::Episode &ep, const QString &path)
{
    m_episode = ep;
    m_path = path;
    m_modified = false;
    m_title->setText(ep.title);
    m_infos = QVector<io::EpisodeCutInfo>(ep.cuts.size());
    rebuildTable();
    refreshInfo();
    updateTitleBar();
}

bool EpisodeManagerDialog::openEpisode(const QString &path, QString *error)
{
    io::Episode ep;
    if (!io::loadEpisode(path, &ep, error))
        return false;
    setEpisode(ep, QFileInfo(path).absoluteFilePath());
    Preferences::instance()->setLastDirectory(QFileInfo(path).absolutePath());
    return true;
}

bool EpisodeManagerDialog::saveEpisodeTo(const QString &path, QString *error)
{
    m_episode.title = m_title->text();
    if (!io::saveEpisode(m_episode, path, error))
        return false;
    const bool pathChanged = QFileInfo(path).absoluteFilePath() != m_path;
    m_path = QFileInfo(path).absoluteFilePath();
    m_modified = false;
    updateTitleBar();
    if (pathChanged)
        refreshInfo(); // Relative cut files resolve against the new folder
    return true;
}

void EpisodeManagerDialog::setTitle(const QString &title)
{
    m_title->setText(title);
    m_episode.title = title;
    markModified();
}

int EpisodeManagerDialog::addCut(const QString &file)
{
    if (file.isEmpty() || m_episode.cuts.size() >= io::kMaxEpisodeCuts)
        return -1;
    io::EpisodeCut cut;
    cut.file = QFileInfo(file).absoluteFilePath();
    cut.cutNumber = m_episode.nextCutNumber();
    m_episode.cuts.push_back(cut);
    m_infos.push_back({});
    markModified();
    rebuildTable();
    refreshInfo(int(m_episode.cuts.size()) - 1);
    return int(m_episode.cuts.size()) - 1;
}

bool EpisodeManagerDialog::removeCut(int index)
{
    if (index < 0 || index >= m_episode.cuts.size())
        return false;
    m_episode.cuts.removeAt(index);
    m_infos.removeAt(index);
    markModified();
    rebuildTable(); // The remaining cuts' info is unchanged: no re-inspection
    return true;
}

bool EpisodeManagerDialog::moveCut(int index, int delta)
{
    const int to = index + delta;
    if (index < 0 || index >= m_episode.cuts.size() || to < 0 || to >= m_episode.cuts.size()
        || delta == 0)
        return false;
    m_episode.cuts.move(index, to);
    m_infos.move(index, to);
    markModified();
    rebuildTable();
    return true;
}

void EpisodeManagerDialog::setCutField(
    int index, const QString &cutNumber, const QString &status, const QString &notes)
{
    if (index < 0 || index >= m_episode.cuts.size())
        return;
    m_episode.cuts[index].cutNumber = cutNumber;
    m_episode.cuts[index].status = status;
    m_episode.cuts[index].notes = notes;
    markModified();
    rebuildTable();
}

void EpisodeManagerDialog::rebuildTable()
{
    m_loading = true;
    const int keep = m_table->currentRow();
    m_table->setRowCount(0);
    m_table->setRowCount(int(m_episode.cuts.size()));
    for (int r = 0; r < m_episode.cuts.size(); ++r) {
        const io::EpisodeCut &c = m_episode.cuts[r];
        const io::EpisodeCutInfo info = m_infos.value(r);
        auto item = [](const QString &t, bool editable) {
            auto *it = new QTableWidgetItem(t);
            if (!editable)
                it->setFlags(it->flags() & ~Qt::ItemIsEditable);
            return it;
        };
        auto *thumb = item(QString(), false);
        if (!info.thumbnail.isNull())
            thumb->setIcon(QIcon(QPixmap::fromImage(info.thumbnail)));
        m_table->setItem(r, ColThumb, thumb);
        m_table->setItem(r, ColCut, item(c.cutNumber, true));
        auto *file = item(QFileInfo(c.file).fileName(), false);
        file->setToolTip(io::resolveCutPath(episodeDir(), c.file));
        if (!info.ok && !info.error.isEmpty())
            file->setToolTip(info.error);
        m_table->setItem(r, ColFile, file);
        m_table->setItem(r, ColStatus, item(c.status, true));
        m_table->setItem(r, ColFrames, item(info.ok ? QString::number(info.frames) : QStringLiteral("-"), false));
        m_table->setItem(r, ColDuration,
            item(info.ok ? io::formatDuration(info.frames, info.fps) : QStringLiteral("-"), false));
        m_table->setItem(r, ColNotes, item(c.notes, true));
    }
    if (keep >= 0 && keep < m_table->rowCount())
        m_table->selectRow(keep);
    m_loading = false;
}

void EpisodeManagerDialog::refreshInfo(int index)
{
    const int from = index < 0 ? 0 : index;
    const int to = index < 0 ? int(m_episode.cuts.size()) - 1 : index;
    for (int i = from; i <= to && i < m_episode.cuts.size(); ++i) {
        const QString file = io::resolveCutPath(episodeDir(), m_episode.cuts[i].file);
        const QString key = m_episode.cuts[i].file;
        ++m_pending;
        QPointer<EpisodeManagerDialog> self(this);
        m_workers.push_back(QtConcurrent::run([self, file, key]() {
            const io::EpisodeCutInfo info = io::inspectCut(file, kThumb);
            if (!self)
                return;
            QMetaObject::invokeMethod(
                self.data(),
                [self, info, key]() {
                    if (!self)
                        return;
                    --self->m_pending;
                    // The list may have changed since: match by file, not by row.
                    bool changed = false;
                    for (int r = 0; r < self->m_episode.cuts.size(); ++r) {
                        if (self->m_episode.cuts[r].file == key) {
                            self->m_infos[r] = info;
                            changed = true;
                        }
                    }
                    if (changed && self->m_pending == 0)
                        self->rebuildTable();
                },
                Qt::QueuedConnection);
        }));
    }
}

bool EpisodeManagerDialog::waitForInfo(int timeoutMs)
{
    QElapsedTimer t;
    t.start();
    while (m_pending > 0 && t.elapsed() < timeoutMs)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return m_pending == 0;
}

QString EpisodeManagerDialog::summaryText() const
{
    return io::summaryText(m_episode, m_infos);
}

QString EpisodeManagerDialog::summaryCsv() const
{
    return io::summaryCsv(m_episode, m_infos);
}

void EpisodeManagerDialog::onAddCuts()
{
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Add Cuts"),
        Preferences::instance()->lastDirectory(), tr("WiderPro projects (*.wpro)"));
    for (const QString &f : files)
        addCut(f);
    if (!files.isEmpty())
        Preferences::instance()->setLastDirectory(QFileInfo(files.first()).absolutePath());
}

void EpisodeManagerDialog::onOpenCut()
{
    const int r = currentRow();
    if (r < 0 || r >= m_episode.cuts.size())
        return;
    emit openCutRequested(io::resolveCutPath(episodeDir(), m_episode.cuts[r].file));
}

void EpisodeManagerDialog::onSummary()
{
    waitForInfo();
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Episode Summary"));
    dlg.resize(640, 420);
    auto *v = new QVBoxLayout(&dlg);
    auto *text = new QPlainTextEdit(summaryText());
    text->setReadOnly(true);
    text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    v->addWidget(text);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    auto *csv = buttons->addButton(tr("Save CSV..."), QDialogButtonBox::ActionRole);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::accept);
    connect(csv, &QPushButton::clicked, &dlg, [this, &dlg]() {
        const QString p = QFileDialog::getSaveFileName(&dlg, tr("Save Summary"),
            Preferences::instance()->lastDirectory(), tr("CSV (*.csv)"));
        if (p.isEmpty())
            return;
        QFile f(p);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)
            || f.write(summaryCsv().toUtf8()) < 0)
            QMessageBox::warning(&dlg, tr("Save Summary"), tr("Could not write the file."));
    });
    v->addWidget(buttons);
    dlg.exec();
}

bool EpisodeManagerDialog::startRender(const io::EpisodeRenderSettings &settings, QString *error)
{
    if (m_rendering) {
        if (error)
            *error = tr("A render is already running.");
        return false;
    }
    if (m_episode.cuts.isEmpty()) {
        if (error)
            *error = tr("The episode has no cuts.");
        return false;
    }
    m_rendering = true;
    m_cancel = false;
    m_lastRender = {};
    const io::Episode ep = m_episode; // Snapshot: the worker never reads the dialog's state
    const QString dir = episodeDir();
    io::EpisodeRenderSettings withInfo = settings;
    if (m_infos.size() == m_episode.cuts.size() && m_pending == 0) {
        withInfo.known = m_infos;
        for (io::EpisodeCutInfo &i : withInfo.known)
            i.thumbnail = QImage();
    }
    QPointer<EpisodeManagerDialog> self(this);
    std::atomic<bool> *cancel = &m_cancel;
    m_workers.push_back(QtConcurrent::run([self, ep, dir, withInfo, cancel]() {
        const io::EpisodeRenderResult r = io::renderEpisode(ep, dir, withInfo,
            [self, cancel](int done, int total) {
                if (self)
                    QMetaObject::invokeMethod(self.data(),
                        [self, done, total]() {
                            if (self)
                                emit self->renderProgress(done, total);
                        },
                        Qt::QueuedConnection);
                return !cancel->load();
            });
        if (!self)
            return;
        QMetaObject::invokeMethod(
            self.data(),
            [self, r]() {
                if (!self)
                    return;
                self->m_lastRender = r;
                self->m_rendering = false;
                emit self->renderFinished(r.ok);
            },
            Qt::QueuedConnection);
    }));
    return true;
}

bool EpisodeManagerDialog::waitForRender(int timeoutMs)
{
    QElapsedTimer t;
    t.start();
    while (m_rendering && t.elapsed() < timeoutMs)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return !m_rendering;
}

void EpisodeManagerDialog::onRender()
{
    if (m_episode.cuts.isEmpty())
        return;
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Render Episode"));
    auto *form = new QFormLayout(&dlg);
    auto *mode = new QComboBox;
    mode->addItem(tr("One video, all cuts in order"));
    mode->addItem(tr("One file or sequence per cut"));
    auto *format = new QComboBox;
    const io::ExportFormat formats[] = { io::ExportFormat::VideoMp4, io::ExportFormat::VideoMov,
        io::ExportFormat::VideoWebm, io::ExportFormat::PngSequence, io::ExportFormat::Gif };
    for (io::ExportFormat f : formats)
        format->addItem(io::exportFormatName(f), int(f));
    auto *scale = new QDoubleSpinBox;
    scale->setRange(0.1, 4.0);
    scale->setSingleStep(0.25);
    scale->setValue(1.0);
    auto *out = new QLineEdit;
    auto *browse = new QPushButton(tr("Browse..."));
    auto *outRow = new QHBoxLayout;
    outRow->addWidget(out, 1);
    outRow->addWidget(browse);
    form->addRow(tr("Render"), mode);
    form->addRow(tr("Format"), format);
    form->addRow(tr("Scale"), scale);
    form->addRow(tr("Output"), outRow);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    connect(mode, &QComboBox::currentIndexChanged, &dlg, [format](int m) {
        // One video needs a video format.
        for (int i = 0; i < format->count(); ++i) {
            auto *model = qobject_cast<QStandardItemModel *>(format->model());
            if (!model)
                break;
            const bool video = io::exportFormatIsVideo(io::ExportFormat(format->itemData(i).toInt()));
            model->item(i)->setEnabled(m == 1 || video);
        }
        if (m == 0 && !io::exportFormatIsVideo(io::ExportFormat(format->currentData().toInt())))
            format->setCurrentIndex(0);
    });
    connect(browse, &QPushButton::clicked, &dlg, [&]() {
        if (mode->currentIndex() == 0) {
            const io::ExportFormat f = io::ExportFormat(format->currentData().toInt());
            const QString p = QFileDialog::getSaveFileName(&dlg, tr("Render Episode"), out->text(),
                QStringLiteral("*.%1").arg(io::exportFormatExtension(f)));
            if (!p.isEmpty())
                out->setText(p);
        } else {
            const QString p = QFileDialog::getExistingDirectory(&dlg, tr("Render Episode"), out->text());
            if (!p.isEmpty())
                out->setText(p);
        }
    });
    if (dlg.exec() != QDialog::Accepted || out->text().isEmpty())
        return;
    io::EpisodeRenderSettings s;
    s.mode = mode->currentIndex() == 0 ? io::EpisodeRenderSettings::Mode::OneVideo
                                       : io::EpisodeRenderSettings::Mode::PerCut;
    s.format = io::ExportFormat(format->currentData().toInt());
    s.scale = scale->value();
    s.output = out->text();

    auto *progress = new QProgressDialog(tr("Rendering episode..."), tr("Cancel"), 0, 0, this);
    progress->setWindowModality(Qt::WindowModal);
    progress->setAttribute(Qt::WA_DeleteOnClose);
    progress->setMinimumDuration(0);
    connect(progress, &QProgressDialog::canceled, this, [this]() { cancelRender(); });
    connect(this, &EpisodeManagerDialog::renderProgress, progress, [progress](int d, int t) {
        progress->setMaximum(t);
        progress->setValue(d);
    });
    connect(this, &EpisodeManagerDialog::renderFinished, progress, [this, progress](bool ok) {
        progress->close();
        if (ok)
            QMessageBox::information(this, tr("Render Episode"),
                tr("Rendered %1 cuts (%2 frames).")
                    .arg(m_lastRender.cutsDone)
                    .arg(m_lastRender.framesWritten));
        else if (!m_lastRender.cancelled)
            QMessageBox::warning(this, tr("Render Episode"), m_lastRender.error);
    });
    QString err;
    if (!startRender(s, &err)) {
        progress->close();
        QMessageBox::warning(this, tr("Render Episode"), err);
    }
}

// ---- Command -------------------------------------------------------------------

WP_REGISTER_COMMAND({ "file.episodeManager", QT_TRANSLATE_NOOP("wp::Commands", "Episode Manager..."),
    "File", 125, {},
    [](const AppContext &ctx) {
        auto *dlg = new EpisodeManagerDialog(ctx.window);
        dlg->setAttribute(Qt::WA_DeleteOnClose);
        const QString last = Preferences::instance()->value(QStringLiteral("episode/last")).toString();
        if (!last.isEmpty() && QFileInfo::exists(last))
            dlg->openEpisode(last);
        QObject::connect(dlg, &EpisodeManagerDialog::openCutRequested, dlg, [ctx](const QString &path) {
            if (auto *mw = qobject_cast<MainWindow *>(ctx.window); mw && mw->maybeSave())
                mw->openFile(path);
        });
        QObject::connect(dlg, &QDialog::finished, dlg, [dlg]() {
            if (!dlg->episodePath().isEmpty())
                Preferences::instance()->setValue(
                    QStringLiteral("episode/last"), dlg->episodePath());
        });
        dlg->show();
    } })

} // namespace wp
