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
#include <QMutex>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QStandardPaths>
#include <QStyledItemDelegate>
#include <QThreadPool>
#include <QUrl>

#include <algorithm>
#include <functional>

namespace wp {

namespace recent {

    constexpr int kThumbWidth = 480;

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

// One card: the picture, and under it the name, the date and the button for more.
class RecentDelegate : public QStyledItemDelegate {
public:
    explicit RecentDelegate(RecentList *list)
        : QStyledItemDelegate(list)
        , m_list(list)
    {
    }

    static constexpr int kGap = 12;
    static int textHeight() { return QFontMetrics(qApp->font()).height() * 2 + kit::px(16); }
    static int height(int width) { return width * 9 / 16 + textHeight(); }
    static QRect card(const QRect &cell)
    {
        return cell.adjusted(0, 0, -kit::px(kGap), -kit::px(kGap));
    }
    static QRect more(const QRect &cell)
    {
        const QRect r = card(cell);
        return QRect(r.right() - kit::px(40), r.bottom() - textHeight(), kit::px(40), textHeight());
    }

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override { return m_list->gridSize(); }

    void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const RecentList::Entry *e = m_list->entry(index.data(Qt::UserRole).toString());
        if (!e)
            return;
        const ThemeColors &c = Theme::colors();
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(card(option.rect)).adjusted(0.5, 0.5, -0.5, -0.5);
        const bool lit = option.state & (QStyle::State_HasFocus | QStyle::State_MouseOver);
        const double round = kit::px(10);
        QPainterPath shape;
        shape.addRoundedRect(r, round, round);
        p->fillPath(shape, lit ? kit::hover() : kit::card());

        const QRectF picture(r.left(), r.top(), r.width(), r.height() - textHeight());
        p->save();
        p->setClipPath(shape);
        p->setClipRect(picture, Qt::IntersectClip);
        p->fillRect(picture, c.base);
        if (!e->picture.isNull()) {
            // Fills the card; of a long strip one sees its beginning.
            const QSizeF full = e->picture.size();
            const bool tall = full.height() > full.width() * 1.6;
            const QSizeF s = full.scaled(picture.size(), tall ? Qt::KeepAspectRatioByExpanding : Qt::KeepAspectRatio);
            p->setRenderHint(QPainter::SmoothPixmapTransform);
            p->drawImage(QRectF(QPointF(picture.center().x() - s.width() / 2,
                                    tall ? picture.top() : picture.center().y() - s.height() / 2),
                             s),
                e->picture);
        } else {
            const int s = kit::px(32);
            icon(e->kind.isEmpty() ? QStringLiteral("actions/layer-drawing") : kindIcon(e->kind))
                .paint(p, QRect(int(picture.center().x()) - s / 2, int(picture.center().y()) - s / 2, s, s));
        }
        p->restore();
        p->setPen(QPen(option.state & QStyle::State_HasFocus ? c.accent : c.border, 1));
        p->setBrush(Qt::NoBrush);
        p->drawPath(shape);

        const int line = QFontMetrics(option.font).height();
        const double left = r.left() + kit::px(10), right = more(option.rect).left();
        const double top = picture.bottom() + (textHeight() - line * 2) / 2.0;
        double nameLeft = left;
        if (!e->kind.isEmpty()) {
            const int s = kit::px(16);
            icon(kindIcon(e->kind)).paint(p, QRect(int(left), int(top + (line - s) / 2.0), s, s));
            nameLeft += s + kit::px(5);
        }
        const QString name = e->unsaved ? RecentList::tr("Unsaved project") : QFileInfo(e->path).completeBaseName();
        kit::drawLabel(*p, QRectF(nameLeft, top, right - nameLeft, line), name, c.text);
        QString under = e->modified.isValid() ? QLocale().toString(e->modified, QLocale::ShortFormat) : QString();
        if (e->unsaved || e->newerAutosave)
            under = RecentList::tr("Not closed properly");
        else if (e->pinned)
            under = RecentList::tr("Pinned") + QStringLiteral(" · ") + under;
        QFont small = option.font;
        small.setPointSizeF(small.pointSizeF() * 0.9);
        p->setFont(small);
        kit::drawLabel(*p, QRectF(left, top + line, right - left, line), under,
            e->unsaved || e->newerAutosave || e->pinned ? c.accent : c.textDim);
        const QRect dots = more(option.rect);
        const int s = kit::px(18);
        icon(QStringLiteral("actions/more")).paint(p, QRect(dots.center().x() - s / 2, dots.center().y() - s / 2, s, s));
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
                || !RecentDelegate::more(m_list->visualItemRect(item)).contains(pos))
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
    setViewMode(QListView::IconMode);
    setMovement(QListView::Static);
    setResizeMode(QListView::Adjust);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setViewportMargins(0, 0, -kit::px(RecentDelegate::kGap), 0);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setContextMenuPolicy(Qt::CustomContextMenu);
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
        // One reader at a time: two would take each other's lock for that of
        // another running copy, and leave out the work that was lost.
        static QMutex looking;
        const QMutexLocker oneReader(&looking);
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

void RecentList::resizeEvent(QResizeEvent *event)
{
    arrange();
    QListWidget::resizeEvent(event);
}

void RecentList::arrange()
{
    // Each cell has its gap on the right. The one of the last column lies outside
    // (see setViewportMargins), so that the cards end where the page does.
    const int gap = kit::px(RecentDelegate::kGap), room = viewport()->width();
    const int columns = std::max(1, room / (kit::px(200) + gap));
    const int cell = std::max(gap * 2, (room - 1) / columns);
    const QSize grid(cell, RecentDelegate::height(cell - gap) + gap);
    if (gridSize() != grid)
        setGridSize(grid);
    const int height = ((count() + columns - 1) / columns) * grid.height() + 2;
    if (minimumHeight() != height || maximumHeight() != height)
        setFixedHeight(height);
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
    arrange();
    emit changed();
}

} // namespace wp
