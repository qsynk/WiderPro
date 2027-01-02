// Library: the project's symbols, and the symbols and layer templates kept on
// the computer, with pictures that move under the pointer.

#include "app/Preferences.h"
#include "app/Theme.h"
#include "core/Document.h"
#include "core/Symbols.h"
#include "io/ProjectIO.h"
#include "panels/PanelRegistry.h"
#include "panels/library/LibraryOps.h"
#include "panels/library/LibraryPanel.h"
#include "panels/library/LibraryStore.h"
#include "tools/symbols/SymbolEditing.h"
#include "widgets/KeyUtil.h"
#include "widgets/kit/Panel.h"

#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QShowEvent>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {
    constexpr int kEntryRole = Qt::UserRole + 1;
    constexpr int kMostMovingFrames = 96;

    QSize thumbSize()
    {
        return QSize(kit::px(84), kit::px(63));
    }

    class LibraryList : public QListWidget {
    public:
        using QListWidget::QListWidget;
        std::function<QMimeData *(QListWidgetItem *)> data;
        std::function<void(QListWidgetItem *)> left;

    protected:
        bool event(QEvent *e) override
        {
            // Return places; it is not the global Play.
            if (e->type() == QEvent::ShortcutOverride) {
                const auto *ke = static_cast<QKeyEvent *>(e);
                if (isPlainKey(ke) && (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter
                        || ke->key() == Qt::Key_Delete)) {
                    e->accept();
                    return true;
                }
            }
            return QListWidget::event(e);
        }
        void leaveEvent(QEvent *e) override
        {
            if (left)
                left(nullptr);
            QListWidget::leaveEvent(e);
        }
        QMimeData *mimeData(const QList<QListWidgetItem *> &items) const override
        {
            return items.isEmpty() || !data ? nullptr : data(items.first());
        }
        QStringList mimeTypes() const override { return { QLatin1String(library::kSymbolMime) }; }
    };
} // namespace

LibraryPanel::LibraryPanel(Document *doc, QWidget *parent)
    : QWidget(parent)
    , m_doc(doc)
{
    setAcceptDrops(true);
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(kit::px(2));

    m_bar = new kit::PanelBar(this);
    m_add = m_bar->add(QStringLiteral("symbols/symbol"), QString(), [this] { addCurrent(); });
    m_bar->add(QStringLiteral("actions/folder"), tr("Folder\nA new one, or move the chosen symbol into it."),
        [this] { newFolder(); });
    m_favourites = m_bar->addToggle(QStringLiteral("symbols/favourite"), tr("Favourites only"), false,
        [this](bool) { refresh(); });
    m_bar->addSearch(tr("Search the library"), [this](const QString &) { refresh(); });
    kit::IconButton *more = m_bar->addRight(QStringLiteral("actions/more"), tr("Library folder"));
    connect(more, &QToolButton::clicked, this, [this, more] {
        auto *menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->addAction(tr("Show in File Manager"), this, [this] {
            QDesktopServices::openUrl(QUrl::fromLocalFile(computerDir()));
        });
        menu->addAction(tr("Change Library Folder..."), this, [this] {
            const QString dir = QFileDialog::getExistingDirectory(this, tr("Library Folder"), root());
            if (dir.isEmpty())
                return;
            Preferences::instance()->setLibraryFolder(dir);
            m_dir.clear();
            refresh();
        });
        menu->popup(more->mapToGlobal(QPoint(0, more->height())));
    });
    v->addWidget(m_bar);

    m_chips = new kit::Chips(this);
    m_chips->setItems({ { QStringLiteral("project"), tr("This project"), {} },
        { QStringLiteral("computer"), tr("Computer"), {} } });
    m_chips->setCurrent(QStringLiteral("project"));
    connect(m_chips, &kit::Chips::picked, this, &LibraryPanel::showTab);
    v->addWidget(m_chips);

    m_path = new QToolButton(this);
    m_path->setAutoRaise(true);
    m_path->setToolButtonStyle(Qt::ToolButtonTextOnly);
    connect(m_path, &QToolButton::clicked, this, [this] { goUp(); });
    v->addWidget(m_path);

    auto *list = new LibraryList(this);
    m_list = list;
    list->setViewMode(QListView::IconMode);
    list->setIconSize(thumbSize());
    list->setResizeMode(QListView::Adjust);
    list->setMovement(QListView::Static);
    list->setWordWrap(true);
    list->setUniformItemSizes(true);
    list->setGridSize(thumbSize() + QSize(kit::px(12), kit::px(34)));
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    list->setDragEnabled(true);
    list->setDragDropMode(QAbstractItemView::DragOnly);
    list->setMouseTracking(true);
    list->setContextMenuPolicy(Qt::CustomContextMenu);
    list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    kit::makeFlat(list);
    list->data = [this](QListWidgetItem *item) {
        return library::dragData(m_doc->scene(), entryOf(item));
    };
    list->left = [this](QListWidgetItem *) { hover(nullptr); };
    v->addWidget(list, 1);

    m_empty = new QLabel(this);
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setProperty("dim", true);
    m_empty->setWordWrap(true);
    m_empty->setMargin(kit::px(8));
    v->addWidget(m_empty);

    connect(list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) { activate(it); });
    connect(list, &QListWidget::itemEntered, this, &LibraryPanel::hover);
    connect(list, &QListWidget::customContextMenuRequested, this, [this](const QPoint &at) {
        if (QListWidgetItem *item = m_list->itemAt(at)) {
            m_list->setCurrentItem(item);
            auto *menu = new QMenu(this);
            menu->setAttribute(Qt::WA_DeleteOnClose);
            fillMenu(menu, entryOf(item));
            menu->popup(m_list->viewport()->mapToGlobal(at));
        }
    });
    connect(list, &QListWidget::itemChanged, this, &LibraryPanel::renamed);
    connect(&m_moving, &QTimer::timeout, this, &LibraryPanel::step);
    m_moving.setInterval(1000 / 12);
    // Rebuild once, after everything one action changes.
    m_later.setSingleShot(true);
    m_later.setInterval(0);
    connect(&m_later, &QTimer::timeout, this, &LibraryPanel::refresh);
    const auto later = [this] { m_later.start(); };
    connect(doc, &Document::documentReset, this, later);
    connect(doc, &Document::layersChanged, this, later);
    connect(doc, &Document::sceneSettingsChanged, this, later);
    connect(doc, &Document::currentLayerChanged, this, [this] { updateButtons(); });
    connect(Preferences::instance(), &Preferences::changed, this, [this](const QString &key) {
        if (key.contains(QStringLiteral("library"))) {
            m_dir.clear();
            m_later.start();
        }
    });
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, later);
    refresh();
}

QString LibraryPanel::root() const
{
    return library::ensureLibraryFolder();
}

QString LibraryPanel::computerDir() const
{
    return m_dir.isEmpty() || m_dir == library::builtinFolder() ? root() : m_dir;
}

bool LibraryPanel::onComputer() const
{
    return m_chips->current() == QLatin1String("computer");
}

void LibraryPanel::showTab(const QString &id)
{
    m_chips->setCurrent(id);
    refresh();
}

void LibraryPanel::openFolder(const QString &folder)
{
    (onComputer() ? m_dir : m_folder) = folder;
    refresh();
}

void LibraryPanel::goUp()
{
    if (!onComputer())
        openFolder(QString());
    else if (m_dir == library::builtinFolder())
        openFolder(root());
    else
        openFolder(QFileInfo(m_dir).absolutePath());
}

QStringList LibraryPanel::names() const
{
    QStringList out;
    for (int i = 0; i < m_list->count(); ++i)
        out << m_list->item(i)->text();
    return out;
}

library::Entry LibraryPanel::entryOf(const QListWidgetItem *item) const
{
    const int at = item ? item->data(kEntryRole).toInt() : -1;
    return at >= 0 && at < m_entries.size() ? m_entries[at] : library::Entry();
}

QImage LibraryPanel::pictureOf(const library::Entry &entry)
{
    const QSize size = thumbSize() * 2;
    const QColor paper(246, 246, 244);
    if (entry.kind == library::Entry::Kind::TemplateFile)
        return library::templateThumbnail(entry.path, size);
    // Read once; shown again until the project or the file changes.
    QString key = entry.key();
    if (entry.kind == library::Entry::Kind::Symbol)
        key += QString::number(m_doc->sceneGeneration());
    else if (entry.kind == library::Entry::Kind::SymbolFile)
        key += QString::number(QFileInfo(entry.path).lastModified().toMSecsSinceEpoch());
    const auto have = m_pictures.constFind(key);
    if (have != m_pictures.constEnd())
        return *have;
    QImage img;
    if (entry.kind == library::Entry::Kind::Symbol) {
        if (const Scene *sym = symbols::find(m_doc->scene(), entry.symbol))
            img = symbols::picture(m_doc->scene(), *sym, 0, size, paper);
    } else if (const auto pack = library::load(m_doc->scene(), entry)) {
        img = symbols::picture(*pack, *pack, 0, size, paper);
    }
    if (m_pictures.size() > 400)
        m_pictures.clear();
    m_pictures.insert(key, img);
    return img;
}

void LibraryPanel::refresh()
{
    if (!m_doc)
        return;
    hover(nullptr);
    if (m_dir.isEmpty() || (m_dir != library::builtinFolder() && (!QDir(m_dir).exists() || !m_dir.startsWith(root()))))
        m_dir = root();
    const QString search = m_bar->searchText().trimmed();
    const bool only = m_favourites->isChecked();
    QVector<library::Entry> entries = onComputer() ? library::computerEntries(root(), m_dir)
                                                   : library::projectEntries(m_doc->scene(), m_folder);
    // Searching and favourites look through the folders as well.
    if (!search.isEmpty() || only) {
        if (onComputer() && m_dir == root())
            entries += library::computerEntries(root(), library::builtinFolder());
        if (!onComputer())
            for (const library::Entry &folder : std::as_const(entries))
                if (folder.kind == library::Entry::Kind::Folder)
                    entries += library::projectEntries(m_doc->scene(), folder.path);
    }
    QVector<library::Entry> shown, rest;
    for (const library::Entry &e : std::as_const(entries)) {
        const bool folder = e.kind == library::Entry::Kind::Folder;
        const bool favourite = !folder && library::isFavourite(e.key());
        if ((!search.isEmpty() && (folder || !e.name.contains(search, Qt::CaseInsensitive)))
            || (only && !favourite))
            continue;
        (favourite || folder ? shown : rest) << e;
    }
    m_entries = shown + rest;

    const QString keep = m_list->currentItem() ? m_list->currentItem()->text() : QString();
    const QSignalBlocker quiet(m_list);
    m_list->clear();
    for (int i = 0; i < m_entries.size(); ++i) {
        const library::Entry &e = m_entries[i];
        auto *item = new QListWidgetItem(e.name, m_list);
        item->setData(kEntryRole, i);
        if (e.kind == library::Entry::Kind::Folder) {
            item->setIcon(icon(QStringLiteral("actions/folder")));
            item->setFlags(item->flags() & ~Qt::ItemIsDragEnabled);
        } else {
            const QImage img = pictureOf(e);
            item->setIcon(img.isNull() ? icon(QStringLiteral("symbols/symbol")) : QIcon(QPixmap::fromImage(img)));
        }
        if (e.kind == library::Entry::Kind::Symbol)
            item->setToolTip(tr("%1\nShown %n time(s). Double click places another.", nullptr, e.uses).arg(e.name));
        else
            item->setToolTip(e.name);
        if (e.name == keep)
            m_list->setCurrentItem(item);
    }

    const bool inFolder = onComputer() ? m_dir != root() : !m_folder.isEmpty();
    m_path->setVisible(inFolder);
    if (inFolder)
        m_path->setText(QStringLiteral("\u2039 ") + (!onComputer() ? m_folder
                                 : m_dir == library::builtinFolder() ? tr("Built in")
                                                                     : QFileInfo(m_dir).fileName()));
    m_empty->setVisible(m_entries.isEmpty());
    m_list->setVisible(!m_entries.isEmpty());
    m_empty->setText(!search.isEmpty() || only ? tr("Nothing found.")
            : onComputer() ? tr("Nothing here yet. Keep a symbol here to have it in every project.")
                           : tr("No symbols yet. Choose layers and make a symbol of them (Ctrl+Shift+Y)."));
    updateButtons();
}

void LibraryPanel::updateButtons()
{
    const Layer *l = m_doc ? m_doc->currentLayer() : nullptr;
    m_add->setEnabled(l != nullptr);
    m_add->setToolTip(onComputer()
            ? tr("Keep on this computer\nThe current symbol or layer.")
            : tr("Make a Symbol (Ctrl+Shift+Y)\nOf the chosen layers."));
}

void LibraryPanel::hover(QListWidgetItem *item)
{
    if (item == m_hovered)
        return;
    m_moving.stop();
    if (m_hovered) {
        const QSignalBlocker quiet(m_list);
        const QImage still = pictureOf(entryOf(m_hovered));
        if (!still.isNull())
            m_hovered->setIcon(QIcon(QPixmap::fromImage(still)));
    }
    m_hovered = nullptr;
    m_movingScene.reset();
    m_movingFrame = 0;
    const library::Entry e = entryOf(item);
    if (!item || e.kind == library::Entry::Kind::Folder || e.kind == library::Entry::Kind::TemplateFile)
        return;
    m_movingScene = library::load(m_doc->scene(), e);
    if (!m_movingScene || m_movingScene->frameCount < 2)
        return;
    m_hovered = item;
    m_moving.start();
}

void LibraryPanel::step()
{
    if (!m_hovered || !m_movingScene || !isVisible()) {
        m_moving.stop();
        return;
    }
    // Twelve pictures a second of the symbol's twenty-four.
    m_movingFrame = (m_movingFrame + 2) % std::min(m_movingScene->frameCount, kMostMovingFrames);
    const QImage img = symbols::picture(*m_movingScene, *m_movingScene, m_movingFrame, thumbSize() * 2,
        QColor(246, 246, 244));
    const QSignalBlocker quiet(m_list);
    m_hovered->setIcon(QIcon(QPixmap::fromImage(img)));
}

void LibraryPanel::activate(QListWidgetItem *item)
{
    if (!item || !m_doc)
        return;
    const library::Entry e = entryOf(item);
    if (e.kind == library::Entry::Kind::Folder) {
        // Not while the list is still busy with the click.
        QTimer::singleShot(0, this, [this, path = e.path] { openFolder(path); });
        return;
    }
    QString error;
    if (!library::put(*m_doc, e, nullptr, &error) && !error.isEmpty())
        say(error);
}

void LibraryPanel::say(const QString &text)
{
    m_empty->setText(text);
    m_empty->setVisible(true);
}

void LibraryPanel::fillMenu(QMenu *menu, const library::Entry &e)
{
    using Kind = library::Entry::Kind;
    const bool mine = e.kind == Kind::Symbol;
    const bool file = e.kind == Kind::SymbolFile || e.kind == Kind::TemplateFile;
    if (e.kind != Kind::Folder) {
        menu->addAction(tr("Place"), this, [this, e] {
            QString error;
            if (!library::put(*m_doc, e, nullptr, &error))
                say(error);
        });
        if (mine)
            menu->addAction(tr("Edit"), this, [this, e] { SymbolEditing::of(*m_doc).open(e.symbol); });
        QAction *favourite = menu->addAction(tr("Favourite"), this, [this, e](bool on) {
            library::setFavourite(e.key(), on);
            refresh();
        });
        favourite->setCheckable(true);
        favourite->setChecked(library::isFavourite(e.key()));
        menu->addSeparator();
    }
    if (mine || file || (e.kind == Kind::Folder && e.path != library::builtinFolder()))
        menu->addAction(tr("Rename"), this, [this] {
            if (QListWidgetItem *item = m_list->currentItem()) {
                const QSignalBlocker quiet(m_list);
                item->setFlags(item->flags() | Qt::ItemIsEditable);
                m_list->editItem(item);
            }
        });
    if (mine) {
        QMenu *move = menu->addMenu(tr("Move to Folder"));
        QStringList folders { QString() };
        for (const Scene *s : symbols::all(m_doc->scene()))
            if (!folders.contains(s->symbolFolder))
                folders << s->symbolFolder;
        for (const QString &f : std::as_const(folders))
            move->addAction(f.isEmpty() ? tr("None") : f, this,
                [this, e, f] { symbols::setFolder(*m_doc, e.symbol, f); });
        menu->addAction(tr("Keep on This Computer"), this, [this, e] {
            QString error;
            if (library::keep(m_doc->scene(), e.symbol, computerDir(), &error).isEmpty())
                say(error);
        });
        QAction *remove = menu->addAction(tr("Delete"), this, [this, e] { symbols::remove(*m_doc, e.symbol); });
        const bool used = e.uses > 0 || (m_doc->scene().symbol && m_doc->scene().symbolId == e.symbol);
        remove->setEnabled(!used);
        if (used)
            remove->setText(tr("Delete (still used)"));
    }
    if (file)
        menu->addAction(tr("Move to Trash"), this, [this, e] {
            QFile::moveToTrash(e.path);
            if (e.kind == Kind::TemplateFile)
                QFile::remove(library::thumbnailPath(e.path));
            refresh();
        });
    if (e.kind == Kind::Folder && e.path != library::builtinFolder() && onComputer())
        menu->addAction(tr("Move to Trash"), this, [this, e] {
            QFile::moveToTrash(e.path);
            refresh();
        });
}

void LibraryPanel::renamed(QListWidgetItem *item)
{
    const library::Entry e = entryOf(item);
    const QString name = item->text().trimmed();
    item->setFlags(item->flags() & ~Qt::ItemIsEditable);
    if (!name.isEmpty() && name != e.name)
        rename(e, name);
    // The editor is still closing.
    m_later.start();
}

void LibraryPanel::rename(const library::Entry &e, const QString &name)
{
    using Kind = library::Entry::Kind;
    const QString clean = library::sanitizedFileName(name);
    if (e.kind == Kind::Symbol) {
        symbols::rename(*m_doc, e.symbol, name);
    } else if (e.kind == Kind::Folder && !onComputer()) {
        m_doc->beginMacro(tr("Rename Folder"));
        for (const Scene *s : symbols::all(m_doc->scene()))
            if (s->symbolFolder == e.path)
                symbols::setFolder(*m_doc, s->symbolId, name);
        m_doc->endMacro();
    } else if (!clean.isEmpty()) {
        const QFileInfo fi(e.path);
        const QString to = e.kind == Kind::Folder ? clean : clean + QLatin1Char('.') + fi.suffix();
        if (QDir(fi.absolutePath()).rename(fi.fileName(), to) && e.kind == Kind::TemplateFile)
            QFile::rename(library::thumbnailPath(e.path), fi.dir().filePath(clean + QStringLiteral(".png")));
    }
}

void LibraryPanel::addCurrent()
{
    Layer *l = m_doc ? m_doc->currentLayer() : nullptr;
    if (!l)
        return;
    if (!onComputer()) {
        QString error;
        if (!symbols::make(*m_doc, layerTargets(), QString(), &error))
            say(error);
        return;
    }
    QString error;
    const bool kept = l->type == LayerType::Instance
        ? !library::keep(m_doc->scene(), l->instance.symbol, computerDir(), &error).isEmpty()
        : !library::saveLayerToLibrary(m_doc, *l, computerDir(), l->name, &error).isEmpty();
    refresh();
    if (!kept)
        say(error);
}

QVector<Uid> LibraryPanel::layerTargets() const
{
    const QVector<Uid> chosen = m_doc->layerSelection();
    return chosen.contains(m_doc->currentLayerUid()) ? chosen : QVector<Uid> { m_doc->currentLayerUid() };
}

void LibraryPanel::newFolder()
{
    // Made under a free name, which is then typed over in place.
    QString name = tr("Folder");
    if (onComputer()) {
        const QDir dir(computerDir());
        for (int n = 2; dir.exists(name); ++n)
            name = tr("Folder %1").arg(n);
        dir.mkpath(name);
        m_dir = dir.absolutePath();
        refresh();
    } else {
        const library::Entry e = entryOf(m_list->currentItem());
        if (e.kind != library::Entry::Kind::Symbol) {
            say(tr("Choose a symbol first: a folder holds symbols."));
            return;
        }
        const QStringList folders = [this] {
            QStringList out;
            for (const Scene *s : symbols::all(m_doc->scene()))
                out << s->symbolFolder;
            return out;
        }();
        for (int n = 2; folders.contains(name); ++n)
            name = tr("Folder %1").arg(n);
        symbols::setFolder(*m_doc, e.symbol, name);
        m_folder.clear();
        refresh();
    }
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->text() == name) {
            const QSignalBlocker quiet(m_list);
            m_list->setCurrentRow(i);
            m_list->item(i)->setFlags(m_list->item(i)->flags() | Qt::ItemIsEditable);
            m_list->editItem(m_list->item(i));
        }
}

void LibraryPanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    m_later.start();
}

void LibraryPanel::hideEvent(QHideEvent *event)
{
    hover(nullptr);
    QWidget::hideEvent(event);
}

void LibraryPanel::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        activate(m_list->currentItem());
        return;
    }
    if (event->key() == Qt::Key_Delete) {
        const library::Entry e = entryOf(m_list->currentItem());
        if (e.kind == library::Entry::Kind::Symbol && !symbols::remove(*m_doc, e.symbol))
            say(tr("It is still shown somewhere."));
        return;
    }
    QWidget::keyPressEvent(event);
}

// Symbol and template files dragged in from outside are copied into the folder
// that is shown.
void LibraryPanel::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->source() != m_list && event->mimeData()->hasUrls() && library::takesDrag(event->mimeData()))
        event->acceptProposedAction();
}

void LibraryPanel::dropEvent(QDropEvent *event)
{
    takeFiles(event->mimeData()->urls());
    event->acceptProposedAction();
}

void LibraryPanel::takeFiles(const QList<QUrl> &urls)
{
    for (const QUrl &url : urls) {
        const QFileInfo fi(url.toLocalFile());
        if (fi.suffix() != QLatin1String(library::kSymbolExtension)
            && fi.suffix() != QLatin1String(io::kTemplateExtension))
            continue;
        const QString to = QDir(computerDir()).filePath(fi.fileName());
        if (!QFileInfo::exists(to))
            QFile::copy(fi.absoluteFilePath(), to);
    }
    showTab(QStringLiteral("computer"));
}

WP_REGISTER_PANEL({ "library", QT_TRANSLATE_NOOP("wp::Panels", "Library"), Qt::RightDockWidgetArea,
    false, 40, "right-bottom", [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new LibraryPanel(ctx.doc, parent);
    } })

} // namespace wp
