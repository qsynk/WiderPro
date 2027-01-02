#include "panels/layers/LayerView.h"

#include "app/LayerOps.h"
#include "app/Theme.h"
#include "panels/layers/LayerTreeModel.h"
#include "widgets/KeyUtil.h"
#include "widgets/kit/Panel.h"

#include <QContextMenuEvent>
#include <QDrag>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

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

    QStringList badgeIcons(const Document &doc, const Layer &l)
    {
        QStringList out;
        if (l.clipToBelow)
            out << QStringLiteral("layers/clip");
        if (l.mask)
            out << QStringLiteral("layers/mask");
        if (std::any_of(l.effects.begin(), l.effects.end(),
                [](const LayerEffect &e) { return e.enabled; }))
            out << QStringLiteral("actions/effects");
        if (l.lockAlpha)
            out << QStringLiteral("layers/lock-alpha");
        if (l.reference)
            out << QStringLiteral("actions/reference");
        if (l.draft)
            out << QStringLiteral("layers/rough");
        if (l.shy)
            out << QStringLiteral("layers/shy");
        if (layerops::soloed(doc).contains(l.uid))
            out << QStringLiteral("layers/solo");
        return out;
    }

} // namespace

// --- Row geometry ---------------------------------------------------------------------

int LayerRow::height(LayerRowSize size)
{
    switch (size) {
    case LayerRowSize::Small:
        return std::max(kit::px(26), kit::touch() ? kit::rowHeight() : 0);
    case LayerRowSize::Medium:
        return kit::px(40);
    case LayerRowSize::Large:
        break;
    }
    return kit::px(58);
}

QSize LayerRow::thumbSize(LayerRowSize size)
{
    switch (size) {
    case LayerRowSize::Small:
        return QSize(kit::px(30), kit::px(18));
    case LayerRowSize::Medium:
        return QSize(kit::px(46), kit::px(30));
    case LayerRowSize::Large:
        break;
    }
    return QSize(kit::px(80), kit::px(48));
}

LayerRow LayerRow::of(const QRect &item, int viewportWidth, LayerRowSize size, bool clipped)
{
    LayerRow row;
    const int button = kit::px(22);
    const int right = viewportWidth - kit::px(3);
    const int cy = item.top() + item.height() / 2;
    row.eye = QRect(right - button, cy - button / 2, button, button);
    row.lock = row.eye.translated(-button, 0);
    const QSize t = thumbSize(size);
    const int left = item.left() + kit::px(clipped ? 10 : 2);
    row.thumb = QRect(left, cy - t.height() / 2, t.width(), t.height());
    const int textLeft = row.thumb.right() + kit::px(6);
    row.text = QRect(textLeft, item.top(), std::max(kit::px(20), right - textLeft), item.height());
    const int barWidth = std::max(kit::px(30), row.lock.left() - textLeft - kit::px(2));
    row.opacityBar = QRect(textLeft, item.bottom() - kit::px(4), barWidth, kit::px(3));
    row.opacityHit = QRect(textLeft, item.bottom() - kit::px(8), barWidth, kit::px(9));
    return row;
}

// --- Delegate -------------------------------------------------------------------------

LayerDelegate::LayerDelegate(LayerTreeModel *model, Document *doc, QObject *parent)
    : QStyledItemDelegate(parent)
    , m_model(model)
    , m_doc(doc)
{
}

QSize LayerDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const
{
    const auto *view = qobject_cast<const LayerTreeView *>(option.widget);
    return QSize(kit::px(80), LayerRow::height(view ? view->rowSize() : LayerRowSize::Medium));
}

void LayerDelegate::paint(
    QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    const auto *view = qobject_cast<const LayerTreeView *>(option.widget);
    const Layer *layer = m_model ? m_model->layerAt(index) : nullptr;
    if (!layer || !m_doc || !view)
        return;
    const ThemeColors &c = Theme::colors();
    const LayerRowSize size = view->rowSize();
    const LayerRow row = LayerRow::of(
        option.rect, view->viewport()->width(), size, layer->clipToBelow);
    const bool current = layer->uid == m_doc->currentLayerUid();
    const bool chosen = current || (option.state & QStyle::State_Selected);
    const bool hover = view->isHovered(index);
    const bool shown = layer->isEffectivelyVisible();
    const QVector<Uid> solo = layerops::soloed(*m_doc);
    const bool dimmed = !shown || (!solo.isEmpty() && !solo.contains(layer->uid));
    const QColor textColor = chosen ? kit::rowText(true) : c.text;

    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);
    p->setRenderHint(QPainter::SmoothPixmapTransform, true);
    if (chosen || hover) {
        QColor bg = chosen ? kit::selected() : kit::hover();
        if (chosen && !current)
            bg.setAlphaF(bg.alphaF() * 0.6);
        p->fillRect(QRect(option.rect.left(), option.rect.top() + 1,
                        view->viewport()->width() - option.rect.left(), option.rect.height() - 2),
            bg);
    }

    // A clipped layer points down at the one it is clipped to.
    if (layer->clipToBelow) {
        const QPointF m(row.thumb.left() - kit::px(5), row.thumb.center().y());
        p->setPen(QPen(c.accent, kit::px(1.6), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p->drawPolyline(QPolygonF({ m + QPointF(-kit::px(2.5), 0), m + QPointF(0, kit::px(3)),
            m + QPointF(kit::px(2.5), 0) }));
        p->drawLine(m + QPointF(0, -kit::px(5)), m + QPointF(0, kit::px(3)));
    }

    // Thumbnail, or the kind of layer.
    p->setOpacity(dimmed ? 0.45 : 1.0);
    const QPixmap pm = m_model->thumbnail(layer);
    if (layer->isDrawingLayer() || !pm.isNull()) {
        QPainterPath clip;
        clip.addRoundedRect(QRectF(row.thumb), kit::px(3), kit::px(3));
        p->fillPath(clip, c.base);
        if (!pm.isNull()) {
            p->save();
            p->setClipPath(clip);
            p->drawPixmap(row.thumb, pm);
            p->restore();
        }
        p->setPen(QPen(c.border, 1));
        p->setBrush(Qt::NoBrush);
        p->drawRoundedRect(
            QRectF(row.thumb).adjusted(0.5, 0.5, -0.5, -0.5), kit::px(3), kit::px(3));
    } else {
        const int e = std::min(row.thumb.height(), kit::px(24));
        icon(typeIconName(layer->type))
            .paint(p, QRect(row.thumb.center() - QPoint(e / 2, e / 2), QSize(e, e)));
    }
    p->setOpacity(1.0);

    // Lock and eye: when set, and on the row under the pointer.
    const bool showLock = layer->locked || hover || current;
    const bool showEye = !layer->visible || hover || current;
    const int inset = kit::px(3);
    if (showEye) {
        p->setOpacity(!layer->visible || hover ? 1.0 : 0.55);
        icon(layer->visible ? QStringLiteral("actions/eye") : QStringLiteral("actions/eye-off"))
            .paint(p, row.eye.adjusted(inset, inset, -inset, -inset));
    }
    if (showLock) {
        p->setOpacity(layer->locked || hover ? 1.0 : 0.55);
        icon(layer->locked ? QStringLiteral("actions/lock") : QStringLiteral("actions/unlock"))
            .paint(p, row.lock.adjusted(inset, inset, -inset, -inset), Qt::AlignCenter,
                QIcon::Normal, layer->locked ? QIcon::On : QIcon::Off);
    }
    p->setOpacity(1.0);

    const int textRight = (showLock ? row.lock.left() : showEye ? row.eye.left()
                                                                : row.text.right())
        - kit::px(2);
    const QStringList badges = badgeIcons(*m_doc, *layer);
    const double opacity = layer->transform.opacityAt(m_doc->currentFrame());
    const bool faded = opacity < 0.999;
    // Folders pass through unless told otherwise: nothing to say about that.
    const bool plain = layer->blend == BlendMode::Normal || layer->blend == BlendMode::PassThrough;
    QString note = plain ? QString() : blendModeName(layer->blend);
    if (faded) {
        const QString percent = QStringLiteral("%1%").arg(qRound(opacity * 100));
        note = note.isEmpty() ? percent : percent + QLatin1Char(' ') + note;
    }
    const bool info = !badges.isEmpty() || !note.isEmpty();
    const bool twoLines = size != LayerRowSize::Small && info;

    QFont small = option.font;
    small.setPointSizeF(option.font.pointSizeF() * 0.85);
    const QFontMetrics fm(option.font), sm(small);
    const int badge = kit::px(13);
    const int badgesWidth = int(badges.size()) * (badge + kit::px(2))
        + (note.isEmpty() ? 0 : sm.horizontalAdvance(note) + kit::px(2));
    QRect nameRect(row.text.left(), row.text.top(), textRight - row.text.left(), row.text.height());
    QRect infoRect = nameRect;
    if (twoLines) {
        const int lines = fm.height() + badge;
        const int top = row.text.top() + (row.text.height() - lines) / 2 - kit::px(1);
        nameRect = QRect(nameRect.left(), top, nameRect.width(), fm.height());
        infoRect = QRect(infoRect.left(), top + fm.height() + kit::px(1), infoRect.width(), badge);
    } else if (info) {
        const int w = std::min(badgesWidth, std::max(0, nameRect.width() - kit::px(36)));
        infoRect = QRect(textRight - w, row.text.top(), w, row.text.height());
        nameRect.setRight(infoRect.left() - kit::px(3));
    }
    p->setFont(option.font);
    p->setPen(dimmed && !chosen ? c.textDim : textColor);
    p->drawText(nameRect, Qt::AlignVCenter | Qt::AlignLeft,
        fm.elidedText(layer->name, Qt::ElideRight, nameRect.width()));

    int x = infoRect.left();
    for (const QString &name : badges) {
        if (x + badge > infoRect.right() + 1)
            break;
        icon(name).paint(p, QRect(x, infoRect.center().y() - badge / 2, badge, badge));
        x += badge + kit::px(2);
    }
    if (!note.isEmpty() && infoRect.right() - x > kit::px(12)) {
        p->setFont(small);
        p->setPen(chosen ? textColor : c.textDim);
        const QRect r(x, infoRect.top(), infoRect.right() - x + 1, infoRect.height());
        p->drawText(r, Qt::AlignVCenter | Qt::AlignLeft,
            sm.elidedText(note, Qt::ElideRight, r.width()));
    }

    // Opacity, to be dragged.
    if (faded || hover) {
        p->setPen(Qt::NoPen);
        QColor groove = textColor;
        groove.setAlphaF(0.18);
        p->setBrush(groove);
        p->drawRoundedRect(QRectF(row.opacityBar), kit::px(1.5), kit::px(1.5));
        QRectF filled(row.opacityBar);
        filled.setWidth(filled.width() * opacity);
        p->setBrush(c.accent);
        p->drawRoundedRect(filled, kit::px(1.5), kit::px(1.5));
    }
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
    const auto *view = qobject_cast<const LayerTreeView *>(option.widget);
    if (!view)
        return;
    const QRect text = view->parts(index).text;
    const int h = std::min(option.rect.height() - 2, editor->sizeHint().height());
    editor->setGeometry(text.left() - kit::px(2), option.rect.center().y() - h / 2,
        text.width(), h);
}

// --- View -----------------------------------------------------------------------------

LayerTreeView::LayerTreeView(Document *doc, QWidget *parent)
    : QTreeView(parent)
    , m_doc(doc)
{
    setHeaderHidden(true);
    setUniformRowHeights(true);
    setIndentation(kit::px(14));
    setRootIsDecorated(true);
    setExpandsOnDoubleClick(false);
    setAnimated(false);
    kit::makeFlat(this);
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    setDragEnabled(true);
    setAcceptDrops(true);
    setDropIndicatorShown(false);
    setDragDropMode(QAbstractItemView::DragDrop);
    setDefaultDropAction(Qt::MoveAction);
    setMouseTracking(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    verticalScrollBar()->setSingleStep(LayerRow::height(m_size));
    setFocusPolicy(Qt::StrongFocus);
    // Rows are painted by the delegate; keep the style's selection fill out of the way.
    QPalette pal = palette();
    pal.setColor(QPalette::Highlight, Qt::transparent);
    setPalette(pal);
}

void LayerTreeView::setRowSize(LayerRowSize size)
{
    if (size == m_size)
        return;
    m_size = size;
    verticalScrollBar()->setSingleStep(LayerRow::height(size));
    scheduleDelayedItemsLayout();
}

const Layer *LayerTreeView::layerAt(const QModelIndex &index) const
{
    const auto *m = qobject_cast<const LayerTreeModel *>(model());
    return m ? m->layerAt(index) : nullptr;
}

LayerRow LayerTreeView::parts(const QModelIndex &index) const
{
    const Layer *l = layerAt(index);
    return LayerRow::of(visualRect(index), viewport()->width(), m_size, l && l->clipToBelow);
}

LayerTreeView::Part LayerTreeView::partAt(const QModelIndex &index, const QPoint &pos) const
{
    if (!index.isValid())
        return Part::None;
    const LayerRow row = parts(index);
    const QRect item = visualRect(index);
    if (row.eye.adjusted(0, -item.height(), 0, item.height()).contains(pos))
        return Part::Eye;
    if (row.lock.contains(pos))
        return Part::Lock;
    if (row.opacityHit.contains(pos))
        return Part::Opacity;
    if (row.thumb.contains(pos))
        return Part::Thumb;
    return item.contains(pos) ? Part::Text : Part::None;
}

QVector<Uid> LayerTreeView::selectedUids() const
{
    QVector<Uid> out;
    if (!selectionModel())
        return out;
    const QModelIndexList rows = selectionModel()->selectedIndexes();
    out.reserve(rows.size());
    for (const QModelIndex &i : rows) {
        if (const Layer *l = layerAt(i))
            out.push_back(l->uid);
    }
    return out;
}

void LayerTreeView::drawBranches(
    QPainter *p, const QRect &rect, const QModelIndex &index) const
{
    const Layer *layer = layerAt(index);
    if (!layer)
        return;
    const ThemeColors &c = Theme::colors();
    const bool current = m_doc && layer->uid == m_doc->currentLayerUid();
    const bool chosen = current || (selectionModel() && selectionModel()->isSelected(index));
    if (chosen || index == m_hover) {
        QColor bg = chosen ? kit::selected() : kit::hover();
        if (chosen && !current)
            bg.setAlphaF(bg.alphaF() * 0.6);
        p->fillRect(rect.adjusted(0, 1, 0, -1), bg);
    }
    // Colour label stripe at the very left of the row.
    if (layer->tagColor.isValid())
        p->fillRect(QRect(0, rect.top() + 2, kit::px(4), rect.height() - 4), layer->tagColor);

    if (model()->rowCount(index) == 0)
        return;
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);
    p->setPen(QPen(c.textDim, kit::px(1.6), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const QPointF m(rect.right() - indentation() / 2.0 + 1, rect.center().y() + 0.5);
    const double s = kit::px(3.5);
    QPolygonF poly;
    if (isExpanded(index))
        poly << m + QPointF(-s, -s / 2) << m + QPointF(0, s / 2) << m + QPointF(s, -s / 2);
    else
        poly << m + QPointF(-s / 2, -s) << m + QPointF(s / 2, 0) << m + QPointF(-s / 2, s);
    p->drawPolyline(poly);
    p->restore();
}

void LayerTreeView::mousePressEvent(QMouseEvent *e)
{
    const QPoint pos = e->position().toPoint();
    const QModelIndex idx = indexAt(pos);
    const Layer *l = layerAt(idx);
    m_opacityLayer = 0;
    if (l && e->button() == Qt::LeftButton) {
        const Uid uid = l->uid;
        const Part part = partAt(idx, pos);
        if (part == Part::Eye) {
            const bool only = e->modifiers().testFlag(Qt::AltModifier);
            if (!only) {
                m_swiping = true;
                m_swipeVisible = !l->visible;
                emit swipeStarted();
            }
            emit eyeClicked(uid, only);
            e->accept();
            return;
        }
        if (part == Part::Lock) {
            emit lockClicked(uid);
            e->accept();
            return;
        }
        if (part == Part::Thumb && e->modifiers().testFlag(Qt::ControlModifier)) {
            emit selectionFromLayerRequested(
                uid, e->modifiers() & ~Qt::KeyboardModifiers(Qt::ControlModifier));
            e->accept();
            return;
        }
        if (part == Part::Opacity && e->modifiers() == Qt::NoModifier) {
            m_opacityLayer = uid;
            m_pressPos = pos;
            m_drag = 0;
        }
    }
    QTreeView::mousePressEvent(e);
}

void LayerTreeView::mouseMoveEvent(QMouseEvent *e)
{
    const QPoint pos = e->position().toPoint();
    const QModelIndex idx = indexAt(pos);
    if (idx != m_hover) {
        const QModelIndex old = m_hover;
        m_hover = idx;
        for (const QModelIndex &i : { old, idx }) {
            if (i.isValid()) {
                const QRect r = visualRect(i);
                viewport()->update(QRect(0, r.top(), viewport()->width(), r.height()));
            }
        }
    }
    if (m_swiping) {
        if (const Layer *l = layerAt(idx); l && l->visible != m_swipeVisible)
            emit eyeSwiped(l->uid, m_swipeVisible);
        e->accept();
        return;
    }
    if (m_opacityLayer && (e->buttons() & Qt::LeftButton)) {
        const QPoint d = pos - m_pressPos;
        if (!m_drag && std::abs(d.x()) >= kit::px(4) && std::abs(d.x()) > std::abs(d.y()))
            m_drag = layerops::newDragSerial();
        if (m_drag) {
            const auto *m = qobject_cast<const LayerTreeModel *>(model());
            const QModelIndex i = m ? m->indexForUid(m_opacityLayer) : QModelIndex();
            if (i.isValid()) {
                const QRect bar = parts(i).opacityBar;
                const double f = double(pos.x() - bar.left()) / std::max(1, bar.width());
                emit opacityDragged(m_opacityLayer, std::round(std::clamp(f, 0.0, 1.0) * 100), m_drag);
            }
            e->accept();
            return;
        }
        if (std::abs(d.y()) < kit::px(8))
            return; // Not yet clear whether this changes the opacity or moves the row
        m_opacityLayer = 0;
    }
    if (!e->buttons() && idx.isValid()) {
        if (partAt(idx, pos) == Part::Opacity)
            viewport()->setCursor(Qt::SizeHorCursor);
        else
            viewport()->unsetCursor();
    }
    QTreeView::mouseMoveEvent(e);
}

void LayerTreeView::endSwipe()
{
    if (m_swiping) {
        m_swiping = false;
        emit swipeFinished();
    }
}

void LayerTreeView::mouseReleaseEvent(QMouseEvent *e)
{
    const bool used = m_swiping || m_drag;
    endSwipe();
    m_opacityLayer = 0;
    m_drag = 0;
    if (used) {
        e->accept();
        return;
    }
    QTreeView::mouseReleaseEvent(e);
}

void LayerTreeView::mouseDoubleClickEvent(QMouseEvent *e)
{
    const QPoint pos = e->position().toPoint();
    const QModelIndex idx = indexAt(pos);
    const Part part = partAt(idx, pos);
    if (part == Part::Eye || part == Part::Lock) {
        mousePressEvent(e);
        return;
    }
    QTreeView::mouseDoubleClickEvent(e);
}

void LayerTreeView::contextMenuEvent(QContextMenuEvent *e)
{
    const QPoint pos = viewport()->mapFromGlobal(e->globalPos());
    const QModelIndex idx = e->reason() == QContextMenuEvent::Keyboard ? currentIndex()
                                                                       : indexAt(pos);
    const Layer *l = layerAt(idx);
    emit cardRequested(l ? l->uid : 0,
        e->reason() == QContextMenuEvent::Keyboard ? visualRect(idx).center() : pos);
    e->accept();
}

void LayerTreeView::leaveEvent(QEvent *e)
{
    m_hover = QModelIndex();
    viewport()->update();
    QTreeView::leaveEvent(e);
}

void LayerTreeView::hideEvent(QHideEvent *e)
{
    endSwipe();
    QTreeView::hideEvent(e);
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

// --- Drag and drop --------------------------------------------------------------------

LayerTreeView::Drop LayerTreeView::dropAt(const QPoint &pos) const
{
    Drop drop;
    if (!m_doc)
        return drop;
    drop.parent = m_doc->rootLayer()->uid;
    QModelIndex idx = indexAt(pos);
    const Layer *l = layerAt(idx);
    if (!l) {
        // Below the last row: to the back of everything.
        int bottom = 0;
        if (model()->rowCount() > 0) {
            QModelIndex last = model()->index(model()->rowCount() - 1, 0);
            while (isExpanded(last) && model()->rowCount(last) > 0)
                last = model()->index(model()->rowCount(last) - 1, 0, last);
            bottom = visualRect(last).bottom();
        }
        drop.line = QRect(indentation(), bottom, viewport()->width() - indentation(), 0);
        return drop;
    }
    const QRect r = visualRect(idx);
    const double f = double(pos.y() - r.top()) / std::max(1, r.height());
    const bool open = isExpanded(idx) && model()->rowCount(idx) > 0;
    const QRect above(r.left(), r.top(), viewport()->width() - r.left(), 0);
    if (l->isContainer() && f >= 0.28 && (f <= 0.72 || open)) {
        drop.parent = l->uid;
        drop.before = l->children.empty() ? 0 : l->children.front()->uid;
        drop.into = true;
        drop.line = QRect(r.left(), r.top(), viewport()->width() - r.left(), r.height());
        return drop;
    }
    drop.parent = l->parent->uid;
    if (f < 0.5) {
        drop.before = l->uid;
        drop.line = above;
    } else {
        const int next = l->indexInParent() + 1;
        if (next < int(l->parent->children.size()))
            drop.before = l->parent->children[size_t(next)]->uid;
        drop.line = above.translated(0, r.height());
    }
    return drop;
}

QPixmap LayerTreeView::dragChip() const
{
    const QVector<Uid> uids = selectedUids();
    const Layer *first = m_doc && !uids.isEmpty() ? m_doc->layer(uids.first()) : nullptr;
    if (!first)
        return {};
    const QString text = uids.size() > 1 ? tr("%n layers", nullptr, int(uids.size())) : first->name;
    const QFontMetrics fm(font());
    const QString shown = fm.elidedText(text, Qt::ElideRight, kit::px(130));
    const QSize size(fm.horizontalAdvance(shown) + kit::px(18), fm.height() + kit::px(8));
    const qreal dpr = devicePixelRatioF();
    QPixmap pm(size * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(kit::card());
    QPainter p(&pm);
    p.setFont(font());
    p.setPen(QPen(Theme::colors().accent, 1));
    p.drawRect(QRectF(0.5, 0.5, size.width() - 1, size.height() - 1));
    p.setPen(Theme::colors().text);
    p.drawText(QRect(QPoint(), size), Qt::AlignCenter, shown);
    return pm;
}

void LayerTreeView::startDrag(Qt::DropActions)
{
    QMimeData *data = model()->mimeData(selectionModel()->selectedIndexes());
    if (!data)
        return;
    auto *drag = new QDrag(this);
    drag->setMimeData(data);
    drag->setPixmap(dragChip());
    drag->setHotSpot(QPoint(-kit::px(14), -kit::px(10))); // Below and right of the pointer
    drag->exec(Qt::MoveAction);
    m_drop.reset(); // Also when the drag was given up
    viewport()->update();
}

void LayerTreeView::dragMoveEvent(QDragMoveEvent *e)
{
    QTreeView::dragMoveEvent(e); // Scrolls at the edges
    if (!e->mimeData()->hasFormat(QString::fromLatin1(LayerTreeModel::kMimeType))) {
        e->ignore();
        return;
    }
    m_drop = dropAt(e->position().toPoint());
    e->setDropAction(Qt::MoveAction);
    e->accept();
    viewport()->update();
}

void LayerTreeView::dragLeaveEvent(QDragLeaveEvent *e)
{
    m_drop.reset();
    viewport()->update();
    QTreeView::dragLeaveEvent(e);
}

void LayerTreeView::dropEvent(QDropEvent *e)
{
    const QByteArray data = e->mimeData()->data(QString::fromLatin1(LayerTreeModel::kMimeType));
    const Drop drop = dropAt(e->position().toPoint());
    m_drop.reset();
    stopAutoScroll();
    setState(NoState);
    viewport()->update();
    QVector<Uid> uids;
    for (const QByteArray &part : data.split(',')) {
        if (const Uid uid = part.toULongLong())
            uids.push_back(uid);
    }
    // Ignored for the view's own bookkeeping, which would remove the rows.
    e->setDropAction(Qt::IgnoreAction);
    e->accept();
    if (!uids.isEmpty())
        emit moveRequested(uids, drop.parent, drop.before);
}

void LayerTreeView::paintEvent(QPaintEvent *e)
{
    QTreeView::paintEvent(e);
    if (!m_drop)
        return;
    QPainter p(viewport());
    p.setRenderHint(QPainter::Antialiasing, true);
    const QColor accent = Theme::colors().accent;
    if (m_drop->into) {
        p.setPen(QPen(accent, kit::px(2)));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(
            QRectF(m_drop->line).adjusted(1, 1, -kit::px(2), -1), kit::px(5), kit::px(5));
        return;
    }
    const int y = std::clamp(m_drop->line.top(), kit::px(2), viewport()->height() - kit::px(2));
    const int x = m_drop->line.left() + kit::px(3);
    p.setPen(QPen(accent, kit::px(2.5), Qt::SolidLine, Qt::RoundCap));
    p.drawLine(x + kit::px(4), y, viewport()->width() - kit::px(4), y);
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(QPointF(x, y), kit::px(3), kit::px(3));
}

} // namespace wp
