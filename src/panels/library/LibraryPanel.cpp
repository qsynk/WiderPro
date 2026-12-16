// Library: browse, save and insert layer templates (*.wptl).

#include "widgets/KeyUtil.h"
#include "app/Preferences.h"
#include "app/Theme.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "panels/PanelRegistry.h"
#include "panels/library/LibraryOps.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QMimeData>
#include <QPixmap>
#include <QPointer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace wp {

namespace {
constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kIsDirRole = Qt::UserRole + 2;
const QSize kThumb(96, 72);

class LibraryList : public QListWidget {
public:
    using QListWidget::QListWidget;

protected:
    bool event(QEvent *e) override
    {
        // Keep Return/Enter for "insert into scene" instead of the global Play shortcut.
        if (e->type() == QEvent::ShortcutOverride) {
            const auto *ke = static_cast<QKeyEvent *>(e);
            if (isPlainKey(ke) && (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter)) {
                e->accept();
                return true;
            }
        }
        return QListWidget::event(e);
    }
    QMimeData *mimeData(const QList<QListWidgetItem *> &items) const override
    {
        auto *m = new QMimeData;
        QList<QUrl> urls;
        for (auto *it : items)
            if (!it->data(kIsDirRole).toBool())
                urls << QUrl::fromLocalFile(it->data(kPathRole).toString());
        m->setUrls(urls);
        return m;
    }
};
} // namespace

class LibraryPanel : public QWidget {
    Q_OBJECT

public:
    LibraryPanel(const AppContext &ctx, QWidget *parent)
        : QWidget(parent)
        , m_doc(ctx.doc)
    {
        auto *v = new QVBoxLayout(this);
        v->setContentsMargins(6, 6, 6, 6);
        v->setSpacing(4);

        auto *bar = new QHBoxLayout;
        bar->setSpacing(2);
        m_add = button(QStringLiteral("actions/layer-add"), tr("Add current layer to library"));
        m_insert = button(QStringLiteral("actions/import"), tr("Insert into scene"));
        m_folder = button(QStringLiteral("actions/folder"), tr("New folder"));
        m_rename = button(QStringLiteral("actions/settings"), tr("Rename"));
        m_delete = button(QStringLiteral("actions/delete"), tr("Delete"));
        m_reveal = button(QStringLiteral("actions/search"), tr("Show in file manager"));
        m_change = button(QStringLiteral("actions/library"), tr("Change library folder..."));
        for (auto *b : { m_add, m_insert, m_folder, m_rename, m_delete, m_reveal, m_change })
            bar->addWidget(b);
        bar->addStretch();
        v->addLayout(bar);

        m_crumbs = new QHBoxLayout;
        m_crumbs->setSpacing(0);
        v->addLayout(m_crumbs);

        m_list = new LibraryList(this);
        m_list->setViewMode(QListView::IconMode);
        m_list->setIconSize(kThumb);
        m_list->setResizeMode(QListView::Adjust);
        m_list->setMovement(QListView::Static);
        m_list->setWordWrap(true);
        m_list->setSpacing(4);
        m_list->setUniformItemSizes(true);
        m_list->setGridSize(QSize(kThumb.width() + 16, kThumb.height() + 36));
        m_list->setSelectionMode(QAbstractItemView::SingleSelection);
        m_list->setDragEnabled(true);
        m_list->setFrameShape(QFrame::NoFrame);
        v->addWidget(m_list, 1);

        m_empty = new QLabel(tr("The library is empty.\nSelect a layer and use \"Add current layer\"."), this);
        m_empty->setAlignment(Qt::AlignCenter);
        m_empty->setProperty("dim", true);
        m_empty->setWordWrap(true);
        v->addWidget(m_empty);

        m_watcher = new QFileSystemWatcher(this);
        connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, [this]() { refresh(); });
        connect(Preferences::instance(), &Preferences::changed, this, [this](const QString &key) {
            if (key.contains(QStringLiteral("library"))) {
                m_dir.clear();
                refresh();
            }
        });
        connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) { activate(it); });
        connect(m_list, &QListWidget::itemSelectionChanged, this, [this]() { updateButtons(); });
        connect(m_add, &QToolButton::clicked, this, &LibraryPanel::addCurrentLayer);
        connect(m_insert, &QToolButton::clicked, this, [this]() { activate(m_list->currentItem()); });
        connect(m_folder, &QToolButton::clicked, this, &LibraryPanel::newFolder);
        connect(m_rename, &QToolButton::clicked, this, &LibraryPanel::renameItem);
        connect(m_delete, &QToolButton::clicked, this, &LibraryPanel::deleteItem);
        connect(m_reveal, &QToolButton::clicked, this, [this]() {
            QDesktopServices::openUrl(QUrl::fromLocalFile(m_dir));
        });
        connect(m_change, &QToolButton::clicked, this, &LibraryPanel::changeFolder);
        if (m_doc) {
            connect(m_doc, &Document::documentReset, this, [this]() { updateButtons(); });
            connect(m_doc, &Document::currentLayerChanged, this, [this]() { updateButtons(); });
        }
        connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this]() { retheme(); });
        refresh();
    }

protected:
    void showEvent(QShowEvent *e) override
    {
        QWidget::showEvent(e);
        refresh();
    }

    void keyPressEvent(QKeyEvent *e) override
    {
        if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter)
            activate(m_list->currentItem());
        else
            QWidget::keyPressEvent(e);
    }

private:
    QToolButton *button(const QString &iconName, const QString &tip)
    {
        auto *b = new QToolButton(this);
        b->setIcon(icon(iconName));
        b->setToolTip(tip);
        b->setAutoRaise(true);
        b->setProperty("iconName", iconName);
        return b;
    }

    void retheme()
    {
        for (auto *b : { m_add, m_insert, m_folder, m_rename, m_delete, m_reveal, m_change })
            b->setIcon(icon(b->property("iconName").toString()));
    }

    QString rootDir() const { return library::ensureLibraryFolder(); }

    void refresh()
    {
        const QString root = rootDir();
        if (m_dir.isEmpty() || !QDir(m_dir).exists() || !m_dir.startsWith(root))
            m_dir = root;
        if (!m_watcher->directories().isEmpty())
            m_watcher->removePaths(m_watcher->directories());
        m_watcher->addPath(m_dir);

        const QString keep = m_list->currentItem() ? m_list->currentItem()->data(kPathRole).toString() : QString();
        m_list->clear();
        const QDir dir(m_dir);
        const QIcon folderIcon = icon(QStringLiteral("actions/folder"));
        for (const QFileInfo &fi : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase)) {
            auto *it = new QListWidgetItem(folderIcon, fi.fileName(), m_list);
            it->setData(kPathRole, fi.absoluteFilePath());
            it->setData(kIsDirRole, true);
        }
        const QStringList filter { QStringLiteral("*.") + QLatin1String(io::kTemplateExtension) };
        int count = 0;
        for (const QFileInfo &fi : dir.entryInfoList(filter, QDir::Files, QDir::Name | QDir::IgnoreCase)) {
            auto *it = new QListWidgetItem(fi.completeBaseName(), m_list);
            const QImage img = library::templateThumbnail(fi.absoluteFilePath(), kThumb * 2);
            if (!img.isNull())
                it->setIcon(QIcon(QPixmap::fromImage(img)));
            else
                it->setIcon(icon(QStringLiteral("actions/layer-drawing")));
            it->setData(kPathRole, fi.absoluteFilePath());
            it->setData(kIsDirRole, false);
            it->setToolTip(fi.fileName());
            ++count;
        }
        for (int i = 0; i < m_list->count(); ++i)
            if (m_list->item(i)->data(kPathRole).toString() == keep)
                m_list->setCurrentRow(i);
        m_empty->setVisible(m_list->count() == 0);
        m_list->setVisible(m_list->count() > 0);
        Q_UNUSED(count);
        rebuildCrumbs();
        updateButtons();
    }

    void rebuildCrumbs()
    {
        while (QLayoutItem *it = m_crumbs->takeAt(0)) {
            // rebuildCrumbs() runs from a crumb's own clicked(): never delete it synchronously.
            if (QWidget *w = it->widget()) {
                w->hide();
                w->deleteLater();
            }
            delete it;
        }
        const QString root = rootDir();
        QStringList parts;
        if (m_dir.size() > root.size())
            parts = m_dir.mid(root.size()).split(QLatin1Char('/'), Qt::SkipEmptyParts);
        QString path = root;
        auto addCrumb = [this](const QString &text, const QString &target) {
            auto *b = new QToolButton(this);
            b->setText(text);
            b->setAutoRaise(true);
            connect(b, &QToolButton::clicked, this, [this, target]() {
                m_dir = target;
                refresh();
            });
            m_crumbs->addWidget(b);
        };
        addCrumb(tr("Library"), root);
        for (const QString &p : parts) {
            path += QLatin1Char('/') + p;
            auto *sep = new QLabel(QStringLiteral("/"), this);
            sep->setProperty("dim", true);
            m_crumbs->addWidget(sep);
            addCrumb(p, path);
        }
        m_crumbs->addStretch();
    }

    void updateButtons()
    {
        QListWidgetItem *it = m_list->currentItem();
        const bool has = it != nullptr;
        const bool isDir = has && it->data(kIsDirRole).toBool();
        QString why;
        m_add->setEnabled(m_doc && m_doc->currentLayer());
        m_insert->setEnabled(m_doc && has && !isDir);
        m_rename->setEnabled(has);
        m_delete->setEnabled(has);
    }

    void activate(QListWidgetItem *it)
    {
        if (!it)
            return;
        const QString path = it->data(kPathRole).toString();
        if (it->data(kIsDirRole).toBool()) {
            m_dir = path;
            refresh();
            return;
        }
        if (!m_doc)
            return;
        QString err;
        if (!library::insertTemplate(m_doc, path, &err))
            QMessageBox::warning(this, tr("Library"), err.isEmpty() ? tr("Could not insert the template.") : err);
    }

    void addCurrentLayer()
    {
        Layer *l = m_doc ? m_doc->currentLayer() : nullptr;
        if (!l) {
            QMessageBox::information(this, tr("Library"), tr("Select a layer first."));
            return;
        }
        bool ok = false;
        const QString name = QInputDialog::getText(
            this, tr("Add to Library"), tr("Name:"), QLineEdit::Normal, l->name, &ok);
        if (!ok || name.trimmed().isEmpty())
            return;
        // The layer may have been deleted while the modal dialog ran.
        if (!m_doc || m_doc->currentLayer() != l)
            return;
        const QString dirNow = m_dir;
        const QString target = QDir(dirNow).filePath(
            library::sanitizedFileName(name) + QLatin1Char('.') + QLatin1String(io::kTemplateExtension));
        if (QFileInfo::exists(target)
            && QMessageBox::question(this, tr("Library"), tr("\"%1\" already exists. Replace it?").arg(name))
                != QMessageBox::Yes)
            return;
        if (!m_doc || m_doc->currentLayer() != l)
            return;
        QString err;
        if (library::saveLayerToLibrary(m_doc, *l, dirNow, name, &err).isEmpty())
            QMessageBox::warning(this, tr("Library"), err);
        refresh();
    }

    void newFolder()
    {
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("New Folder"), tr("Name:"), QLineEdit::Normal, {}, &ok);
        const QString clean = library::sanitizedFileName(name);
        if (!ok || clean.isEmpty())
            return;
        if (!QDir(m_dir).mkpath(clean))
            QMessageBox::warning(this, tr("Library"), tr("Could not create the folder."));
        refresh();
    }

    void renameItem()
    {
        QListWidgetItem *it = m_list->currentItem();
        if (!it)
            return;
        // Copy out of the item: the list can be cleared (file watcher) while the dialog runs.
        const QFileInfo fi(it->data(kPathRole).toString());
        const bool isDir = it->data(kIsDirRole).toBool();
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("Rename"), tr("Name:"), QLineEdit::Normal,
            isDir ? fi.fileName() : fi.completeBaseName(), &ok);
        const QString clean = library::sanitizedFileName(name);
        if (!ok || clean.isEmpty())
            return;
        if (isDir) {
            QDir(fi.absolutePath()).rename(fi.fileName(), clean);
        } else {
            const QString ext = QLatin1Char('.') + fi.suffix();
            QFile::rename(fi.absoluteFilePath(), fi.dir().filePath(clean + ext));
            const QString thumb = library::thumbnailPath(fi.absoluteFilePath());
            if (QFile::exists(thumb))
                QFile::rename(thumb, fi.dir().filePath(clean + QStringLiteral(".png")));
        }
        refresh();
    }

    void deleteItem()
    {
        QListWidgetItem *it = m_list->currentItem();
        if (!it)
            return;
        const QFileInfo fi(it->data(kPathRole).toString());
        const bool isDir = it->data(kIsDirRole).toBool();
        if (QMessageBox::question(this, tr("Delete"), tr("Move \"%1\" to the trash?").arg(fi.fileName()))
            != QMessageBox::Yes)
            return;
        if (isDir) {
            QFile::moveToTrash(fi.absoluteFilePath());
        } else {
            QFile::moveToTrash(fi.absoluteFilePath());
            QFile::remove(library::thumbnailPath(fi.absoluteFilePath()));
        }
        refresh();
    }

    void changeFolder()
    {
        const QString dir = QFileDialog::getExistingDirectory(this, tr("Library Folder"), rootDir());
        if (dir.isEmpty())
            return;
        Preferences::instance()->setLibraryFolder(dir);
        m_dir.clear();
        refresh();
    }

    QPointer<Document> m_doc;
    QString m_dir;
    QToolButton *m_add, *m_insert, *m_folder, *m_rename, *m_delete, *m_reveal, *m_change;
    QHBoxLayout *m_crumbs;
    QListWidget *m_list;
    QLabel *m_empty;
    QFileSystemWatcher *m_watcher;
};

WP_REGISTER_PANEL({ "library", QT_TRANSLATE_NOOP("wp::Panels", "Library"), Qt::RightDockWidgetArea,
    false, 40, "right-bottom", [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new LibraryPanel(ctx, parent);
    } })

} // namespace wp

#include "LibraryPanel.moc"
