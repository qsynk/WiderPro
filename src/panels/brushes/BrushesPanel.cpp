#include "panels/brushes/BrushesPanel.h"

#include "app/Theme.h"
#include "core/BrushLibrary.h"
#include "panels/brushes/BrushListModel.h"
#include "panels/brushes/BrushSettingsDialog.h"
#include "tools/ToolManager.h"

#include <QButtonGroup>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QCoreApplication>
#include <QInputDialog>
#include <QLabel>
#include <QListView>
#include <QMenu>
#include <QMainWindow>
#include <QMessageBox>
#include <QPainter>
#include <QResizeEvent>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QVBoxLayout>

namespace wp {

namespace {

    constexpr int kRowHeight = 46;

    class BrushDelegate : public QStyledItemDelegate {
    public:
        using QStyledItemDelegate::QStyledItemDelegate;

        QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
        {
            return { 100, kRowHeight };
        }

        void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &idx) const override
        {
            const ThemeColors &c = Theme::colors();
            const QRect r = opt.rect.adjusted(2, 1, -2, -1);
            const bool current = idx.data(BrushListModel::CurrentRole).toBool();
            const bool selected = opt.state & QStyle::State_Selected;
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            QColor bg = c.base;
            if (current)
                bg = c.accent.darker(190);
            else if (selected)
                bg = c.panelAlt.lighter(125);
            else if (opt.state & QStyle::State_MouseOver)
                bg = c.panelAlt;
            p->setPen(current ? QPen(c.accent, 1.5) : QPen(c.border, 1));
            p->setBrush(bg);
            p->drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);

            const QPixmap pm = idx.data(BrushListModel::PreviewRole).value<QPixmap>();
            if (!pm.isNull())
                p->drawPixmap(r.left() + 4, r.top() + (r.height() - pm.height() / pm.devicePixelRatio()) / 2.0, pm);

            QString name = idx.data(Qt::DisplayRole).toString();
            if (idx.data(BrushListModel::ModifiedRole).toBool())
                name += QStringLiteral(" *");
            QFont f = p->font();
            f.setBold(current);
            p->setFont(f);
            const QRect textRect = r.adjusted(6, 0, -8, 0);
            const QFontMetrics fm(f);
            const int w = fm.horizontalAdvance(name) + 12;
            // A soft backing so the name stays readable over the stroke.
            QRect nameBox(textRect.right() - w, r.top() + 4, w, r.height() - 8);
            QColor back = bg;
            back.setAlpha(200);
            p->setPen(Qt::NoPen);
            p->setBrush(back);
            p->drawRoundedRect(nameBox, 3, 3);
            p->setPen(current ? c.accentText : c.text);
            p->drawText(textRect, Qt::AlignRight | Qt::AlignVCenter,
                fm.elidedText(name, Qt::ElideRight, textRect.width()));
            p->restore();
        }
    };

    QToolButton *footerButton(QWidget *parent, const QString &icon, const QString &tip)
    {
        auto *b = new QToolButton(parent);
        b->setAutoRaise(true);
        b->setProperty("iconName", icon);
        b->setIcon(wp::icon(icon));
        b->setIconSize({ 18, 18 });
        b->setFixedSize(28, 28);
        b->setToolTip(tip);
        return b;
    }

} // namespace

BrushesPanel::BrushesPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
{
    auto *lib = BrushLibrary::instance();
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(4, 4, 4, 4);
    root->setSpacing(4);

    m_groupHost = new QWidget(this);
    m_groupRow = new QHBoxLayout(m_groupHost);
    m_groupRow->setContentsMargins(0, 0, 0, 0);
    m_groupRow->setSpacing(2);
    root->addWidget(m_groupHost);
    m_groupName = new QLabel(this);
    m_groupName->setStyleSheet(QStringLiteral("font-weight: 600;"));
    root->addWidget(m_groupName);

    m_model = new BrushListModel(this);
    m_view = new QListView(this);
    m_view->setModel(m_model);
    m_view->setItemDelegate(new BrushDelegate(m_view));
    m_view->setUniformItemSizes(true);
    m_view->setMouseTracking(true);
    m_view->setSelectionMode(QAbstractItemView::SingleSelection);
    m_view->setDragEnabled(true);
    m_view->setAcceptDrops(true);
    m_view->setDropIndicatorShown(true);
    m_view->setDragDropMode(QAbstractItemView::DragDrop);
    m_view->setDefaultDropAction(Qt::CopyAction);
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    m_view->setFrameShape(QFrame::NoFrame);
    m_view->viewport()->installEventFilter(this);
    m_view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    root->addWidget(m_view, 1);

    auto *footer = new QHBoxLayout;
    footer->setSpacing(0);
    m_new = footerButton(this, QStringLiteral("brushes/new"), tr("New brush (copy of the current one)"));
    m_duplicate = footerButton(this, QStringLiteral("brushes/duplicate"), tr("Duplicate"));
    m_delete = footerButton(this, QStringLiteral("brushes/delete"), tr("Delete"));
    m_reset = footerButton(this, QStringLiteral("brushes/reset"), tr("Reset to the built-in settings"));
    m_import = footerButton(this, QStringLiteral("brushes/import"), tr("Import..."));
    m_export = footerButton(this, QStringLiteral("brushes/export"), tr("Export..."));
    m_settings = footerButton(this, QStringLiteral("brushes/settings"), tr("Brush settings..."));
    for (auto *b : { m_new, m_duplicate, m_delete, m_reset })
        footer->addWidget(b);
    footer->addStretch();
    for (auto *b : { m_import, m_export, m_settings })
        footer->addWidget(b);
    root->addLayout(footer);

    connect(m_new, &QToolButton::clicked, this, [this] { newPreset(); });
    connect(m_duplicate, &QToolButton::clicked, this, [this] { duplicateSelected(); });
    connect(m_delete, &QToolButton::clicked, this, [this] { deleteSelected(); });
    connect(m_reset, &QToolButton::clicked, this, [this] { resetSelected(); });
    connect(m_import, &QToolButton::clicked, this, [this] { doImport(); });
    connect(m_export, &QToolButton::clicked, this, [this] { doExport(); });
    connect(m_settings, &QToolButton::clicked, this, [this] { openSettings(); });

    connect(m_view, &QListView::clicked, this,
        [this](const QModelIndex &i) { activatePreset(m_model->idAt(i.row())); });
    connect(m_view, &QListView::doubleClicked, this, [this](const QModelIndex &i) {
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
        if (tool != BrushListModel::toolIdForGroup(m_group))
            return;
        selectId(id);
    });
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this] {
        rebuildGroups();
        for (auto *b : { m_new, m_duplicate, m_delete, m_reset, m_import, m_export, m_settings })
            b->setIcon(wp::icon(b->property("iconName").toString()));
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
}

void BrushesPanel::rebuildGroups()
{
    while (QLayoutItem *item = m_groupRow->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    // The previous group's buttons are gone; drop their button group too (it is parented to the
    // host and would otherwise pile up on every rebuild).
    qDeleteAll(m_groupHost->findChildren<QButtonGroup *>(QString(), Qt::FindDirectChildrenOnly));
    auto *bg = new QButtonGroup(m_groupHost);
    bg->setExclusive(true);
    for (const BrushGroup &g : BrushLibrary::instance()->groups()) {
        auto *b = new QToolButton(m_groupHost);
        b->setAutoRaise(true);
        b->setCheckable(true);
        b->setIcon(icon(g.icon));
        b->setIconSize({ 18, 18 });
        b->setFixedSize(30, 30);
        b->setToolTip(g.name);
        b->setProperty("groupId", g.id);
        b->setChecked(g.id == m_group);
        bg->addButton(b);
        connect(b, &QToolButton::clicked, this, [this, id = g.id] { setGroup(id); });
        m_groupRow->addWidget(b);
    }
    m_groupRow->addStretch();
}

void BrushesPanel::setGroup(const QString &group)
{
    m_group = group;
    m_model->setGroup(group);
    for (auto *b : m_groupHost->findChildren<QToolButton *>())
        b->setChecked(b->property("groupId").toString() == group);
    for (const BrushGroup &g : BrushLibrary::instance()->groups())
        if (g.id == group)
            m_groupName->setText(g.name);
    const int row = m_model->currentRow();
    if (row >= 0)
        m_view->setCurrentIndex(m_model->index(row));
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
    lib->setCurrentPresetId(toolId, id);
    if (m_ctx.tools)
        m_ctx.tools->setCurrentTool(toolId);
    updateButtons();
}

void BrushesPanel::updateButtons()
{
    auto *lib = BrushLibrary::instance();
    const BrushPreset *p = lib->preset(selectedId());
    m_delete->setEnabled(p && !p->builtin);
    m_reset->setEnabled(p && lib->isModifiedBuiltin(p->id));
    m_duplicate->setEnabled(p);
    m_export->setEnabled(p);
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
    if (!all.isEmpty()) {
        if (const BrushPreset *p = BrushLibrary::instance()->preset(all.first())) {
            setGroup(p->group);
            selectId(all.first());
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
    openBrushSettings(m_ctx.window ? static_cast<QWidget *>(m_ctx.window) : window(), selectedId());
}

void BrushesPanel::showContextMenu(const QPoint &pos)
{
    const QModelIndex idx = m_view->indexAt(pos);
    if (idx.isValid())
        m_view->setCurrentIndex(idx);
    auto *lib = BrushLibrary::instance();
    const BrushPreset *p = lib->preset(selectedId());
    // Snapshot: the menu's event loop can outlive the preset (library reload/import).
    const QString pName = p ? p->name : QString();
    const QString pId = p ? p->id : QString();
    const bool pBuiltin = p ? p->builtin : false;
    const bool pModified = p ? lib->isModifiedBuiltin(p->id) : false;
    QMenu menu(this);
    if (p) {
        menu.addAction(tr("Use this brush"), this, [this] { activatePreset(selectedId()); });
        menu.addAction(tr("Brush settings..."), this, [this] { openSettings(); });
        menu.addSeparator();
        menu.addAction(tr("New"), this, [this] { newPreset(); });
        menu.addAction(tr("Duplicate"), this, [this] { duplicateSelected(); });
        auto *ren = menu.addAction(tr("Rename..."), this, [this, pName] {
            bool ok = false;
            const QString n = QInputDialog::getText(
                this, tr("Rename brush"), tr("Name:"), QLineEdit::Normal, pName, &ok);
            if (ok)
                renameSelected(n);
        });
        ren->setEnabled(!pBuiltin);
        auto *del = menu.addAction(tr("Delete"), this, [this] { deleteSelected(); });
        del->setEnabled(!pBuiltin);
        auto *rs = menu.addAction(tr("Reset"), this, [this] { resetSelected(); });
        rs->setEnabled(pModified);
        menu.addSeparator();
        menu.addAction(tr("Export..."), this, [this] { doExport(); });
    }
    menu.addAction(tr("Import..."), this, [this] { doImport(); });
    menu.exec(m_view->viewport()->mapToGlobal(pos));
}

bool BrushesPanel::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_view->viewport() && event->type() == QEvent::Resize)
        updatePreviewSize();
    return QWidget::eventFilter(watched, event);
}

void BrushesPanel::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    updatePreviewSize();
}

void BrushesPanel::updatePreviewSize()
{
    const int w = qMax(60, m_view->viewport()->width() - 12);
    m_model->setPreviewSize({ w, kRowHeight - 10 }, devicePixelRatioF());
}

// Left of the canvas, next to the tool rail, like Clip Studio's Sub Tool palette.
WP_REGISTER_PANEL({ "brushes", QT_TRANSLATE_NOOP("wp::Panels", "Brushes"), Qt::LeftDockWidgetArea,
    false, 10, "left-tools",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * { return new BrushesPanel(ctx, parent); } })

} // namespace wp
