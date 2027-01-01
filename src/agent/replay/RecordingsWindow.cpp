#include "agent/replay/RecordingsWindow.h"

#include "agent/replay/ExportUi.h"
#include "agent/replay/ReplayWindow.h"
#include "app/Theme.h"
#include "widgets/kit/InlineEdit.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"

#include <QDir>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QShortcut>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace wp::agent {
namespace {
    enum Role { PathRole = Qt::UserRole, NameRole, NoteRole, PictureRole, DateRole };

    QRect nameRect(const QRect &row)
    {
        return { row.left() + kit::px(84), row.top() + kit::px(20), row.width() - kit::px(92), kit::px(22) };
    }

    // A recording: its picture, name, and what is known about it.
    class Row : public QStyledItemDelegate {
    public:
        using QStyledItemDelegate::QStyledItemDelegate;
        QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
        {
            return { kit::px(240), kit::px(84) };
        }
        void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override
        {
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            p->setRenderHint(QPainter::SmoothPixmapTransform);
            const bool chosen = option.state & QStyle::State_Selected;
            kit::drawRow(*p, QRectF(option.rect).adjusted(2, 1, -2, -1), chosen,
                option.state & QStyle::State_MouseOver);
            const QRect box(option.rect.left() + kit::px(8), option.rect.top() + kit::px(6), kit::px(68),
                option.rect.height() - kit::px(12));
            const auto picture = index.data(PictureRole).value<QImage>();
            if (picture.isNull()) {
                p->setPen(Qt::NoPen);
                p->setBrush(kit::track());
                p->drawRoundedRect(box, kit::px(4), kit::px(4));
            } else {
                const QSize size = picture.size().scaled(box.size(), Qt::KeepAspectRatio);
                const QRect at(box.center() - QPoint(size.width() / 2, size.height() / 2), size);
                p->fillRect(at, Qt::white);
                p->drawImage(at, picture);
            }
            const QRect name = nameRect(option.rect);
            QFont font = option.font;
            font.setBold(true);
            p->setFont(font);
            kit::drawLabel(*p, name, index.data(NameRole).toString(), kit::rowText(chosen));
            p->setFont(option.font);
            kit::drawLabel(*p, name.translated(0, kit::px(22)), index.data(NoteRole).toString(),
                chosen ? kit::rowText(true) : Theme::colors().textDim);
            p->restore();
        }
    };

    enum { Done = 0, BeingRecorded = 1, BeingSaved = 2 };

    QString timeText(qint64 ms)
    {
        const qint64 s = ms / 1000;
        if (s < 60)
            return RecordingsWindow::tr("%1 s").arg(s);
        if (s < 3600)
            return RecordingsWindow::tr("%1 min").arg((s + 30) / 60);
        return RecordingsWindow::tr("%1 h %2 min").arg(s / 3600).arg(s / 60 % 60);
    }
}

RecordingsWindow::RecordingsWindow(std::function<QStringList()> active, QWidget *parent)
    : QWidget(parent, Qt::Window)
    , m_active(std::move(active))
{
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName("wpRecordingsWindow");
    setWindowTitle(tr("Recordings"));
    resize(kit::px(520), kit::px(640));
    m_reader.setMaxThreadCount(1);

    auto *layout = new QVBoxLayout(this);
    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(tr("Search"));
    m_search->setClearButtonEnabled(true);
    layout->addWidget(m_search);
    m_list = new QListWidget(this);
    kit::makeFlat(m_list);
    m_list->setItemDelegate(new Row(m_list));
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_list->setMouseTracking(true);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_list->viewport()->installEventFilter(this);
    layout->addWidget(m_list, 1);
    m_empty = new QLabel(tr("No recordings yet. Press Record in the top bar to make one."), this);
    m_empty->setWordWrap(true);
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setProperty("dim", true);
    layout->addWidget(m_empty, 1);

    auto *buttons = new QHBoxLayout;
    const auto button = [&](const QString &text) {
        auto *b = new QPushButton(text, this);
        b->setAutoDefault(false);
        buttons->addWidget(b);
        return b;
    };
    m_open = button(tr("Open"));
    m_export = button(tr("Export…"));
    buttons->addStretch();
    m_delete = button(tr("Delete"));
    m_deleteAll = button(tr("Delete All…"));
    layout->addLayout(buttons);

    connect(m_search, &QLineEdit::textChanged, this, [this] { filter(); });
    connect(m_list, &QListWidget::itemSelectionChanged, this, [this] { filter(); });
    connect(m_list, &QListWidget::itemActivated, this,
        [this](QListWidgetItem *item) { open(item->data(PathRole).toString()); });
    connect(m_list, &QListWidget::customContextMenuRequested, this, &RecordingsWindow::menuAt);
    connect(m_open, &QPushButton::clicked, this, [this] { open(current()); });
    connect(m_export, &QPushButton::clicked, this, [this] {
        const QString path = current();
        auto *menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->addAction(tr("Export Video…"), this, [this, path] { exportRecordingVideo(this, path); });
        menu->addAction(tr("Export Dataset…"), this, [this, path] { exportRecordingDataset(this, path); });
        menu->popup(m_export->mapToGlobal(QPoint(0, 0)));
    });
    const auto deleteChosen = [this] {
        QStringList paths;
        for (auto *item : m_list->selectedItems())
            if (!item->isHidden())
                paths << item->data(PathRole).toString();
        askRemove(paths, tr("Permanently delete %n recording(s)? Exported files stay.", nullptr,
                             int(paths.size())));
    };
    connect(m_delete, &QPushButton::clicked, this, deleteChosen);
    connect(new QShortcut(QKeySequence::Delete, m_list), &QShortcut::activated, this, deleteChosen);
    connect(m_deleteAll, &QPushButton::clicked, this, [this] {
        askRemove(m_items.keys(), tr("Permanently delete all recordings? Exported files stay."));
    });
    connect(new QShortcut(Qt::Key_F2, m_list), &QShortcut::activated, this,
        [this] { editName(m_list->currentItem()); });

    m_watcher = new QFileSystemWatcher(this);
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { refresh(); });
    // The one being recorded grows without the folder changing.
    auto *timer = new QTimer(this);
    timer->setInterval(3000);
    connect(timer, &QTimer::timeout, this, [this] { refresh(); });
    timer->start();
    refresh();
}

RecordingsWindow::~RecordingsWindow()
{
    m_reader.clear();
    m_reader.waitForDone();
}

void RecordingsWindow::setSaving(std::function<QStringList()> saving)
{
    m_saving = std::move(saving);
    refresh();
}

void RecordingsWindow::refresh()
{
    const QString root = recordingsRoot();
    if (QDir(root).exists() && m_watcher->directories().isEmpty())
        m_watcher->addPath(root);
    QStringList found;
    const auto files = QDir(root).entryInfoList({ "*.db" }, QDir::Files | QDir::NoSymLinks, QDir::Time);
    const QStringList active = m_active ? m_active() : QStringList();
    const QStringList saving = m_saving ? m_saving() : QStringList();
    for (const auto &file : files) {
        const QString path = file.filePath();
        found << path;
        auto *item = m_items.value(path);
        // Read again only what is new or has changed. One that is being written
        // may grow without its files getting larger.
        const int state = active.contains(path) ? BeingRecorded : saving.contains(path) ? BeingSaved : Done;
        const qint64 stamp = file.size() + QFileInfo(path + "-wal").size();
        if (item && state == Done && item->data(Qt::UserRole + 20).toLongLong() == stamp
            && item->data(Qt::UserRole + 21).toInt() == state)
            continue;
        if (!item) {
            item = new QListWidgetItem;
            item->setData(PathRole, path);
            item->setData(DateRole, file.lastModified());
            item->setData(NameRole, tr("Reading…"));
            m_items.insert(path, item);
            // Newest first.
            int at = 0;
            while (at < m_list->count() && m_list->item(at)->data(DateRole).toDateTime() >= file.lastModified())
                ++at;
            m_list->insertItem(at, item);
        }
        item->setData(Qt::UserRole + 20, stamp);
        item->setData(Qt::UserRole + 21, state);
        m_reader.start([this, path] {
            const RecordingInfo info = recordingInfo(path);
            QMetaObject::invokeMethod(this, [this, info] { add(info); }, Qt::QueuedConnection);
        });
    }
    for (auto it = m_items.begin(); it != m_items.end();) {
        if (found.contains(it.key())) {
            ++it;
        } else {
            delete it.value();
            it = m_items.erase(it);
        }
    }
    filter();
}

void RecordingsWindow::add(const RecordingInfo &info)
{
    auto *item = m_items.value(info.path);
    if (!item)
        return;
    const int state = item->data(Qt::UserRole + 21).toInt();
    item->setData(NameRole, info.name.isEmpty() ? tr("Untitled") : info.name);
    item->setData(PictureRole, info.picture);
    QStringList note;
    note << QLocale().toString(info.made, QLocale::ShortFormat);
    if (state == BeingRecorded)
        note << tr("recording now");
    else if (state == BeingSaved)
        note << tr("being saved");
    else if (!info.steps)
        note << tr("cannot be read");
    if (info.steps) {
        note << timeText(info.drawingMs) << tr("%1 steps").arg(QLocale().toString(info.steps));
    }
    note << QLocale().formattedDataSize(info.bytes);
    item->setData(NoteRole, note.join(" · "));
    item->setToolTip(item->data(NameRole).toString() + "\n" + note.join('\n'));
    filter();
}

void RecordingsWindow::filter()
{
    const QString wanted = m_search->text().trimmed();
    for (int i = 0; i < m_list->count(); ++i) {
        auto *item = m_list->item(i);
        item->setHidden(!wanted.isEmpty()
            && !(item->data(NameRole).toString() + " " + item->data(NoteRole).toString())
                    .contains(wanted, Qt::CaseInsensitive));
    }
    const bool any = m_list->count() > 0;
    m_list->setVisible(any);
    m_empty->setVisible(!any);
    const auto chosen = m_list->selectedItems();
    const bool one = !current().isEmpty();
    m_open->setEnabled(one);
    m_export->setEnabled(one);
    m_delete->setEnabled(!chosen.isEmpty());
    m_deleteAll->setEnabled(any);
}

QString RecordingsWindow::current() const
{
    const auto chosen = m_list->selectedItems();
    return chosen.size() == 1 && !chosen.first()->isHidden() ? chosen.first()->data(PathRole).toString()
                                                              : QString();
}

void RecordingsWindow::open(const QString &database)
{
    if (database.isEmpty())
        return;
    const auto windows = parentWidget() ? parentWidget()->findChildren<ReplayWindow *>()
                                        : findChildren<ReplayWindow *>();
    for (auto *window : windows)
        if (window->database() == database) {
            window->show();
            window->raise();
            window->activateWindow();
            return;
        }
    (new ReplayWindow(database, parentWidget() ? parentWidget() : this))->show();
}

void RecordingsWindow::rename(const QString &database, const QString &name)
{
    const QString clean = name.trimmed();
    if (clean.isEmpty() || !setRecordingName(database, clean))
        return;
    if (auto *item = m_items.value(database))
        item->setData(NameRole, clean);
}

void RecordingsWindow::editName(QListWidgetItem *item)
{
    if (!item)
        return;
    const QString path = item->data(PathRole).toString();
    kit::InlineEdit::open(m_list->viewport(), nameRect(m_list->visualItemRect(item)),
        item->data(NameRole).toString(), [this, path](const QString &name) { rename(path, name); });
}

bool RecordingsWindow::eventFilter(QObject *watched, QEvent *event)
{
    // A double click on the name changes it; elsewhere it opens.
    if (watched == m_list->viewport() && event->type() == QEvent::MouseButtonDblClick) {
        const QPoint at = static_cast<QMouseEvent *>(event)->position().toPoint();
        if (auto *item = m_list->itemAt(at); item && nameRect(m_list->visualItemRect(item)).contains(at)) {
            editName(item);
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

bool RecordingsWindow::remove(const QStringList &databases)
{
    const QStringList active = (m_active ? m_active() : QStringList()) + (m_saving ? m_saving() : QStringList());
    bool ok = true;
    for (const auto &path : databases) {
        if (active.contains(path)) {
            ok = false;
            continue;
        }
        for (auto *window : (parentWidget() ? parentWidget() : this)->findChildren<ReplayWindow *>())
            if (window->database() == path)
                delete window; // Its files must be closed
        ok = removeRecording(path) && ok;
    }
    refresh();
    return ok;
}

void RecordingsWindow::askRemove(const QStringList &databases, const QString &question)
{
    if (databases.isEmpty()
        || QMessageBox::question(this, tr("Delete recordings"), question, QMessageBox::Yes | QMessageBox::No,
               QMessageBox::No)
            != QMessageBox::Yes)
        return;
    if (!remove(databases))
        QMessageBox::warning(this, tr("Delete recordings"),
            tr("Not everything could be deleted. A recording that is running has to be stopped first."));
}

void RecordingsWindow::menuAt(const QPoint &at)
{
    auto *item = m_list->itemAt(at);
    if (!item)
        return;
    const QString path = item->data(PathRole).toString();
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addAction(tr("Open"), this, [this, path] { open(path); });
    menu->addAction(tr("Rename"), this, [this, path] { editName(m_items.value(path)); });
    menu->addAction(tr("Export Video…"), this, [this, path] { exportRecordingVideo(this, path); });
    menu->addAction(tr("Export Dataset…"), this, [this, path] { exportRecordingDataset(this, path); });
    menu->addSeparator();
    menu->addAction(tr("Delete…"), this,
        [this, path] { askRemove({ path }, tr("Permanently delete this recording? Exported files stay.")); });
    menu->popup(m_list->viewport()->mapToGlobal(at));
}

} // namespace wp::agent
