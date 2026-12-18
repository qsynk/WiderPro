#include "panels/layers/BlendPreview.h"
#include "panels/layers/TagColours.h"
#include "widgets/KeyUtil.h"
#include "panels/layers/LayersPanel.h"

#include "app/CommandRegistry.h"
#include "app/Theme.h"
#include "panels/layers/LayerTreeModel.h"
#include "panels/layers/SubLayersWidget.h"
#include "tools/SelectionOps.h"
#include "widgets/OptionsForm.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QComboBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSplitter>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

    constexpr int kMargin = 6;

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
        }
        return QStringLiteral("actions/layer-drawing");
    }

    QPixmap swatch(const QColor &c)
    {
        QPixmap pm(14, 14);
        pm.fill(Qt::transparent);
        if (c.isValid()) {
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            p.drawRoundedRect(QRectF(1, 1, 12, 12), 3, 3);
        }
        return pm;
    }

    QToolButton *flatButton(QWidget *parent, const QString &tip, bool checkable = false)
    {
        auto *b = new QToolButton(parent);
        b->setAutoRaise(true);
        b->setFixedSize(26, 26);
        b->setIconSize(QSize(20, 20));
        b->setToolTip(tip);
        b->setCheckable(checkable);
        b->setFocusPolicy(Qt::NoFocus);
        return b;
    }

} // namespace

// ---------------------------------------------------------------------------------------
// LayerDelegate

LayerDelegate::LayerDelegate(LayerTreeModel *model, Document *doc, QObject *parent)
    : QStyledItemDelegate(parent)
    , m_model(model)
    , m_doc(doc)
{
}

QRect LayerDelegate::toggleRect(Toggle toggle, const QRect &row, int viewportWidth)
{
    const int x = viewportWidth - kMargin - (kToggleCount - int(toggle)) * kToggleSize;
    return QRect(x, row.top() + (row.height() - kToggleSize) / 2, kToggleSize, kToggleSize);
}

QRect LayerDelegate::nameRect(const QRect &row, const Layer *layer, int viewportWidth)
{
    int left = row.left() + 2 + 20 + 6;
    if (layer && layer->isDrawingLayer())
        left += LayerTreeModel::kThumbWidth + 6;
    const int right = toggleRect(Visible, row, viewportWidth).left() - 6;
    return QRect(left, row.top(), std::max(20, right - left), row.height());
}

QRect LayerDelegate::pickRect(const QRect &row, const Layer *layer)
{
    const int cy = row.center().y();
    const QRect icon(row.left() + 2, cy - 10, 20, 20);
    if (!layer || !layer->isDrawingLayer())
        return icon;
    const QRect thumb(icon.right() + 7, cy - LayerTreeModel::kThumbHeight / 2,
        LayerTreeModel::kThumbWidth, LayerTreeModel::kThumbHeight);
    return icon.united(thumb);
}

QSize LayerDelegate::sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const
{
    return QSize(100, kRowHeight);
}

static int viewportWidthOf(const QWidget *widget)
{
    if (const auto *v = qobject_cast<const QAbstractItemView *>(widget))
        return v->viewport()->width();
    return widget ? widget->width() : 200;
}

void LayerDelegate::paint(
    QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    const Layer *layer = m_model ? m_model->layerAt(index) : nullptr;
    if (!layer || !m_doc)
        return;
    const ThemeColors &c = Theme::colors();
    const int vw = viewportWidthOf(option.widget);
    const QRect row = option.rect;
    const bool current = layer->uid == m_doc->currentLayerUid();
    const bool hover = option.state & QStyle::State_MouseOver;
    const bool effVisible = layer->isEffectivelyVisible();
    const Uid solo = m_doc->viewOptions().soloLayer;

    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);
    if (current) {
        QColor bg = c.accent;
        bg.setAlpha(70);
        p->fillRect(row, bg);
    } else if (hover) {
        p->fillRect(row, c.panelAlt);
    }
    const double dim = (effVisible && (!solo || solo == layer->uid)) ? 1.0 : 0.5;

    // Type icon
    const int cy = row.center().y();
    const QRect iconRect(row.left() + 2, cy - 10, 20, 20);
    p->setOpacity(dim);
    icon(typeIconName(layer->type))
        .paint(p, iconRect, Qt::AlignCenter, QIcon::Normal, current ? QIcon::On : QIcon::Off);

    // Thumbnail
    int textLeft = iconRect.right() + 7;
    if (layer->isDrawingLayer()) {
        const QRect tr(textLeft, cy - LayerTreeModel::kThumbHeight / 2, LayerTreeModel::kThumbWidth,
            LayerTreeModel::kThumbHeight);
        p->setPen(Qt::NoPen);
        p->setBrush(c.base);
        p->drawRoundedRect(tr, 3, 3);
        const QPixmap pm = m_model->thumbnail(layer);
        if (!pm.isNull()) {
            p->save();
            QPainterPath clip;
            clip.addRoundedRect(QRectF(tr), 3, 3);
            p->setClipPath(clip);
            p->drawPixmap(tr, pm);
            p->restore();
        }
        p->setBrush(Qt::NoBrush);
        p->setPen(QPen(c.border, 1));
        p->drawRoundedRect(QRectF(tr).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
        textLeft = tr.right() + 7;
    }

    // Name
    const QRect nr = nameRect(row, layer, vw);
    p->setPen(current ? c.text : (dim < 1.0 ? c.textDim : c.text));
    p->setOpacity(1.0);
    const QFontMetrics fm(option.font);
    p->setFont(option.font);
    p->drawText(nr, Qt::AlignVCenter | Qt::AlignLeft,
        fm.elidedText(layer->name, Qt::ElideRight, nr.width()));

    // Toggles
    const bool showAll = current || hover;
    auto drawToggle = [&](Toggle t, const QString &name, bool on, bool alwaysShow) {
        if (!on && !alwaysShow && !showAll)
            return;
        const QRect r = toggleRect(t, row, vw).adjusted(3, 3, -3, -3);
        icon(name).paint(p, r, Qt::AlignCenter, on ? QIcon::Normal : QIcon::Disabled,
            on ? QIcon::On : QIcon::Off);
    };
    drawToggle(Visible,
        layer->visible ? QStringLiteral("actions/eye") : QStringLiteral("actions/eye-off"),
        layer->visible, true);
    drawToggle(Lock, layer->locked ? QStringLiteral("actions/lock") : QStringLiteral("actions/unlock"),
        layer->locked, false);
    drawToggle(Solo, QStringLiteral("layers/solo"), solo == layer->uid, false);
    drawToggle(Shy, QStringLiteral("layers/shy"), layer->shy, false);
    p->restore();
}

QWidget *LayerDelegate::createEditor(
    QWidget *parent, const QStyleOptionViewItem &, const QModelIndex &) const
{
    auto *e = new QLineEdit(parent);
    e->setFrame(false);
    return e;
}

void LayerDelegate::setEditorData(QWidget *editor, const QModelIndex &index) const
{
    if (auto *e = qobject_cast<QLineEdit *>(editor)) {
        e->setText(index.data(Qt::EditRole).toString());
        e->selectAll();
    }
}

void LayerDelegate::setModelData(
    QWidget *editor, QAbstractItemModel *model, const QModelIndex &index) const
{
    if (auto *e = qobject_cast<QLineEdit *>(editor))
        model->setData(index, e->text(), Qt::EditRole);
}

void LayerDelegate::updateEditorGeometry(
    QWidget *editor, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    const Layer *layer = m_model ? m_model->layerAt(index) : nullptr;
    editor->setGeometry(nameRect(option.rect, layer, viewportWidthOf(option.widget))
                            .adjusted(-2, 2, 2, -2));
}

// ---------------------------------------------------------------------------------------
// LayerTreeView

LayerTreeView::LayerTreeView(QWidget *parent)
    : QTreeView(parent)
{
    setHeaderHidden(true);
    setUniformRowHeights(true);
    setIndentation(14);
    setRootIsDecorated(true);
    setExpandsOnDoubleClick(false);
    setAnimated(false);
    setFrameShape(QFrame::NoFrame);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    setDragEnabled(true);
    setAcceptDrops(true);
    setDropIndicatorShown(true);
    setDragDropMode(QAbstractItemView::DragDrop);
    setDefaultDropAction(Qt::MoveAction);
    setMouseTracking(true);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    verticalScrollBar()->setSingleStep(LayerDelegate::kRowHeight);
    setContextMenuPolicy(Qt::CustomContextMenu);
    setFocusPolicy(Qt::StrongFocus);
    // Rows are painted by the delegate; keep the style's selection fill out of the way.
    QPalette pal = palette();
    pal.setColor(QPalette::Highlight, Qt::transparent);
    setPalette(pal);
}

int LayerTreeView::toggleAt(const QModelIndex &index, const QPoint &pos) const
{
    if (!index.isValid())
        return -1;
    const QRect row = visualRect(index);
    for (int t = 0; t < LayerDelegate::kToggleCount; ++t) {
        if (LayerDelegate::toggleRect(LayerDelegate::Toggle(t), row, viewport()->width())
                .contains(pos))
            return t;
    }
    return -1;
}

void LayerTreeView::drawBranches(
    QPainter *p, const QRect &rect, const QModelIndex &index) const
{
    const auto *model = qobject_cast<const LayerTreeModel *>(this->model());
    const Layer *layer = model ? model->layerAt(index) : nullptr;
    if (!layer)
        return;
    const ThemeColors &c = Theme::colors();
    const Document *doc = model->document();
    if (doc && layer->uid == doc->currentLayerUid()) {
        QColor bg = c.accent;
        bg.setAlpha(70);
        p->fillRect(rect, bg);
    } else if (index == m_hover) {
        p->fillRect(rect, c.panelAlt);
    }
    // Colour label strip at the very left of the row.
    if (layer->tagColor.isValid())
        p->fillRect(QRect(0, rect.top() + 3, 3, rect.height() - 6), layer->tagColor);

    if (model->rowCount(index) == 0)
        return;
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);
    p->setPen(QPen(c.textDim, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const QPointF m(rect.right() - indentation() / 2.0 + 0.5, rect.center().y() + 0.5);
    QPolygonF poly;
    if (isExpanded(index))
        poly << m + QPointF(-3.5, -1.5) << m + QPointF(0, 2) << m + QPointF(3.5, -1.5);
    else
        poly << m + QPointF(-1.5, -3.5) << m + QPointF(2, 0) << m + QPointF(-1.5, 3.5);
    p->drawPolyline(poly);
    p->restore();
}

void LayerTreeView::mousePressEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton && e->modifiers().testFlag(Qt::ControlModifier)) {
        const QModelIndex idx = indexAt(e->position().toPoint());
        if (const auto *m = qobject_cast<const LayerTreeModel *>(model()))
            if (const Layer *l = m->layerAt(idx))
                if (LayerDelegate::pickRect(visualRect(idx), l).contains(e->position().toPoint())) {
                    emit selectionFromLayerRequested(
                        l->uid, e->modifiers() & ~Qt::KeyboardModifiers(Qt::ControlModifier));
                    e->accept();
                    return;
                }
    }
    if (e->button() == Qt::LeftButton) {
        const QModelIndex idx = indexAt(e->position().toPoint());
        const int t = toggleAt(idx, e->position().toPoint());
        if (t >= 0) {
            if (const auto *m = qobject_cast<const LayerTreeModel *>(model()))
                if (const Layer *l = m->layerAt(idx))
                    emit toggleClicked(l->uid, t);
            e->accept();
            return;
        }
    }
    QTreeView::mousePressEvent(e);
}

void LayerTreeView::mouseMoveEvent(QMouseEvent *e)
{
    const QModelIndex idx = indexAt(e->position().toPoint());
    if (idx != m_hover) {
        const QModelIndex old = m_hover;
        m_hover = idx;
        if (old.isValid())
            viewport()->update(visualRect(old).adjusted(-indentation() * 8, 0, 0, 0));
        if (idx.isValid())
            viewport()->update(visualRect(idx).adjusted(-indentation() * 8, 0, 0, 0));
    }
    QTreeView::mouseMoveEvent(e);
}

void LayerTreeView::leaveEvent(QEvent *e)
{
    m_hover = QModelIndex();
    viewport()->update();
    QTreeView::leaveEvent(e);
}

bool LayerTreeView::event(QEvent *e)
{
    if (e->type() == QEvent::ShortcutOverride) {
        const auto *ke = static_cast<QKeyEvent *>(e);
        const int k = ke->key();
        if (isPlainKey(ke)
            && (k == Qt::Key_Delete || k == Qt::Key_F2 || k == Qt::Key_Return
                || k == Qt::Key_Enter)) {
            e->accept();
            return true;
        }
    }
    return QTreeView::event(e);
}

void LayerTreeView::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Delete) {
        emit deleteRequested();
        return;
    }
    QTreeView::keyPressEvent(e);
}

// ---------------------------------------------------------------------------------------
// LayersPanel

LayersPanel::LayersPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_doc(ctx.doc)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_model = new LayerTreeModel(m_doc, this);
    m_view = new LayerTreeView(this);
    m_view->setModel(m_model);
    m_view->setItemDelegate(new LayerDelegate(m_model, m_doc, m_view));
    m_subLayers = new SubLayersSection(m_doc, this);

    auto *top = new QWidget(this);
    auto *tl = new QVBoxLayout(top);
    tl->setContentsMargins(0, 0, 0, 0);
    tl->setSpacing(0);
    buildHeader(tl);
    tl->addWidget(m_view, 1);
    buildFooter(tl);
    new BlendPreview(m_blend, ctx.canvas);

    auto *split = new QSplitter(Qt::Vertical, this);
    split->setChildrenCollapsible(false);
    split->setHandleWidth(1);
    split->addWidget(top);
    split->addWidget(m_subLayers);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 0);
    root->addWidget(split);

    // --- Wiring ---------------------------------------------------------------------
    connect(m_view, &LayerTreeView::toggleClicked, this, [this](Uid uid, int t) {
        switch (t) {
        case LayerDelegate::Visible:
            toggleVisible(uid);
            break;
        case LayerDelegate::Lock:
            toggleLocked(uid);
            break;
        case LayerDelegate::Solo:
            toggleSolo(uid);
            break;
        case LayerDelegate::Shy:
            toggleShy(uid);
            break;
        }
    });
    connect(m_view, &LayerTreeView::selectionFromLayerRequested, this,
        [this](Uid uid, Qt::KeyboardModifiers mods) {
            if (m_doc)
                selops::selectFromLayer(*m_doc, uid, selops::opFromModifiers(mods));
        });
    connect(m_view, &LayerTreeView::deleteRequested, this, &LayersPanel::deleteCurrent);
    connect(m_view, &QWidget::customContextMenuRequested, this, &LayersPanel::showContextMenu);
    connect(m_view->selectionModel(), &QItemSelectionModel::currentChanged, this,
        [this](const QModelIndex &cur) {
            if (m_syncing || !m_doc)
                return;
            if (const Layer *l = m_model->layerAt(cur))
                m_doc->setCurrentLayer(l->uid);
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
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this]() {
        refreshIcons();
        m_view->viewport()->update();
    });

    if (m_doc) {
        // The model connected first, so it has already rebuilt when these run.
        connect(m_doc, &Document::layersChanged, this, [this]() {
            syncExpansion();
            syncCurrent();
            syncFooter();
        });
        connect(m_doc, &Document::documentReset, this, [this]() {
            syncExpansion();
            syncCurrent();
            syncFooter();
            syncHeader();
        });
        connect(m_doc, &Document::currentLayerChanged, this, [this](Uid) {
            syncCurrent();
            syncFooter();
            m_view->viewport()->update();
        });
        connect(m_doc, &Document::layerChanged, this, [this](Uid) { syncFooter(); });
        connect(m_doc, &Document::currentFrameChanged, this, [this](int) { syncFooter(); });
        connect(m_doc, &Document::viewOptionsChanged, this, &LayersPanel::syncHeader);
    }
    refreshIcons();
    syncExpansion();
    syncCurrent();
    syncFooter();
    syncHeader();
}

void LayersPanel::buildHeader(QLayout *layout)
{
    auto *header = new QWidget(this);
    auto *hl = new QHBoxLayout(header);
    hl->setContentsMargins(8, 4, 6, 4);
    hl->setSpacing(4);

    m_search = new QLineEdit(header);
    m_search->setPlaceholderText(tr("Search layers"));
    m_search->setClearButtonEnabled(true);
    m_search->setFixedHeight(26);
    connect(m_search, &QLineEdit::textChanged, this, &LayersPanel::setSearchText);
    hl->addWidget(m_search, 1);

    m_drawingOnly = flatButton(header, tr("Show only drawing layers"), true);
    connect(m_drawingOnly, &QToolButton::toggled, this, &LayersPanel::setDrawingLayersOnly);
    hl->addWidget(m_drawingOnly);

    m_hideShy = flatButton(header, tr("Hide shy layers (also in the timeline)"), true);
    connect(m_hideShy, &QToolButton::toggled, this, &LayersPanel::setHideShyLayers);
    hl->addWidget(m_hideShy);

    m_add = flatButton(header, tr("Add layer"));
    m_add->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(m_add);
    fillAddMenu(menu);
    m_add->setMenu(menu);
    hl->addWidget(m_add);

    m_delete = flatButton(header, tr("Delete layer"));
    connect(m_delete, &QToolButton::clicked, this, &LayersPanel::deleteCurrent);
    hl->addWidget(m_delete);
    layout->addWidget(header);
}

void LayersPanel::buildFooter(QLayout *layout)
{
    m_footer = new QWidget(this);
    auto *fl = new QHBoxLayout(m_footer);
    fl->setContentsMargins(8, 4, 8, 4);
    fl->setSpacing(8);
    m_blend = new QComboBox(m_footer);
    m_blend->addItems(blendModeNames());
    m_blend->setFixedHeight(26);
    m_blend->setMinimumWidth(84);
    m_blend->setToolTip(tr("Blend mode"));
    connect(m_blend, &QComboBox::activated, this, &LayersPanel::setLayerBlend);
    fl->addWidget(m_blend);
    m_opacity = new SliderSpin(0, 100, 100, 0, m_footer);
    m_opacity->setSuffix(QStringLiteral(" %"));
    m_opacity->setToolTip(tr("Layer opacity"));
    connect(m_opacity, &SliderSpin::valueChanged, this, &LayersPanel::setLayerOpacity);
    fl->addWidget(m_opacity, 1);
    layout->addWidget(m_footer);
}

void LayersPanel::refreshIcons()
{
    m_drawingOnly->setIcon(icon(QStringLiteral("layers/filter-drawing")));
    m_hideShy->setIcon(icon(QStringLiteral("layers/shy-hide")));
    m_add->setIcon(icon(QStringLiteral("actions/layer-add")));
    m_delete->setIcon(icon(QStringLiteral("actions/delete")));
}

void LayersPanel::fillAddMenu(QMenu *menu)
{
    struct Item {
        LayerType type;
        const char *text;
    };
    const Item items[] = {
        { LayerType::Drawing, QT_TR_NOOP("Drawing Layer") },
        { LayerType::Peg, QT_TR_NOOP("Peg") },
        { LayerType::Group, QT_TR_NOOP("Group") },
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

// --- Filters ----------------------------------------------------------------------------

void LayersPanel::setSearchText(const QString &text)
{
    if (m_search && m_search->text() != text) {
        QSignalBlocker b(m_search);
        m_search->setText(text);
    }
    m_model->setSearchText(text);
    syncExpansion();
    syncCurrent();
}

void LayersPanel::setDrawingLayersOnly(bool on)
{
    if (m_drawingOnly && m_drawingOnly->isChecked() != on) {
        QSignalBlocker b(m_drawingOnly);
        m_drawingOnly->setChecked(on);
    }
    m_model->setDrawingLayersOnly(on);
    syncExpansion();
    syncCurrent();
}

void LayersPanel::setHideShyLayers(bool on)
{
    if (!m_doc || m_doc->viewOptions().hideShyLayers == on)
        return;
    ViewOptions v = m_doc->viewOptions();
    v.hideShyLayers = on;
    m_doc->setViewOptions(v);
}

// --- Sync ----------------------------------------------------------------------------------

void LayersPanel::syncExpansion()
{
    if (m_syncing)
        return;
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
    m_syncing = false;
}

void LayersPanel::syncCurrent()
{
    if (m_syncing || !m_doc)
        return;
    m_syncing = true;
    const QModelIndex i = m_model->indexForUid(m_doc->currentLayerUid());
    if (i.isValid()) {
        if (m_view->currentIndex() != i)
            m_view->setCurrentIndex(i);
        // Make sure the row is reachable: open collapsed ancestors only in the view.
        m_view->scrollTo(i);
    } else {
        m_view->setCurrentIndex(QModelIndex());
        m_view->clearSelection();
    }
    m_syncing = false;
}

void LayersPanel::syncFooter()
{
    const Layer *l = m_doc ? m_doc->currentLayer() : nullptr;
    m_footer->setEnabled(l != nullptr);
    if (!l)
        return;
    {
        QSignalBlocker b(m_opacity);
        m_opacity->setValue(l->transform.opacityAt(m_doc->currentFrame()) * 100.0);
    }
    QSignalBlocker b2(m_blend);
    if (l->isContainer() && m_blend->count() == int(BlendMode::PassThrough))
        m_blend->addItem(blendModeName(BlendMode::PassThrough));
    else if (!l->isContainer() && m_blend->count() > int(BlendMode::PassThrough))
        m_blend->removeItem(int(BlendMode::PassThrough));
    m_blend->setCurrentIndex(int(l->blend));
}

void LayersPanel::syncHeader()
{
    if (!m_doc)
        return;
    QSignalBlocker b(m_hideShy);
    m_hideShy->setChecked(m_doc->viewOptions().hideShyLayers);
    m_view->viewport()->update();
}

// --- Edits ----------------------------------------------------------------------------------

void LayersPanel::toggleVisible(Uid uid)
{
    const Layer *l = m_doc ? m_doc->layer(uid) : nullptr;
    if (!l)
        return;
    m_doc->modifyLayer(uid, tr("Toggle Visibility"), [](Layer &x) { x.visible = !x.visible; });
}

void LayersPanel::toggleLocked(Uid uid)
{
    const Layer *l = m_doc ? m_doc->layer(uid) : nullptr;
    if (!l)
        return;
    m_doc->modifyLayer(uid, tr("Toggle Lock"), [](Layer &x) { x.locked = !x.locked; });
}

void LayersPanel::toggleShy(Uid uid)
{
    const Layer *l = m_doc ? m_doc->layer(uid) : nullptr;
    if (!l)
        return;
    m_doc->modifyLayer(uid, tr("Toggle Shy"), [](Layer &x) { x.shy = !x.shy; });
}

void LayersPanel::toggleSolo(Uid uid)
{
    if (!m_doc || !m_doc->layer(uid))
        return;
    ViewOptions v = m_doc->viewOptions();
    v.soloLayer = v.soloLayer == uid ? 0 : uid;
    m_doc->setViewOptions(v);
}

void LayersPanel::setLayerOpacity(double percent)
{
    Layer *l = m_doc ? m_doc->currentLayer() : nullptr;
    if (!l)
        return;
    m_doc->setChannelValue(l->uid, Channel::Opacity, m_doc->currentFrame(), percent,
        QStringLiteral("layers-opacity-f%1").arg(m_doc->currentFrame()));
}

void LayersPanel::setLayerBlend(int blendIndex)
{
    Layer *l = m_doc ? m_doc->currentLayer() : nullptr;
    if (!l || blendIndex < 0 || blendIndex >= blendModeNames().size() || int(l->blend) == blendIndex
        || (blendIndex == int(BlendMode::PassThrough) && !l->isContainer()))
        return;
    const BlendMode mode = BlendMode(blendIndex);
    m_doc->modifyLayer(l->uid, tr("Set Blend Mode"), [mode](Layer &x) { x.blend = mode; });
}

void LayersPanel::setTagColor(Uid uid, const QColor &colour)
{
    if (!m_doc || !m_doc->layer(uid))
        return;
    m_doc->modifyLayer(uid, tr("Set Layer Colour Label"), [colour](Layer &x) { x.tagColor = colour; });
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
        m_doc->removeLayer(m_doc->currentLayerUid());
}

// --- Context menu ------------------------------------------------------------------------------

void LayersPanel::showContextMenu(const QPoint &pos)
{
    const QModelIndex idx = m_view->indexAt(pos);
    Layer *l = m_model->layerAt(idx);
    if (l && m_doc)
        m_doc->setCurrentLayer(l->uid);

    QMenu menu(this);
    QMenu *add = menu.addMenu(icon(QStringLiteral("actions/layer-add")), tr("New"));
    fillAddMenu(add);
    if (l) {
        const Uid uid = l->uid;
        menu.addSeparator();
        connect(menu.addAction(icon(QStringLiteral("actions/duplicate")), tr("Duplicate")),
            &QAction::triggered, this, [this, uid]() { m_doc->duplicateLayer(uid); });
        connect(menu.addAction(tr("Rename")), &QAction::triggered, this,
            [this, uid]() { m_view->edit(m_model->indexForUid(uid)); });
        connect(menu.addAction(icon(QStringLiteral("actions/delete")), tr("Delete")),
            &QAction::triggered, this, &LayersPanel::deleteCurrent);
        menu.addSeparator();

        QMenu *label = menu.addMenu(tr("Colour Label"));
        QAction *none = label->addAction(tr("None"));
        none->setCheckable(true);
        none->setChecked(!l->tagColor.isValid());
        connect(none, &QAction::triggered, this, [this, uid]() { setTagColor(uid, QColor()); });
        for (const TagColour &lc : layerTagColours()) {
            QAction *a = label->addAction(
                QIcon(swatch(lc.colour)), QCoreApplication::translate("wp::LayerTags", lc.name));
            a->setCheckable(true);
            a->setChecked(l->tagColor == lc.colour);
            const QColor colour = lc.colour;
            connect(a, &QAction::triggered, this, [this, uid, colour]() { setTagColor(uid, colour); });
        }

        if (l->isDrawingLayer()) {
            AppContext ctx;
            ctx.doc = m_doc;
            ctx.window = qobject_cast<QMainWindow *>(window());
            for (const auto &cmd : CommandRegistry::commands()) {
                if (cmd.id != QLatin1String("layer.rasterize")
                    && cmd.id != QLatin1String("layer.convertToDrawingColor")
                    && cmd.id != QLatin1String("layer.transferDown")
                    && cmd.id != QLatin1String("layer.monochrome"))
                    continue;
                QAction *action = menu.addAction(QCoreApplication::translate("wp::Commands", cmd.text));
                action->setEnabled(!cmd.enabled || cmd.enabled(ctx));
                if (cmd.checked) {
                    action->setCheckable(true);
                    action->setChecked(cmd.checked(ctx));
                }
                connect(action, &QAction::triggered, this, [ctx, uid, run = cmd.run]() {
                    if (ctx.doc->currentLayerUid() == uid)
                        run(ctx);
                });
            }
            QMenu *art = menu.addMenu(tr("Set Art Layer Mode"));
            for (int i = 0; i < kArtLayerCount; ++i) {
                const ArtLayer layer = ArtLayer(i);
                QMenu *sub = art->addMenu(artLayerName(layer));
                for (ArtMode mode : { ArtMode::Vector, ArtMode::Bitmap }) {
                    QAction *a = sub->addAction(
                        mode == ArtMode::Vector ? tr("Vector") : tr("Bitmap"));
                    a->setCheckable(true);
                    a->setChecked(l->artMode[size_t(i)] == mode);
                    connect(a, &QAction::triggered, this, [this, uid, layer, mode]() {
                        m_doc->modifyLayer(uid,
                            tr("Set %1 Art Mode").arg(artLayerName(layer)),
                            [layer, mode](Layer &x) { x.artMode[size_t(layer)] = mode; });
                    });
                }
            }
        }
        menu.addSeparator();
        QAction *solo = menu.addAction(icon(QStringLiteral("layers/solo")), tr("Solo"));
        solo->setCheckable(true);
        solo->setChecked(m_doc->viewOptions().soloLayer == uid);
        connect(solo, &QAction::triggered, this, [this, uid]() { toggleSolo(uid); });
        QAction *shy = menu.addAction(icon(QStringLiteral("layers/shy")), tr("Shy"));
        shy->setCheckable(true);
        shy->setChecked(l->shy);
        connect(shy, &QAction::triggered, this, [this, uid]() { toggleShy(uid); });
    }
    menu.exec(m_view->viewport()->mapToGlobal(pos));
}

WP_REGISTER_PANEL({ "layers", QT_TRANSLATE_NOOP("wp::Panels", "Layers"), Qt::RightDockWidgetArea,
    true, 15, "right-top",
    [](const wp::AppContext &ctx, QWidget *parent) -> QWidget * {
        return new LayersPanel(ctx, parent);
    } })

} // namespace wp
