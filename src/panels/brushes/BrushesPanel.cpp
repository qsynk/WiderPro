#include "panels/brushes/BrushesPanel.h"

#include "app/Preferences.h"
#include "app/Theme.h"
#include "core/BrushLibrary.h"
#include "panels/brushes/BrushListModel.h"
#include "panels/brushes/BrushStudio.h"
#include "tools/ToolManager.h"
#include "widgets/kit/Panel.h"

#include <QFileDialog>
#include <QCoreApplication>
#include <QInputDialog>
#include <QListView>
#include <QMenu>
#include <QMouseEvent>
#include <QTimerEvent>
#include <QMainWindow>
#include <QMessageBox>
#include <QPainter>
#include <QScrollBar>
#include <QResizeEvent>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>

namespace wp {

namespace {

    const char *const kGridKey = "brushes/grid";

    int listRow() { return kit::px(kit::touch() ? 48 : 40); }
    // The width tiles can use: the list keeps room for its scroll bar.
    int tileSpace(const QListView *view)
    {
        return view->viewport()->width() - view->verticalScrollBar()->sizeHint().width();
    }
    QSize tile(int viewWidth)
    {
        // As many columns as fit, filling the width.
        // The list wraps unless a pixel is left over.
        const int columns = std::max(1, (viewWidth - 1) / kit::px(76));
        return QSize((viewWidth - 1) / columns, kit::px(68));
    }

    // A preset as a row, its stroke with the name over the end, or as a tile
    // with the name below.
    class BrushDelegate : public QStyledItemDelegate {
    public:
        BrushDelegate(QListView *view)
            : QStyledItemDelegate(view)
            , m_view(view)
        {
        }

        QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
        {
            return grid() ? tile(tileSpace(m_view)) : QSize(100, listRow());
        }

        void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &idx) const override
        {
            const bool current = idx.data(BrushListModel::CurrentRole).toBool();
            const QRectF r = QRectF(opt.rect).adjusted(2, 1, -2, -1);
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            kit::drawRow(*p, r, current, opt.state & QStyle::State_MouseOver);
            const QPixmap pm = idx.data(BrushListModel::PreviewRole).value<QPixmap>();
            QSizeF size = pm.deviceIndependentSize();
            // A picture made for another size may still be there for a moment:
            // it is made to fit, and nothing is painted outside the row.
            p->setClipRect(opt.rect);
            if (size.width() > r.width() - 8)
                size *= (r.width() - 8) / size.width();
            const QString name = idx.data(Qt::DisplayRole).toString();
            const double line = p->fontMetrics().height();
            if (grid()) {
                const QRectF above = r.adjusted(4, 4, -4, -line - 4);
                p->drawPixmap(QRectF(QPointF(above.center().x() - size.width() / 2,
                                         above.center().y() - size.height() / 2),
                                  size),
                    pm, pm.rect());
                kit::drawLabel(*p, QRectF(r.left() + 3, r.bottom() - line - 3, r.width() - 6, line), name,
                    kit::rowText(current), Qt::AlignCenter);
            } else {
                p->drawPixmap(QRectF(QPointF(r.left() + 6, r.center().y() - size.height() / 2), size), pm,
                    pm.rect());
                const double w
                    = std::min(p->fontMetrics().horizontalAdvance(name) + 2.0, r.width() - kit::px(20));
                const QRectF where(r.right() - w - kit::px(8), r.top(), w, r.height());
                // The stroke fades out behind the name.
                QColor back = current ? kit::selected()
                    : opt.state & QStyle::State_MouseOver ? kit::hover()
                                                          : kit::card();
                QLinearGradient fade(where.left() - kit::px(26), 0, where.left(), 0);
                QColor clear = back;
                clear.setAlpha(0);
                fade.setColorAt(0, clear);
                fade.setColorAt(1, back);
                p->fillRect(QRectF(QPointF(where.left() - kit::px(26), r.top() + 3),
                                QPointF(r.right() - kit::px(4), r.bottom() - 3)),
                    fade);
                kit::drawLabel(*p, where, name, kit::rowText(current), Qt::AlignRight | Qt::AlignVCenter);
            }
            if (idx.data(BrushListModel::ModifiedRole).toBool()) {
                // Changed by the user: it can be reset.
                p->setPen(Qt::NoPen);
                p->setBrush(Theme::colors().accent);
                p->drawEllipse(QPointF(r.right() - kit::px(6), r.top() + kit::px(6)), kit::px(2.5),
                    kit::px(2.5));
            }
            p->restore();
        }

    private:
        bool grid() const { return m_view->viewMode() == QListView::IconMode; }
        QListView *m_view;
    };

} // namespace

BrushesPanel::BrushesPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
{
    auto *lib = BrushLibrary::instance();
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_bar = new kit::PanelBar(this);
    m_new = m_bar->add(QStringLiteral("brushes/new"), tr("New brush, starting as a copy of this one"),
        [this] {
            const QString id = newPreset();
            if (!id.isEmpty())
                openBrushStudio(m_ctx.window ? static_cast<QWidget *>(m_ctx.window) : window(), id,
                    m_ctx.doc, true);
        });
    m_settings = m_bar->add(
        QStringLiteral("brushes/settings"), tr("Open the brush studio"), [this] { openSettings(); });
    m_reset = m_bar->add(QStringLiteral("brushes/reset"), tr("Reset to the built-in settings"),
        [this] { resetSelected(); });
    m_grid = m_bar->addRight(QStringLiteral("actions/grid"), tr("Tiles or rows"));
    m_grid->setCheckable(true);
    connect(m_grid, &QToolButton::toggled, this, [this](bool on) {
        Preferences::instance()->setValue(QLatin1String(kGridKey), on);
        setGrid(on);
    });
    m_more = m_bar->addRight(QStringLiteral("actions/more"), tr("Import, export and more"),
        [this] { showMenu(m_more->mapToGlobal(QPoint(0, m_more->height()))); });
    m_bar->addSearch(tr("Find a brush"), [this](const QString &t) {
        m_model->setFilter(t);
        m_chips->setVisible(t.isEmpty());
        const int row = m_model->currentRow();
        if (row >= 0)
            m_view->setCurrentIndex(m_model->index(row));
        updateButtons();
    });
    root->addWidget(m_bar);

    m_chips = new kit::Chips(this);
    m_chips->setFoldable(true, Preferences::instance()->value("brushes/allGroups", false).toBool());
    connect(m_chips, &kit::Chips::unfolded, this,
        [](bool on) { Preferences::instance()->setValue(QStringLiteral("brushes/allGroups"), on); });
    connect(m_chips, &kit::Chips::picked, this, [this](const QString &id) { setGroup(id); });
    connect(m_chips, &kit::Chips::menuRequested, this, [this](const QString &id, const QPoint &global) {
        std::unique_ptr<QMenu> menu(groupMenu(id));
        menu->exec(global);
    });
    root->addWidget(m_chips);

    m_model = new BrushListModel(this);
    m_view = new QListView(this);
    m_view->setModel(m_model);
    m_view->setItemDelegate(new BrushDelegate(m_view));
    m_view->setUniformItemSizes(true);
    kit::makeFlat(m_view);
    m_view->setSelectionMode(QAbstractItemView::SingleSelection);
    m_view->setDragEnabled(true);
    m_view->setAcceptDrops(true);
    m_view->setDropIndicatorShown(true);
    m_view->setDragDropMode(QAbstractItemView::DragDrop);
    m_view->setDefaultDropAction(Qt::CopyAction);
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    m_view->viewport()->installEventFilter(this);
    m_view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    root->addWidget(m_view, 1);

    connect(m_view, &QListView::clicked, this,
        [this](const QModelIndex &i) { activatePreset(m_model->idAt(i.row())); });
    connect(m_view, &QListView::doubleClicked, this, [this](const QModelIndex &i) {
        killTimer(m_holdTimer);
        m_holdTimer = 0;
        activatePreset(m_model->idAt(i.row()));
        openSettings();
    });
    connect(m_view, &QWidget::customContextMenuRequested, this, &BrushesPanel::showContextMenu);
    connect(m_view->selectionModel(), &QItemSelectionModel::currentChanged, this,
        [this] { updateButtons(); });

    connect(lib, &BrushLibrary::presetsChanged, this, [this] {
        rebuildGroups();
        updateButtons();
    });
    connect(lib, &BrushLibrary::presetChanged, this, [this] { updateButtons(); });
    connect(lib, &BrushLibrary::currentPresetChanged, this, [this](const QString &tool, const QString &id) {
        // Another list keeps its place; the brush in it is marked by itself.
        if (tool == BrushListModel::toolIdForGroup(m_group) && m_model->rowOfId(id) >= 0)
            selectId(id);
    });

    // Start on the group of the preset the brush tool uses.
    QString start;
    if (const BrushPreset *p = lib->preset(lib->currentPresetId(
            QStringLiteral("brush"), QString::fromLatin1(brushgroup::Pen))))
        start = p->group;
    if (start.isEmpty() && !lib->groups().isEmpty())
        start = lib->groups().first().id;
    m_group = start;
    rebuildGroups();
    setGroup(start);
    const bool grid = Preferences::instance()->value(QLatin1String(kGridKey), false).toBool();
    m_grid->setChecked(grid);
    setGrid(grid);
}

void BrushesPanel::setGrid(bool on)
{
    m_view->setViewMode(on ? QListView::IconMode : QListView::ListMode);
    // Icon mode changes these for its free placement of icons.
    m_view->setMovement(QListView::Snap);
    m_view->setResizeMode(QListView::Adjust);
    m_view->setDragEnabled(true);
    m_view->setAcceptDrops(true);
    m_view->setDragDropMode(QAbstractItemView::DragDrop);
    m_view->setSpacing(0);
    updatePreviewSize();
    m_view->doItemsLayout();
}

void BrushesPanel::rebuildGroups()
{
    QVector<kit::Chips::Item> items { { BrushListModel::allGroup(), tr("All"), {} },
        { BrushListModel::recentGroup(), tr("Recent"), {} },
        { BrushListModel::favouriteGroup(), tr("Favourites"), {} } };
    for (const BrushGroup &g : BrushLibrary::instance()->groups())
        items.push_back({ g.id, g.name, {} });
    m_chips->setItems(items);
    const bool gone = std::none_of(items.begin(), items.end(), [this](const auto &i) { return i.id == m_group; });
    if (gone && !items.isEmpty()) {
        m_group = items.first().id;
        m_model->setGroup(m_group);
    }
    m_chips->setCurrent(m_group);
}

void BrushesPanel::setGroup(const QString &group)
{
    m_group = group;
    m_model->setGroup(group);
    m_chips->setCurrent(group);
    const int row = m_model->currentRow();
    if (row >= 0) {
        m_view->setCurrentIndex(m_model->index(row));
        m_view->scrollTo(m_model->index(row));
    }
    updateButtons();
}

QString BrushesPanel::selectedId() const
{
    return m_model->idAt(m_view->currentIndex().row());
}

void BrushesPanel::selectId(const QString &id)
{
    const int row = m_model->rowOfId(id);
    if (row >= 0) {
        m_view->setCurrentIndex(m_model->index(row));
        m_view->scrollTo(m_model->index(row));
    }
}

void BrushesPanel::activatePreset(const QString &id)
{
    auto *lib = BrushLibrary::instance();
    const BrushPreset *p = lib->preset(id);
    if (!p)
        return;
    const QString toolId = BrushListModel::toolIdForGroup(p->group);
    BrushListModel::rememberUse(id);
    lib->setCurrentPresetId(toolId, id);
    if (m_ctx.tools)
        m_ctx.tools->setCurrentTool(toolId);
    updateButtons();
}

void BrushesPanel::updateButtons()
{
    auto *lib = BrushLibrary::instance();
    const BrushPreset *p = lib->preset(selectedId());
    m_reset->setEnabled(p && lib->isModifiedBuiltin(p->id));
    m_settings->setEnabled(p);
    m_new->setEnabled(p);
}

QString BrushesPanel::duplicateSelected(const QString &newName)
{
    auto *lib = BrushLibrary::instance();
    const BrushPreset *p = lib->preset(selectedId());
    if (!p)
        return {};
    const QString base = p->builtin
        ? QCoreApplication::translate("wp::Brush", p->name.toUtf8().constData())
        : p->name;
    const QString id = lib->addPreset(p->duplicate(newName.isEmpty() ? tr("%1 copy").arg(base) : newName));
    selectId(id);
    return id;
}

QString BrushesPanel::newPreset()
{
    const QString id = duplicateSelected(tr("New brush"));
    if (!id.isEmpty())
        activatePreset(id);
    return id;
}

bool BrushesPanel::deleteSelected(bool confirm)
{
    auto *lib = BrushLibrary::instance();
    const BrushPreset *p0 = lib->preset(selectedId());
    if (!p0 || p0->builtin)
        return false;
    // Copy what is needed: the preset may be removed while a modal loop runs.
    const QString pid = p0->id;
    const QString pname = p0->name;
    if (confirm
        && QMessageBox::question(this, tr("Delete brush"), tr("Delete \"%1\"?").arg(pname))
            != QMessageBox::Yes)
        return false;
    const BrushPreset *p = lib->preset(pid);
    if (!p || p->builtin)
        return false;
    const int row = m_model->rowOfId(pid);
    if (!lib->removePreset(pid))
        return false;
    const int n = m_model->rowCount();
    if (n > 0)
        m_view->setCurrentIndex(m_model->index(qMin(row, n - 1)));
    updateButtons();
    return true;
}

bool BrushesPanel::resetSelected()
{
    auto *lib = BrushLibrary::instance();
    const QString id = selectedId();
    if (id.isEmpty() || !lib->isModifiedBuiltin(id))
        return false;
    const bool ok = lib->resetPreset(id);
    selectId(id);
    return ok;
}

bool BrushesPanel::renameSelected(const QString &name)
{
    auto *lib = BrushLibrary::instance();
    const BrushPreset *p = lib->preset(selectedId());
    if (!p || p->builtin || name.trimmed().isEmpty())
        return false;
    BrushPreset copy = *p;
    copy.name = name.trimmed();
    return lib->updatePreset(copy);
}

QStringList BrushesPanel::importFiles(const QStringList &paths)
{
    QStringList all;
    QString error;
    for (const QString &path : paths) {
        QString err;
        all += BrushLibrary::instance()->importFile(path, &err);
        if (!err.isEmpty())
            error = err;
    }
    const QStringList notes = BrushLibrary::instance()->lastImportNotes();
    if (!all.isEmpty()) {
        if (const BrushPreset *p = BrushLibrary::instance()->preset(all.first())) {
            setGroup(p->group);
            selectId(all.first());
        }
        if (!notes.isEmpty() && isVisible()) {
            QMessageBox box(QMessageBox::Information, tr("Import brushes"),
                tr("%n brush(es) imported. Some things could not be taken over as they are.", "",
                    int(all.size())),
                QMessageBox::Ok, this);
            box.setInformativeText(notes.mid(0, 8).join(QStringLiteral("\n\n")));
            box.exec();
        }
    } else if (!error.isEmpty() && isVisible()) {
        QMessageBox::warning(this, tr("Import brushes"), error);
    }
    return all;
}

bool BrushesPanel::exportSelected(const QString &path)
{
    QString error;
    const bool ok = BrushLibrary::instance()->exportPreset(selectedId(), path, &error);
    if (!ok && isVisible())
        QMessageBox::warning(this, tr("Export brush"), error);
    return ok;
}

void BrushesPanel::doImport()
{
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Import brushes"), {},
        BrushLibrary::importFilters().join(QStringLiteral(";;")));
    if (!files.isEmpty())
        importFiles(files);
}

void BrushesPanel::doExport()
{
    const BrushPreset *p = BrushLibrary::instance()->preset(selectedId());
    if (!p)
        return;
    const QString path = QFileDialog::getSaveFileName(this, tr("Export brush"),
        p->name + QStringLiteral(".wpbrush"), tr("WiderPro brush (*.wpbrush)"));
    if (!path.isEmpty())
        exportSelected(path);
}

void BrushesPanel::openSettings()
{
    openBrushStudio(m_ctx.window ? static_cast<QWidget *>(m_ctx.window) : window(), selectedId(), m_ctx.doc);
}

void BrushesPanel::showContextMenu(const QPoint &pos)
{
    const QModelIndex idx = m_view->indexAt(pos);
    if (idx.isValid())
        m_view->setCurrentIndex(idx);
    showMenu(m_view->viewport()->mapToGlobal(pos));
}

void BrushesPanel::showMenu(const QPoint &global)
{
    std::unique_ptr<QMenu> menu(brushMenu());
    menu->exec(global);
}

QString BrushesPanel::askName(const QString &title, const QString &now)
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, title, tr("Name:"), QLineEdit::Normal, now, &ok);
    return ok ? name.trimmed() : QString();
}

bool BrushesPanel::moveSelectedTo(const QString &group)
{
    auto *lib = BrushLibrary::instance();
    const BrushPreset *p = lib->preset(selectedId());
    if (!p || group.isEmpty() || p->group == group)
        return false;
    BrushPreset moved = *p;
    moved.group = group;
    const QString id = moved.id;
    lib->updatePreset(moved);
    m_model->setGroup(m_group);
    selectId(id);
    return true;
}

QMenu *BrushesPanel::brushMenu()
{
    auto *lib = BrushLibrary::instance();
    const BrushPreset *p = lib->preset(selectedId());
    auto *menu = new QMenu(this);
    if (p) {
        // Copies: the menu's event loop can outlive the preset (a reload).
        const QString id = p->id, name = p->name, group = p->group;
        const bool builtin = p->builtin;
        menu->addAction(tr("Use this brush"), this, [this, id] { activatePreset(id); });
        menu->addAction(tr("Edit..."), this, [this] { openSettings(); });
        menu->addSeparator();
        menu->addAction(tr("Duplicate"), this, [this] { duplicateSelected(); });
        auto *rename = menu->addAction(tr("Rename..."), this, [this, name] {
            renameSelected(askName(tr("Rename brush"), name));
        });
        rename->setEnabled(!builtin);
        QMenu *move = menu->addMenu(tr("Move to group"));
        for (const BrushGroup &g : lib->groups()) {
            auto *a = move->addAction(g.name, this, [this, to = g.id] { moveSelectedTo(to); });
            a->setEnabled(g.id != group);
        }
        move->addSeparator();
        move->addAction(tr("New group..."), this, [this] {
            const QString to = BrushLibrary::instance()->addGroup(askName(tr("New group")));
            if (!to.isEmpty())
                moveSelectedTo(to);
        });
        auto *favourite = menu->addAction(tr("Favourite"), this, [this, id](bool on) {
            BrushListModel::setFavourite(id, on);
            if (m_group == BrushListModel::favouriteGroup())
                m_model->setGroup(m_group);
        });
        favourite->setCheckable(true);
        favourite->setChecked(BrushListModel::isFavourite(id));
        menu->addAction(tr("Share..."), this, [this] { doExport(); });
        menu->addSeparator();
        auto *reset = menu->addAction(tr("Reset"), this, [this] { resetSelected(); });
        reset->setEnabled(lib->isModifiedBuiltin(id));
        auto *remove = menu->addAction(tr("Delete"), this, [this] { deleteSelected(); });
        remove->setEnabled(!builtin);
    }
    menu->addAction(tr("Import..."), this, [this] { doImport(); });
    return menu;
}

QMenu *BrushesPanel::groupMenu(const QString &group)
{
    auto *lib = BrushLibrary::instance();
    auto *menu = new QMenu(this);
    menu->addAction(tr("New group..."), this, [this] {
        const QString id = BrushLibrary::instance()->addGroup(askName(tr("New group")));
        if (!id.isEmpty())
            setGroup(id);
    });
    const QVector<BrushGroup> groups = lib->groups();
    int at = -1;
    for (int i = 0; i < groups.size(); ++i)
        if (groups[i].id == group)
            at = i;
    if (at < 0)
        return menu;
    const QString name = groups[at].name;
    const bool own = lib->isUserGroup(group);
    auto *rename = menu->addAction(tr("Rename group..."), this, [this, group, name] {
        BrushLibrary::instance()->renameGroup(group, askName(tr("Rename group"), name));
    });
    rename->setEnabled(own);
    menu->addAction(tr("Move left"), this, [group, at] { BrushLibrary::instance()->moveGroup(group, at - 1); })
        ->setEnabled(at > 0);
    menu->addAction(tr("Move right"), this, [group, at] { BrushLibrary::instance()->moveGroup(group, at + 1); })
        ->setEnabled(at < groups.size() - 1);
    menu->addAction(tr("Share group..."), this, [this, group, name] {
        QStringList ids;
        for (const BrushPreset *p : BrushLibrary::instance()->presets(group))
            ids << p->id;
        const QString path = QFileDialog::getSaveFileName(this, tr("Share group"),
            name + QStringLiteral(".wpbrushset"), tr("WiderPro brush set (*.wpbrushset)"));
        QString error;
        if (!path.isEmpty() && !BrushLibrary::instance()->exportSet(ids, path, name, &error))
            QMessageBox::warning(this, tr("Share group"), error);
    })->setEnabled(!lib->presets(group).isEmpty());
    auto *remove = menu->addAction(tr("Delete group"), this, [group] { BrushLibrary::instance()->removeGroup(group); });
    remove->setEnabled(own);
    remove->setToolTip(tr("Its brushes move to Decoration"));
    menu->setToolTipsVisible(true);
    return menu;
}

void BrushesPanel::timerEvent(QTimerEvent *event)
{
    if (event->timerId() != m_holdTimer) {
        QWidget::timerEvent(event);
        return;
    }
    killTimer(m_holdTimer);
    m_holdTimer = 0;
    const QModelIndex idx = m_view->indexAt(m_pressAt.toPoint());
    if (!idx.isValid())
        return;
    m_held = true; // The release is not a click then
    showContextMenu(m_pressAt.toPoint());
}

bool BrushesPanel::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_view->viewport()) {
        // Holding the pen or a finger on a brush opens its menu.
        switch (event->type()) {
        case QEvent::Resize:
            updatePreviewSize();
            break;
        case QEvent::MouseButtonPress: {
            auto *m = static_cast<QMouseEvent *>(event);
            m_held = false;
            if (m->button() == Qt::LeftButton) {
                m_pressAt = m->position();
                killTimer(m_holdTimer);
                m_holdTimer = startTimer(550);
            }
            break;
        }
        case QEvent::MouseMove:
            if (m_holdTimer
                && (static_cast<QMouseEvent *>(event)->position() - m_pressAt).manhattanLength() > 10) {
                killTimer(m_holdTimer);
                m_holdTimer = 0;
            }
            break;
        case QEvent::MouseButtonRelease:
            killTimer(m_holdTimer);
            m_holdTimer = 0;
            if (m_held) {
                m_held = false;
                return true;
            }
            break;
        default:
            break;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void BrushesPanel::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    updatePreviewSize();
}

void BrushesPanel::updatePreviewSize()
{
    const int w = m_view->viewport()->width();
    if (m_view->viewMode() == QListView::IconMode) {
        const QSize t = tile(tileSpace(m_view));
        m_model->setPreviewSize({ std::max(30, t.width() - 14), t.height() - fontMetrics().height() - 14 },
            devicePixelRatioF());
    } else {
        m_model->setPreviewSize({ std::max(60, w - 16), listRow() - 8 }, devicePixelRatioF());
    }
    m_view->doItemsLayout();
}

WP_REGISTER_PANEL({ "brushes", QT_TRANSLATE_NOOP("wp::Panels", "Brushes"), Qt::LeftDockWidgetArea,
    false, 10, "left-tools",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * { return new BrushesPanel(ctx, parent); } })

} // namespace wp
