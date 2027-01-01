#include "app/welcome/RecentList.h"

#include "app/Preferences.h"
#include "app/Theme.h"
#include "core/Pages.h"
#include "core/Scene.h"
#include "io/ProjectIO.h"
#include "render/Renderer.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QKeyEvent>
#include <QLocale>
#include <QLockFile>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QScroller>
#include <QStandardPaths>
#include <QStyledItemDelegate>
#include <QThreadPool>
#include <QUrl>

#include <algorithm>
#include <functional>

namespace wp {

namespace recent {

    constexpr int kThumbWidth = 240;

    QString thumbnailPath(const QString &projectFile)
    {
        const QByteArray hash = QCryptographicHash::hash(
            QFileInfo(projectFile).absoluteFilePath().toUtf8(), QCryptographicHash::Md5)
                                    .toHex();
        return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
            + QStringLiteral("/thumbs/") + QString::fromLatin1(hash) + QStringLiteral(".png");
    }

    void saveThumbnail(const Scene &scene, int frame, const QString &projectFile)
    {
        if (scene.width <= 0 || scene.height <= 0)
            return;
        const QString path = thumbnailPath(projectFile);
        QDir().mkpath(QFileInfo(path).absolutePath());
        // A tall page is not more than three times as high as it is wide.
        const double scale = std::min(double(kThumbWidth) / scene.width, 3.0 * kThumbWidth / scene.height);
        QImage img = Renderer::renderFrame(scene, std::clamp(frame, 0, scene.frameCount - 1), scale);
        if (img.isNull())
            return;
        img.setText(QStringLiteral("kind"), projectKindId(scene.kind));
        img.save(path, "PNG");
    }

} // namespace recent

namespace {

    QString autosaveFolder()
    {
        return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    }

    QString kindIcon(const QString &kind)
    {
        return QStringLiteral("start/") + kind;
    }

} // namespace

// One row: picture, name, date, the kind and the button for more.
class RecentDelegate : public QStyledItemDelegate {
public:
    explicit RecentDelegate(RecentList *list)
        : QStyledItemDelegate(list)
        , m_list(list)
    {
    }

    static int height() { return std::max(kit::px(64), QFontMetrics(qApp->font()).height() * 2 + kit::px(18)); }
    static int moreWidth() { return kit::px(44); }

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
    {
        return QSize(kit::px(200), height());
    }

    void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const RecentList::Entry *e = m_list->entry(index.data(Qt::UserRole).toString());
        if (!e)
            return;
        const ThemeColors &c = Theme::colors();
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const QRect r = option.rect.adjusted(1, 2, -1, -2);
        const bool focus = option.state & QStyle::State_HasFocus;
        kit::drawRow(*p, r, false, focus || (option.state & QStyle::State_MouseOver));
        const QRect thumb(r.left() + 6, r.top() + 4, kit::px(80), r.height() - 8);
        p->setPen(QPen(c.border, 1));
        p->setBrush(c.base);
        p->drawRoundedRect(thumb, 5, 5);
        if (!e->picture.isNull()) {
            const QSizeF s = QSizeF(e->picture.size()).scaled(QSizeF(thumb.size()) - QSizeF(4, 4), Qt::KeepAspectRatio);
            p->setRenderHint(QPainter::SmoothPixmapTransform);
            p->drawImage(QRectF(QPointF(thumb.center().x() - s.width() / 2, thumb.center().y() - s.height() / 2), s),
                e->picture);
        } else {
            icon(e->kind.isEmpty() ? QStringLiteral("actions/layer-drawing") : kindIcon(e->kind))
                .paint(p, QRect(thumb.center().x() - 12, thumb.center().y() - 12, 24, 24));
        }
        const int left = thumb.right() + kit::px(10);
        const int right = r.right() - moreWidth();
        const int line = QFontMetrics(option.font).height();
        const int top = r.top() + (r.height() - line * 2) / 2;
        int nameLeft = left;
        if (!e->kind.isEmpty()) {
            const int s = kit::px(16);
            icon(kindIcon(e->kind)).paint(p, QRect(left, top + (line - s) / 2, s, s));
            nameLeft += s + kit::px(4);
        }
        const QString name = e->unsaved ? RecentList::tr("Unsaved project") : QFileInfo(e->path).completeBaseName();
        kit::drawLabel(*p, QRectF(nameLeft, top, right - nameLeft, line), name, c.text);
        QString under = e->modified.isValid() ? QLocale().toString(e->modified, QLocale::ShortFormat) : QString();
        if (e->unsaved || e->newerAutosave)
            under = RecentList::tr("Not closed properly") + QStringLiteral(" · ") + under;
        else if (e->pinned)
            under = RecentList::tr("Pinned") + QStringLiteral(" · ") + under;
        QFont small = option.font;
        small.setPointSizeF(small.pointSizeF() * 0.9);
        p->setFont(small);
        kit::drawLabel(*p, QRectF(left, top + line, right - left, line), under,
            e->unsaved || e->newerAutosave || e->pinned ? c.accent : c.textDim);
        const int s = kit::px(18);
        icon(QStringLiteral("actions/more")).paint(p, QRect(r.right() - (moreWidth() + s) / 2, r.center().y() - s / 2, s, s));
        p->restore();
    }

private:
    RecentList *m_list;
};

namespace {
    // Tells a click on the button for more from one on the row.
    class MoreFilter : public QObject {
    public:
        MoreFilter(RecentList *list, std::function<void(const QString &, const QPoint &)> show)
            : QObject(list)
            , m_list(list)
            , m_show(std::move(show))
        {
        }
        bool eventFilter(QObject *, QEvent *event) override
        {
            if (event->type() != QEvent::MouseButtonRelease)
                return false;
            auto *e = static_cast<QMouseEvent *>(event);
            const QPoint pos = e->position().toPoint();
            QListWidgetItem *item = m_list->itemAt(pos);
            if (!item || e->button() != Qt::LeftButton
                || pos.x() < m_list->visualItemRect(item).right() - RecentDelegate::moreWidth())
                return false;
            m_show(item->data(Qt::UserRole).toString(), e->globalPosition().toPoint());
            return true;
        }

    private:
        RecentList *m_list;
        std::function<void(const QString &, const QPoint &)> m_show;
    };
} // namespace

RecentList::RecentList(QWidget *parent)
    : QListWidget(parent)
{
    setObjectName(QStringLiteral("recentFiles"));
    kit::makeFlat(this);
    setItemDelegate(new RecentDelegate(this));
    setMouseTracking(true);
    setUniformItemSizes(true);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setContextMenuPolicy(Qt::CustomContextMenu);
    QScroller::grabGesture(viewport(), QScroller::TouchGesture);
    viewport()->installEventFilter(
        new MoreFilter(this, [this](const QString &f, const QPoint &g) { showMenu(f, g); }));
    m_byName = Preferences::instance()->value("welcome/sortByName", false).toBool();
    connect(this, &QListWidget::itemClicked, this,
        [this](QListWidgetItem *item) { activate(item->data(Qt::UserRole).toString()); });
    connect(this, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        if (QListWidgetItem *item = itemAt(pos))
            showMenu(item->data(Qt::UserRole).toString(), viewport()->mapToGlobal(pos));
    });
}

const RecentList::Entry *RecentList::entry(const QString &file) const
{
    for (const Entry &e : m_entries)
        if (e.path == file)
            return &e;
    return nullptr;
}

void RecentList::activate(const QString &file)
{
    const Entry *e = entry(file);
    if (!e)
        return;
    if (e->unsaved)
        emit recoverRequested(file);
    else
        emit openRequested(file);
}

bool RecentList::isRecovery(const QString &file) const
{
    const Entry *e = entry(file);
    return e && e->unsaved;
}

void RecentList::keyPressEvent(QKeyEvent *event)
{
    QListWidgetItem *item = currentItem();
    if (item && !item->isHidden()) {
        const QString file = item->data(Qt::UserRole).toString();
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            activate(file);
            return;
        }
        if (event->key() == Qt::Key_Delete && !isRecovery(file)) {
            removeRecent(file);
            return;
        }
        if (event->key() == Qt::Key_Menu
            || (event->key() == Qt::Key_F10 && (event->modifiers() & Qt::ShiftModifier))) {
            showMenu(file, viewport()->mapToGlobal(visualItemRect(item).center()));
            return;
        }
    }
    QListWidget::keyPressEvent(event);
}

void RecentList::showMenu(const QString &file, const QPoint &global)
{
    const Entry *e = entry(file);
    if (!e)
        return;
    const bool unsaved = e->unsaved, pinned = e->pinned;
    QMenu menu(this);
    menu.addAction(tr("Open"), this, [this, file]() { activate(file); });
    if (unsaved) {
        menu.addAction(tr("Delete..."), this, [this, file]() {
            if (QMessageBox::question(this, tr("Delete Unsaved Project"),
                    tr("This work was never saved. Delete it for good?"),
                    QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel)
                != QMessageBox::Yes)
                return;
            QFile::remove(file);
            reload();
        });
    } else {
        menu.addAction(pinned ? tr("Unpin") : tr("Pin to the top"), this,
            [this, file, pinned]() { setPinned(file, !pinned); });
        menu.addAction(tr("Open folder"), this, [file]() {
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(file).absolutePath()));
        });
        menu.addAction(tr("Remove from this list"), this, [this, file]() { removeRecent(file); });
    }
    menu.exec(global);
}

void RecentList::setPinned(const QString &file, bool on)
{
    Preferences::instance()->setPinned(file, on);
    for (Entry &e : m_entries)
        if (e.path == file)
            e.pinned = on;
    fill();
}

void RecentList::removeRecent(const QString &file)
{
    Preferences::instance()->removeRecentFile(file);
    m_entries.removeIf([&file](const Entry &e) { return e.path == file; });
    fill();
}

void RecentList::setSearch(const QString &text)
{
    m_search = text.trimmed();
    fill();
}

void RecentList::setSortByName(bool byName)
{
    m_byName = byName;
    Preferences::instance()->setValue("welcome/sortByName", byName);
    fill();
}

QStringList RecentList::shownFiles() const
{
    QStringList out;
    for (int i = 0; i < count(); ++i)
        out << item(i)->data(Qt::UserRole).toString();
    return out;
}

// The names are there at once; what needs the disk arrives when it is read.
void RecentList::reload()
{
    Preferences *prefs = Preferences::instance();
    const QStringList pinned = prefs->pinnedFiles();
    QStringList files = pinned;
    for (const QString &f : prefs->recentFiles())
        if (!files.contains(f))
            files << f;
    m_entries.clear();
    for (const QString &f : std::as_const(files)) {
        Entry e;
        e.path = f;
        e.pinned = pinned.contains(f);
        m_entries << e;
    }
    fill();

    const int generation = ++m_generation;
    m_waiting = 1;
    QPointer<RecentList> self(this);
    QThreadPool::globalInstance()->start([self, generation, files, folder = autosaveFolder()]() {
        auto load = [](Entry &e, const QString &pictureOf) {
            QImageReader reader(recent::thumbnailPath(pictureOf));
            if (reader.canRead()) {
                e.kind = reader.text(QStringLiteral("kind"));
                e.picture = reader.read();
            }
        };
        QVector<Entry> found;
        QStringList gone;
        const QDir dir(folder);
        const auto autosaves = dir.entryInfoList(
            { QStringLiteral("Untitled*.%1.autosave").arg(io::kProjectExtension) }, QDir::Files, QDir::Time);
        for (const QFileInfo &info : autosaves) {
            QLockFile lock(info.filePath() + QStringLiteral(".lock"));
            lock.setStaleLockTime(0);
            if (!lock.tryLock(0))
                continue; // Another running copy is using it
            lock.unlock();
            Entry e;
            e.path = info.filePath();
            e.unsaved = true;
            e.modified = info.lastModified();
            found << e;
        }
        for (const QString &f : files) {
            const QFileInfo info(f);
            if (!info.exists()) {
                gone << f;
                continue;
            }
            Entry e;
            e.path = f;
            e.modified = info.lastModified();
            const QFileInfo backup(f + QStringLiteral(".autosave"));
            e.newerAutosave = backup.exists() && backup.lastModified() > e.modified;
            load(e, f);
            found << e;
        }
        QMetaObject::invokeMethod(qApp, [self, generation, found, gone]() {
            if (!self || self->m_generation != generation)
                return;
            QVector<Entry> next;
            for (Entry e : found) {
                const Entry *old = self->entry(e.path);
                if (!old && !e.unsaved)
                    continue; // Taken from the list meanwhile
                e.pinned = old && old->pinned;
                next << e;
            }
            self->m_entries = next;
            self->m_waiting = 0;
            self->fill();
        });
    });
}

void RecentList::fill()
{
    const QString current = currentItem() ? currentItem()->data(Qt::UserRole).toString() : QString();
    QVector<const Entry *> shown;
    for (const Entry &e : std::as_const(m_entries))
        if (m_search.isEmpty() || QFileInfo(e.path).completeBaseName().contains(m_search, Qt::CaseInsensitive))
            shown << &e;
    // Work that was lost first, then the pinned ones, then by date or name.
    auto rank = [](const Entry *e) { return e->unsaved || e->newerAutosave ? 0 : e->pinned ? 1 : 2; };
    std::stable_sort(shown.begin(), shown.end(), [this, &rank](const Entry *a, const Entry *b) {
        if (rank(a) != rank(b))
            return rank(a) < rank(b);
        if (m_byName)
            return QString::localeAwareCompare(QFileInfo(a->path).completeBaseName().toLower(),
                       QFileInfo(b->path).completeBaseName().toLower())
                < 0;
        // Not looked at yet: the order of the list, which is the last used first.
        return a->modified.isValid() && b->modified.isValid() && a->modified > b->modified;
    });
    clear();
    for (const Entry *e : std::as_const(shown)) {
        auto *item = new QListWidgetItem(this);
        item->setData(Qt::UserRole, e->path);
        item->setData(Qt::AccessibleTextRole,
            e->unsaved ? tr("Unsaved project") : QFileInfo(e->path).completeBaseName());
        item->setToolTip(QDir::toNativeSeparators(e->path));
        if (e->path == current)
            setCurrentItem(item);
    }
    emit changed();
}

} // namespace wp
