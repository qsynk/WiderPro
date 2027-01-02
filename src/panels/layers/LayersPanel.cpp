#include "panels/layers/LayersPanel.h"

#include "app/CommandRegistry.h"
#include "app/LayerOps.h"
#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "panels/layers/BlendChoice.h"
#include "panels/layers/LayerForm.h"
#include "panels/layers/LayerSetsView.h"
#include "panels/layers/LayerTreeModel.h"
#include "panels/layers/SubLayersWidget.h"
#include "panels/layers/TagColours.h"
#include "tools/SelectionOps.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/Panel.h"

#include <QAction>
#include <QActionGroup>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSignalBlocker>
#include <QSplitter>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {

    QIcon swatch(const QColor &colour)
    {
        QPixmap pm(kit::px(14), kit::px(14));
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(colour);
        p.drawRoundedRect(QRectF(pm.rect()).adjusted(1, 1, -1, -1), kit::px(3), kit::px(3));
        return QIcon(pm);
    }

    QString typeIconName(LayerType type)
    {
        switch (type) {
        case LayerType::Drawing:
            return QStringLiteral("actions/layer-drawing");
        case LayerType::Peg:
            return QStringLiteral("actions/layer-peg");
        case LayerType::Group:
            return QStringLiteral("actions/layer-group");
        case LayerType::Adjustment:
            return QStringLiteral("layers/adjustment");
        case LayerType::Generator:
            return QStringLiteral("layers/generator");
        case LayerType::Instance:
            return QStringLiteral("symbols/symbol");
        }
        return QStringLiteral("actions/layer-drawing");
    }

    // The card's scroll area: as tall as the form, which grows when settings
    // appear, up to `limit`.
    class FitScroll : public QScrollArea {
    public:
        FitScroll(int limit, QWidget *parent)
            : QScrollArea(parent)
            , m_limit(limit)
        {
            setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        }
        QSize sizeHint() const override
        {
            const QWidget *w = widget();
            if (!w)
                return QScrollArea::sizeHint();
            const int width = kit::px(250);
            const int tall = w->hasHeightForWidth() ? w->heightForWidth(width)
                                                    : w->sizeHint().height();
            return QSize(width, std::min(tall, m_limit));
        }

    protected:
        bool eventFilter(QObject *watched, QEvent *event) override
        {
            if (watched == widget() && event->type() == QEvent::LayoutRequest)
                updateGeometry();
            return QScrollArea::eventFilter(watched, event);
        }

    private:
        int m_limit;
    };

    const CommandInfo *findCommand(const QVector<CommandInfo> &all, const QString &id)
    {
        for (const CommandInfo &c : all) {
            if (c.id == id)
                return &c;
        }
        return nullptr;
    }

} // namespace

LayersPanel::LayersPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_doc(ctx.doc)
    , m_canvas(ctx.canvas)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_model = new LayerTreeModel(m_doc, this);
    m_view = new LayerTreeView(m_doc, this);
    m_view->setModel(m_model);
    m_view->setItemDelegate(new LayerDelegate(m_model, m_doc, m_view));
    m_subLayers = new SubLayersSection(m_doc, this);

    auto *top = new QWidget(this);
    auto *tl = new QVBoxLayout(top);
    tl->setContentsMargins(0, 0, 0, 0);
    tl->setSpacing(0);
    buildBars();
    tl->addWidget(m_bar);
    tl->addWidget(m_settings);
    tl->addWidget(m_toggles);
    tl->addWidget(m_filterNote);
    tl->addWidget(m_view, 1);

    auto *split = new QSplitter(Qt::Vertical, this);
    split->setChildrenCollapsible(false);
    split->setHandleWidth(1);
    split->addWidget(top);
    split->addWidget(m_subLayers);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 0);
    root->addWidget(split);
    // The column does not press the panel below three layers (PanelGroup).
    setProperty("wpMinHeight", 240);

    // --- Wiring ---------------------------------------------------------------------
    connect(m_view, &LayerTreeView::eyeClicked, this, [this](Uid uid, bool only) {
        if (!m_doc)
            return;
        if (only)
            layerops::showOnly(*m_doc, uid);
        else
            toggleVisible(uid);
    });
    connect(m_view, &LayerTreeView::eyeSwiped, this, [this](Uid uid, bool visible) {
        if (m_doc)
            m_doc->modifyLayer(uid, tr("Toggle Visibility"),
                [visible](Layer &x) { x.visible = visible; });
    });
    connect(m_view, &LayerTreeView::swipeStarted, this, [this]() {
        if (m_doc)
            m_doc->beginMacro(tr("Toggle Visibility"));
    });
    connect(m_view, &LayerTreeView::swipeFinished, this, [this]() {
        if (m_doc)
            m_doc->endMacro();
    });
    connect(m_view, &LayerTreeView::lockClicked, this, &LayersPanel::toggleLocked);
    connect(m_view, &LayerTreeView::opacityDragged, this,
        [this](Uid uid, double percent, int drag) {
            if (m_doc)
                layerops::setOpacity(*m_doc, layerops::targets(*m_doc, uid), percent, drag);
        });
    connect(m_view, &LayerTreeView::moveRequested, this,
        [this](const QVector<Uid> &uids, Uid into, Uid before) {
            if (m_doc)
                layerops::move(*m_doc, uids, into, before);
        });
    connect(m_view, &LayerTreeView::selectionFromLayerRequested, this,
        [this](Uid uid, Qt::KeyboardModifiers mods) {
            if (m_doc)
                selops::selectFromLayer(*m_doc, uid, selops::opFromModifiers(mods));
        });
    connect(m_view, &LayerTreeView::deleteRequested, this, &LayersPanel::deleteCurrent);
    connect(m_view, &LayerTreeView::cardRequested, this, &LayersPanel::showContextMenu);
    connect(m_view->selectionModel(), &QItemSelectionModel::currentChanged, this,
        [this](const QModelIndex &cur) {
            if (m_syncing || !m_doc)
                return;
            if (const Layer *l = m_model->layerAt(cur)) {
                // The view is choosing: its selection must not be overwritten.
                m_syncing = true;
                m_doc->setCurrentLayer(l->uid);
                m_syncing = false;
                syncSettings();
                m_view->viewport()->update();
            }
        });
    connect(m_view->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this]() {
        if (m_syncing || !m_doc)
            return;
        m_doc->setLayerSelection(m_view->selectedUids());
        m_view->viewport()->update();
    });
    connect(m_view, &QTreeView::expanded, this, [this](const QModelIndex &i) {
        if (m_syncing || !m_doc || m_model->isFiltered())
            return;
        if (const Layer *l = m_model->layerAt(i))
            m_doc->setLayerExpanded(l->uid, true);
    });
    connect(m_view, &QTreeView::collapsed, this, [this](const QModelIndex &i) {
        if (m_syncing || !m_doc || m_model->isFiltered())
            return;
        if (const Layer *l = m_model->layerAt(i))
            m_doc->setLayerExpanded(l->uid, false);
    });
    connect(m_model, &LayerTreeModel::modelReset, this, [this]() {
        syncExpansion();
        syncCurrent();
    });
    connect(m_model, &LayerTreeModel::visualChanged, this, [this]() { m_view->viewport()->update(); });
    // Thumbnails queued for rows that scrolled away are not worth rendering.
    connect(m_view->verticalScrollBar(), &QScrollBar::valueChanged, this,
        [this]() { m_model->clearPendingThumbnails(); });
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this,
        [this]() { m_view->viewport()->update(); });

    if (m_doc) {
        // The model connected first, so it has already rebuilt when these run.
        connect(m_doc, &Document::layersChanged, this, [this]() {
            syncExpansion();
            syncCurrent();
            syncSettings();
        });
        connect(m_doc, &Document::documentReset, this, [this]() {
            m_doc->setLayerSelection({});
            syncExpansion();
            syncCurrent();
            syncSettings();
            syncFilters();
        });
        connect(m_doc, &Document::currentLayerChanged, this, [this](Uid) {
            syncCurrent();
            syncSettings();
            m_view->viewport()->update();
        });
        connect(m_doc, &Document::layerChanged, this, [this](Uid) { syncSettings(); });
        connect(m_doc, &Document::currentFrameChanged, this, [this](int) { syncSettings(); });
        connect(m_doc, &Document::editingMaskChanged, this, [this](bool) { syncSettings(); });
        connect(m_doc, &Document::viewOptionsChanged, this, [this]() {
            syncFilters();
            m_solo->setChecked(!layerops::soloed(*m_doc).isEmpty());
            m_view->viewport()->update();
        });
    }
    setRowSize(LayerRowSize(std::clamp(
        QSettings().value(QStringLiteral("layers/rowSize"), int(LayerRowSize::Medium)).toInt(), 0,
        2)));
    syncExpansion();
    syncCurrent();
    syncSettings();
    syncFilters();
}

// The card sits on the window, not in the panel, and its buttons act through
// the panel: it goes when the panel does.
LayersPanel::~LayersPanel()
{
    delete m_card;
}

void LayersPanel::hideEvent(QHideEvent *event)
{
    if (m_card)
        m_card->dismiss();
    QWidget::hideEvent(event);
}

void LayersPanel::buildBars()
{
    m_bar = new kit::PanelBar(this);
    kit::IconButton *add = m_bar->add(QStringLiteral("actions/layer-add"), tr("New layer"));
    add->setHasMore(true);
    connect(add, &QToolButton::clicked, this, [this, add]() {
        auto *menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        fillAddMenu(menu);
        menu->popup(add->mapToGlobal(QPoint(0, add->height())));
    });
    m_bar->add(QStringLiteral("actions/layer-group"),
        tr("Folder\nNew folder, or one around the chosen layers."), [this]() {
            if (!m_doc)
                return;
            const QVector<Uid> chosen = layerops::targets(*m_doc, m_doc->currentLayerUid());
            if (chosen.size() > 1)
                layerops::group(*m_doc, chosen);
            else
                addLayer(LayerType::Group);
        });
    m_duplicate = m_bar->add(QStringLiteral("actions/duplicate"), tr("Duplicate"), [this]() {
        if (m_doc)
            layerops::duplicate(*m_doc, layerops::targets(*m_doc, m_doc->currentLayerUid()));
    });
    m_merge = m_bar->add(QStringLiteral("layers/merge-down"), tr("Merge down"),
        [this]() { runCommand(QStringLiteral("layer.mergeDown")); });
    m_delete = m_bar->add(
        QStringLiteral("actions/delete"), tr("Delete"), [this]() { deleteCurrent(); });
    m_bar->addSearch(tr("Search layers"), [this](const QString &text) {
        m_model->setSearchText(text);
        syncExpansion();
        syncCurrent();
    });
    kit::IconButton *view = m_bar->addRight(
        QStringLiteral("actions/more"), tr("Row size and which layers to show"));
    connect(view, &QToolButton::clicked, this, [this, view]() {
        auto *menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        fillViewMenu(menu);
        menu->popup(view->mapToGlobal(QPoint(0, view->height())));
    });

    m_settings = new QWidget(this);
    auto *sl = new QHBoxLayout(m_settings);
    sl->setContentsMargins(kit::px(6), kit::px(2), kit::px(6), kit::px(2));
    sl->setSpacing(kit::px(4));
    m_blend = new BlendChoice(m_canvas, m_settings);
    connect(m_blend, &QComboBox::activated, this, &LayersPanel::setLayerBlend);
    sl->addWidget(m_blend, 1);
    m_opacity = new SliderSpin(0, 100, 100, 0, m_settings);
    m_opacity->setSuffix(QStringLiteral("%"));
    m_opacity->setDefaultValue(100);
    m_opacity->setToolTip(tr("Layer opacity"));
    connect(m_opacity, &SliderSpin::valueChanged, this, &LayersPanel::setLayerOpacity);
    connect(m_opacity, &SliderSpin::editingFinished, this,
        [this]() { m_sliderDrag = layerops::newDragSerial(); });
    sl->addWidget(m_opacity, 1);

    m_toggles = new kit::PanelBar(this);
    m_mask = m_toggles->addToggle(QStringLiteral("layers/mask"),
        tr("Mask\nAdd one, then paint on it to show and hide. Hold for more."), false,
        [this](bool) {
            const Layer *l = m_doc ? m_doc->currentLayer() : nullptr;
            if (l)
                runCommand(l->mask ? QStringLiteral("layer.editMask")
                                   : QStringLiteral("layer.addMask"));
            syncSettings();
        });
    m_mask->setHasMore(true); // Without this a held press does nothing
    connect(m_mask, &kit::IconButton::held, this, [this]() {
        auto *menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        for (const char *id : { "layer.addMask", "layer.addMaskHideAll", "layer.editMask",
                 "layer.maskEnabled", "layer.maskLinked", "layer.invertMask",
                 "layer.deleteMask" })
            addCommand(menu, QString::fromLatin1(id));
        menu->popup(m_mask->mapToGlobal(QPoint(0, m_mask->height())));
    });
    m_clip = m_toggles->addToggle(QStringLiteral("layers/clip"),
        tr("Clip to layer below\nShows only where the layer below has paint."), false,
        [this](bool on) {
            if (m_doc)
                layerops::modify(*m_doc,
                    layerops::targets(*m_doc, m_doc->currentLayerUid()),
                    tr("Clip to Layer Below"), [on](Layer &x) { x.clipToBelow = on; });
        });
    m_lockAlpha = m_toggles->addToggle(QStringLiteral("layers/lock-alpha"),
        tr("Lock transparency\nPaint only where there is already paint."), false, [this](bool on) {
            if (!m_doc)
                return;
            layerops::modify(*m_doc, layerops::targets(*m_doc, m_doc->currentLayerUid()),
                tr("Lock Transparent Pixels"), [on](Layer &x) {
                    if (x.isDrawingLayer())
                        x.lockAlpha = on;
                });
        });
    m_lock = m_toggles->addToggle(QStringLiteral("actions/lock"),
        tr("Lock\nNothing on the layer can be changed."), false, [this](bool) {
            if (m_doc)
                toggleLocked(m_doc->currentLayerUid());
        });

    kit::IconButton *sets = m_toggles->addRight(QStringLiteral("layers/sets"),
        tr("Layer sets\nSave which layers are seen, and switch between them."));
    connect(sets, &QToolButton::clicked, this, [this, sets]() { showSets(sets); });
    m_solo = m_toggles->addRight(QStringLiteral("layers/solo"),
        tr("Solo (Ctrl+Alt+O)\nShow only the chosen layers. Hold to choose how the others look."),
        [this]() {
            if (!m_doc)
                return;
            if (layerops::soloed(*m_doc).isEmpty())
                layerops::toggleSolo(*m_doc, m_doc->currentLayerUid());
            else
                layerops::setSolo(*m_doc, {});
        });
    m_solo->setCheckable(true);
    m_solo->setHasMore(true);
    connect(m_solo, &kit::IconButton::held, this, [this]() {
        auto *menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        for (const int percent : { 0, 15, 30, 50 }) {
            QAction *a = menu->addAction(
                percent ? tr("Others at %1%").arg(percent) : tr("Hide the Others"));
            a->setCheckable(true);
            a->setChecked(qRound(layerops::savedSoloDim() * 100) == percent);
            connect(a, &QAction::triggered, this, [this, percent]() {
                if (m_doc)
                    layerops::setSoloDim(*m_doc, percent / 100.0);
            });
        }
        menu->popup(m_solo->mapToGlobal(QPoint(0, m_solo->height())));
    });

    m_filterNote = new QLabel(this);
    m_filterNote->setProperty("dim", true);
    m_filterNote->setWordWrap(true);
    m_filterNote->setContentsMargins(kit::px(8), 0, kit::px(8), kit::px(2));
    connect(m_filterNote, &QLabel::linkActivated, this, [this]() {
        setDrawingLayersOnly(false);
        setHideShyLayers(false);
    });
    m_filterNote->hide();
}

AppContext LayersPanel::context() const
{
    AppContext ctx;
    ctx.doc = m_doc;
    ctx.canvas = m_canvas;
    ctx.window = qobject_cast<QMainWindow *>(window());
    return ctx;
}

void LayersPanel::runCommand(const QString &id)
{
    const AppContext ctx = context();
    const QVector<CommandInfo> all = CommandRegistry::commands();
    const CommandInfo *c = findCommand(all, id);
    if (c && ctx.doc && (!c->enabled || c->enabled(ctx)))
        c->run(ctx);
}

void LayersPanel::addCommand(QMenu *menu, const QString &id)
{
    const AppContext ctx = context();
    const QVector<CommandInfo> all = CommandRegistry::commands();
    const CommandInfo *c = findCommand(all, id);
    if (!c)
        return;
    QString text = QCoreApplication::translate("wp::Commands", c->text);
    QAction *a = menu->addAction(text.remove(QLatin1Char('&')));
    a->setEnabled(!c->enabled || c->enabled(ctx));
    if (c->checked) {
        a->setCheckable(true);
        a->setChecked(c->checked(ctx));
    }
    connect(a, &QAction::triggered, this, [this, id]() { runCommand(id); });
}

void LayersPanel::fillAddMenu(QMenu *menu)
{
    struct Item {
        LayerType type;
        const char *text;
    };
    const Item items[] = {
        { LayerType::Drawing, QT_TR_NOOP("Drawing Layer") },
        { LayerType::Group, QT_TR_NOOP("Folder") },
        { LayerType::Peg, QT_TR_NOOP("Peg") },
        { LayerType::Adjustment, QT_TR_NOOP("Adjustment Layer") },
    };
    for (const Item &it : items) {
        QAction *a = menu->addAction(icon(typeIconName(it.type)), tr(it.text));
        const LayerType type = it.type;
        connect(a, &QAction::triggered, this, [this, type]() { addLayer(type); });
    }
    QMenu *gen = menu->addMenu(icon(typeIconName(LayerType::Generator)), tr("Generator Layer"));
    for (GeneratorSettings::Type t : GeneratorSettings::allTypes()) {
        QAction *a = gen->addAction(GeneratorSettings::typeName(t));
        connect(a, &QAction::triggered, this, [this, t]() { addGenerator(t); });
    }
}

void LayersPanel::fillViewMenu(QMenu *menu)
{
    auto *sizes = new QActionGroup(menu);
    const char *const names[]
        = { QT_TR_NOOP("Small Rows"), QT_TR_NOOP("Medium Rows"), QT_TR_NOOP("Large Rows") };
    for (int i = 0; i < 3; ++i) {
        QAction *a = menu->addAction(tr(names[i]));
        a->setCheckable(true);
        a->setChecked(int(m_view->rowSize()) == i);
        sizes->addAction(a);
        connect(a, &QAction::triggered, this, [this, i]() {
            setRowSize(LayerRowSize(i));
            QSettings().setValue(QStringLiteral("layers/rowSize"), i);
        });
    }
    menu->addSeparator();
    QAction *only = menu->addAction(tr("Only Drawing Layers"));
    only->setCheckable(true);
    only->setChecked(m_model->drawingLayersOnly());
    connect(only, &QAction::triggered, this, &LayersPanel::setDrawingLayersOnly);
    QAction *shy = menu->addAction(tr("Hide Shy Layers (also in the Timeline)"));
    shy->setCheckable(true);
    shy->setChecked(m_doc && m_doc->viewOptions().hideShyLayers);
    connect(shy, &QAction::triggered, this, &LayersPanel::setHideShyLayers);
}

// --- Filters ----------------------------------------------------------------------------

void LayersPanel::setSearchText(const QString &text)
{
    m_bar->setSearchOpen(true);
    if (auto *edit = m_bar->findChild<QLineEdit *>(); edit && edit->text() != text) {
        QSignalBlocker b(edit);
        edit->setText(text);
    }
    m_model->setSearchText(text);
    if (text.isEmpty())
        m_bar->setSearchOpen(false);
    syncExpansion();
    syncCurrent();
}

void LayersPanel::setDrawingLayersOnly(bool on)
{
    m_model->setDrawingLayersOnly(on);
    syncExpansion();
    syncCurrent();
    syncFilters();
}

void LayersPanel::setHideShyLayers(bool on)
{
    if (!m_doc || m_doc->viewOptions().hideShyLayers == on)
        return;
    ViewOptions v = m_doc->viewOptions();
    v.hideShyLayers = on;
    m_doc->setViewOptions(v);
}

void LayersPanel::setRowSize(LayerRowSize size)
{
    m_view->setRowSize(size);
    m_model->setThumbnailSize(LayerRow::thumbSize(size));
}

// --- Sync ----------------------------------------------------------------------------------

void LayersPanel::syncFilters()
{
    QStringList parts;
    if (m_model->drawingLayersOnly())
        parts << tr("Only drawing layers.");
    if (m_doc && m_doc->viewOptions().hideShyLayers)
        parts << tr("Shy layers are hidden.");
    m_filterNote->setVisible(!parts.isEmpty());
    m_filterNote->setText(
        parts.join(QLatin1Char(' ')) + QStringLiteral(" <a href=\"all\">%1</a>").arg(tr("Show all")));
}

void LayersPanel::syncExpansion()
{
    const bool was = m_syncing;
    m_syncing = true;
    const bool filtered = m_model->isFiltered();
    const QVector<Layer *> layers = m_model->layersInDisplayOrder();
    for (const Layer *l : layers) {
        const QModelIndex i = m_model->indexForUid(l->uid);
        if (!i.isValid() || m_model->rowCount(i) == 0)
            continue;
        const bool want = filtered || l->expanded;
        if (m_view->isExpanded(i) != want)
            m_view->setExpanded(i, want);
    }
    m_syncing = was;
}

void LayersPanel::syncCurrent()
{
    if (m_syncing || !m_doc)
        return;
    m_syncing = true;
    const Uid current = m_doc->currentLayerUid();
    QVector<Uid> chosen = m_doc->layerSelection();
    if (!chosen.contains(current))
        chosen = { current };
    QItemSelection selection;
    QVector<Uid> still;
    for (Uid uid : std::as_const(chosen)) {
        const QModelIndex i = m_model->indexForUid(uid);
        if (i.isValid()) {
            selection.select(i, i);
            still.push_back(uid);
        }
    }
    m_doc->setLayerSelection(still);
    QItemSelectionModel *sm = m_view->selectionModel();
    sm->select(selection, QItemSelectionModel::ClearAndSelect);
    const QModelIndex i = m_model->indexForUid(current);
    sm->setCurrentIndex(i, QItemSelectionModel::NoUpdate);
    // Scrolling to a layer opens the folders around it. A newly chosen layer is
    // revealed; one the user has just folded away stays folded away.
    bool folded = false;
    for (QModelIndex p = i.parent(); p.isValid(); p = p.parent())
        folded = folded || !m_view->isExpanded(p);
    if (i.isValid() && (current != m_revealed || !folded))
        m_view->scrollTo(i);
    m_revealed = current;
    m_syncing = false;
}

void LayersPanel::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    syncRoom();
}

void LayersPanel::syncRoom()
{
    const Layer *layer = m_doc ? m_doc->currentLayer() : nullptr;
    // Nothing to show for a folder, a symbol and the like.
    m_subLayers->setVisible(layer && layer->isDrawingLayer());
    const int above = m_bar->sizeHint().height() + m_settings->sizeHint().height()
        + m_toggles->sizeHint().height();
    m_subLayers->setSqueezed(height() < above + 3 * kit::px(40) + m_subLayers->openHeight());
}

void LayersPanel::syncSettings()
{
    syncRoom();
    const Layer *l = m_doc ? m_doc->currentLayer() : nullptr;
    m_settings->setEnabled(l != nullptr);
    m_toggles->setEnabled(l != nullptr);
    m_duplicate->setEnabled(l != nullptr);
    m_delete->setEnabled(l != nullptr);
    const bool below = l && l->isDrawingLayer() && l->parent
        && l->indexInParent() + 1 < int(l->parent->children.size())
        && l->parent->children[size_t(l->indexInParent() + 1)]->isDrawingLayer();
    m_merge->setEnabled(below);
    if (!l)
        return;
    {
        QSignalBlocker b(m_opacity);
        m_opacity->setValue(l->transform.opacityAt(m_doc->currentFrame()) * 100.0);
    }
    {
        QSignalBlocker b(m_blend);
        m_blend->setContainer(l->isContainer());
        m_blend->setCurrentIndex(int(l->blend));
    }
    m_mask->setChecked(l->mask.has_value());
    m_clip->setChecked(l->clipToBelow);
    m_lockAlpha->setChecked(l->lockAlpha);
    m_lockAlpha->setEnabled(l->isDrawingLayer());
    m_lock->setChecked(l->locked);
}

// --- Edits ----------------------------------------------------------------------------------

void LayersPanel::toggleVisible(Uid uid)
{
    const Layer *l = m_doc ? m_doc->layer(uid) : nullptr;
    if (!l)
        return;
    const bool on = !l->visible;
    layerops::modify(*m_doc, layerops::targets(*m_doc, uid), tr("Toggle Visibility"),
        [on](Layer &x) { x.visible = on; });
}

void LayersPanel::toggleLocked(Uid uid)
{
    const Layer *l = m_doc ? m_doc->layer(uid) : nullptr;
    if (!l)
        return;
    const bool on = !l->locked;
    layerops::modify(*m_doc, layerops::targets(*m_doc, uid), tr("Toggle Lock"),
        [on](Layer &x) { x.locked = on; });
}

void LayersPanel::toggleShy(Uid uid)
{
    const Layer *l = m_doc ? m_doc->layer(uid) : nullptr;
    if (!l)
        return;
    const bool on = !l->shy;
    layerops::modify(*m_doc, layerops::targets(*m_doc, uid), tr("Toggle Shy"),
        [on](Layer &x) { x.shy = on; });
}

void LayersPanel::toggleSolo(Uid uid)
{
    if (m_doc && m_doc->layer(uid))
        layerops::toggleSolo(*m_doc, uid);
}

void LayersPanel::setLayerOpacity(double percent)
{
    if (m_doc && m_doc->currentLayer())
        layerops::setOpacity(*m_doc, layerops::targets(*m_doc, m_doc->currentLayerUid()), percent,
            m_sliderDrag);
}

void LayersPanel::setLayerBlend(int blendIndex)
{
    const Layer *l = m_doc ? m_doc->currentLayer() : nullptr;
    if (!l || blendIndex < 0 || blendIndex >= blendModeNames().size() || int(l->blend) == blendIndex
        || (blendIndex == int(BlendMode::PassThrough) && !l->isContainer()))
        return;
    const BlendMode mode = BlendMode(blendIndex);
    layerops::modify(*m_doc, layerops::targets(*m_doc, l->uid), tr("Set Blend Mode"),
        [mode](Layer &x) {
            if (mode != BlendMode::PassThrough || x.isContainer())
                x.blend = mode;
        });
}

void LayersPanel::setTagColor(Uid uid, const QColor &colour)
{
    if (!m_doc || !m_doc->layer(uid))
        return;
    layerops::modify(*m_doc, layerops::targets(*m_doc, uid), tr("Set Layer Colour Label"),
        [colour](Layer &x) { x.tagColor = colour; });
}

void LayersPanel::addLayer(LayerType type)
{
    if (m_doc)
        m_doc->addLayer(type);
}

void LayersPanel::addGenerator(GeneratorSettings::Type type)
{
    if (!m_doc)
        return;
    m_doc->beginMacro(tr("New Generator Layer"));
    if (Layer *l = m_doc->addLayer(LayerType::Generator)) {
        const QString name = m_doc->scene().uniqueLayerName(GeneratorSettings::typeName(type));
        m_doc->modifyLayer(l->uid, tr("Set Generator"), [type, name](Layer &x) {
            x.generator = GeneratorSettings::create(type);
            x.name = name;
        });
    }
    m_doc->endMacro();
}

void LayersPanel::deleteCurrent()
{
    if (m_doc && m_doc->currentLayer())
        layerops::remove(*m_doc, layerops::targets(*m_doc, m_doc->currentLayerUid()));
}

// --- Context menu ------------------------------------------------------------------------------

// A right click on a row opens its card; beside the rows, the menu.
void LayersPanel::showContextMenu(Uid layer, const QPoint &pos)
{
    if (!m_doc || !m_doc->layer(layer)) {
        showRowMenu(0, m_view->viewport()->mapToGlobal(pos));
        return;
    }
    // Keeps a selection of several when one of them is clicked.
    if (!m_view->selectedUids().contains(layer))
        m_doc->setCurrentLayer(layer);
    showCard(layer);
}

void LayersPanel::showRowMenu(Uid layer, const QPoint &global)
{
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    fillContextMenu(menu, layer);
    menu->popup(global);
}

void LayersPanel::showSets(QWidget *anchor)
{
    if (m_card) {
        const bool same = m_card->anchor() == anchor && m_card->isVisible();
        m_card->hide();
        m_card->deleteLater();
        m_card = nullptr;
        if (same)
            return;
    }
    m_card = new kit::Card(window());
    auto *view = new LayerSetsView(context());
    view->setFixedWidth(kit::px(220));
    m_card->setContent(view);
    m_card->openAt(anchor, Qt::LeftEdge);
}

void LayersPanel::showCard(Uid layer)
{
    if (!m_doc || !m_doc->layer(layer))
        return;
    if (m_doc->currentLayerUid() != layer)
        m_doc->setCurrentLayer(layer);
    if (m_card) {
        m_card->hide();
        m_card->deleteLater();
    }
    m_card = new kit::Card(window());
    auto *content = new QWidget;
    auto *v = new QVBoxLayout(content);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(kit::px(4));

    auto *form = new LayerForm(m_doc, m_canvas);
    auto *scroll = new FitScroll(
        std::max(kit::px(200), window()->height() - kit::px(100)), content);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidgetResizable(true);
    scroll->setWidget(form);
    scroll->viewport()->setAutoFillBackground(false);
    form->setAutoFillBackground(false);
    v->addWidget(scroll);

    auto *bar = new kit::PanelBar(content);
    bar->add(QStringLiteral("actions/duplicate"), tr("Duplicate"), [this]() {
        layerops::duplicate(*m_doc, layerops::targets(*m_doc, m_doc->currentLayerUid()));
    });
    bar->add(QStringLiteral("layers/merge-down"), tr("Merge down"),
        [this]() { runCommand(QStringLiteral("layer.mergeDown")); });
    bar->add(QStringLiteral("actions/layer-group"), tr("Group into folder"), [this]() {
        layerops::group(*m_doc, layerops::targets(*m_doc, m_doc->currentLayerUid()));
    });
    bar->add(QStringLiteral("actions/delete"), tr("Delete"), [this]() {
        deleteCurrent();
        if (m_card)
            m_card->dismiss();
    });
    kit::IconButton *more = bar->addRight(QStringLiteral("actions/more"), tr("All commands"));
    connect(more, &QToolButton::clicked, this, [this, more]() {
        showRowMenu(m_doc->currentLayerUid(), more->mapToGlobal(QPoint(0, more->height())));
    });
    v->addWidget(bar);
    m_card->setContent(content);

    const QModelIndex i = m_model->indexForUid(layer);
    QRect row = i.isValid() ? m_view->visualRect(i) : QRect();
    row.setLeft(0);
    row.setRight(m_view->viewport()->width());
    m_card->openAt(QRect(m_view->viewport()->mapTo(window(), row.topLeft()), row.size()),
        Qt::LeftEdge);
}

void LayersPanel::fillContextMenu(QMenu *menu, Uid uid)
{
    QMenu *add = menu->addMenu(icon(QStringLiteral("actions/layer-add")), tr("New"));
    fillAddMenu(add);
    const Layer *l = m_doc && uid ? m_doc->layer(uid) : nullptr;
    if (!l)
        return;
    const QVector<Uid> targets = layerops::targets(*m_doc, uid);
    menu->addSeparator();
    connect(menu->addAction(tr("Layer Card…")), &QAction::triggered, this,
        [this, uid]() { showCard(uid); });
    connect(menu->addAction(icon(QStringLiteral("actions/duplicate")), tr("Duplicate")),
        &QAction::triggered, this,
        [this, targets]() { layerops::duplicate(*m_doc, targets); });
    connect(menu->addAction(tr("Rename")), &QAction::triggered, this,
        [this, uid]() { m_view->edit(m_model->indexForUid(uid)); });
    connect(menu->addAction(tr("Group into Folder")), &QAction::triggered, this,
        [this, targets]() { layerops::group(*m_doc, targets); });
    connect(menu->addAction(icon(QStringLiteral("actions/delete")), tr("Delete")),
        &QAction::triggered, this, [this, targets]() { layerops::remove(*m_doc, targets); });
    menu->addSeparator();

    QMenu *label = menu->addMenu(tr("Colour Label"));
    QAction *none = label->addAction(tr("None"));
    none->setCheckable(true);
    none->setChecked(!l->tagColor.isValid());
    connect(none, &QAction::triggered, this, [this, uid]() { setTagColor(uid, QColor()); });
    for (const TagColour &lc : layerTagColours()) {
        QAction *a = label->addAction(
            swatch(lc.colour), QCoreApplication::translate("wp::LayerTags", lc.name));
        a->setCheckable(true);
        a->setChecked(l->tagColor == lc.colour);
        const QColor colour = lc.colour;
        connect(a, &QAction::triggered, this, [this, uid, colour]() { setTagColor(uid, colour); });
    }

    for (const char *id : { "symbol.make", "symbol.edit", "symbol.unique", "symbol.unpack" })
        if (l->type == LayerType::Instance || QLatin1String(id) == QLatin1String("symbol.make"))
            addCommand(menu, QString::fromLatin1(id));
    for (const char *id : { "layer.copyLayers", "layer.pasteLayers" })
        addCommand(menu, QString::fromLatin1(id));
    addCommand(menu, QStringLiteral("layer.duplicateEmpty"));
    for (const char *id : { "layer.mergeSelected", "layer.mergeFolder" })
        addCommand(menu, QString::fromLatin1(id));
    QMenu *tidy = menu->addMenu(tr("Tidy Up"));
    for (const char *id : { "layer.deleteEmpty", "layer.deleteHidden" })
        addCommand(tidy, QString::fromLatin1(id));
    if (l->isDrawingLayer()) {
        addCommand(menu, QStringLiteral("layer.mergeDown"));
        for (const char *id : { "layer.rasterize", "layer.convertToDrawingColor",
                 "layer.transferDown", "layer.monochrome" })
            addCommand(menu, QString::fromLatin1(id));
        QMenu *art = menu->addMenu(tr("Set Art Layer Mode"));
        for (int i = 0; i < kArtLayerCount; ++i) {
            const ArtLayer layer = ArtLayer(i);
            QMenu *sub = art->addMenu(artLayerName(layer));
            for (ArtMode mode : { ArtMode::Vector, ArtMode::Bitmap }) {
                QAction *a = sub->addAction(mode == ArtMode::Vector ? tr("Vector") : tr("Bitmap"));
                a->setCheckable(true);
                a->setChecked(l->artMode[size_t(i)] == mode);
                connect(a, &QAction::triggered, this, [this, uid, layer, mode]() {
                    m_doc->modifyLayer(uid, tr("Set %1 Art Mode").arg(artLayerName(layer)),
                        [layer, mode](Layer &x) { x.artMode[size_t(layer)] = mode; });
                });
            }
        }
    }
    menu->addSeparator();
    QAction *only = menu->addAction(tr("Show Only This Layer"));
    only->setToolTip(tr("Alt-click the eye"));
    connect(only, &QAction::triggered, this, [this, uid]() { layerops::showOnly(*m_doc, uid); });
    QAction *solo = menu->addAction(icon(QStringLiteral("layers/solo")), tr("Solo"));
    solo->setCheckable(true);
    solo->setChecked(layerops::soloed(*m_doc).contains(uid));
    connect(solo, &QAction::triggered, this, [this, uid]() { toggleSolo(uid); });
    QAction *shy = menu->addAction(icon(QStringLiteral("layers/shy")), tr("Shy"));
    shy->setCheckable(true);
    shy->setChecked(l->shy);
    connect(shy, &QAction::triggered, this, [this, uid]() { toggleShy(uid); });
}

WP_REGISTER_PANEL({ "layers", QT_TRANSLATE_NOOP("wp::Panels", "Layers"), Qt::RightDockWidgetArea,
    true, 15, "right-top",
    [](const wp::AppContext &ctx, QWidget *parent) -> QWidget * {
        return new LayersPanel(ctx, parent);
    } })

} // namespace wp
