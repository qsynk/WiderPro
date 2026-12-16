#include "widgets/KeyUtil.h"
#include "widgets/colour/SwatchView.h"

#include "app/Theme.h"
#include "widgets/colour/ColourWidgets.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>

namespace wp {

namespace {
constexpr int kListRow = 28;
}

SwatchView::SwatchView(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::MinimumExpanding);
}

void SwatchView::setSwatches(const QVector<Swatch> &swatches)
{
    m_swatches = swatches;
    QSet<ColorId> keep;
    for (const Swatch &s : m_swatches)
        if (m_selection.contains(s.id))
            keep.insert(s.id);
    m_selection = keep;
    m_hover = -1;
    updateGeometry();
    update();
}

void SwatchView::setCurrent(ColorId id)
{
    if (m_current == id)
        return;
    m_current = id;
    update();
}

void SwatchView::setMode(Mode mode)
{
    if (m_mode == mode)
        return;
    m_mode = mode;
    updateGeometry();
    update();
}

void SwatchView::setSelection(const QSet<ColorId> &sel)
{
    m_selection = sel;
    update();
    emit selectionChanged();
}

int SwatchView::columns(int w) const
{
    return std::max(1, (w + gap()) / (cell() + gap()));
}

int SwatchView::heightForWidth(int w) const
{
    if (m_mode == Mode::List)
        return std::max(1, int(m_swatches.size())) * kListRow + 4;
    const int cols = columns(w);
    const int rows = std::max(1, (int(m_swatches.size()) + cols - 1) / cols);
    return rows * (cell() + gap()) + 2;
}

QSize SwatchView::sizeHint() const
{
    return { 200, heightForWidth(200) };
}

QRect SwatchView::itemRect(int i) const
{
    if (m_mode == Mode::List)
        return QRect(0, i * kListRow, width(), kListRow - 2);
    const int cols = columns(width());
    return QRect((i % cols) * (cell() + gap()) + 1, (i / cols) * (cell() + gap()) + 1, cell(), cell());
}

int SwatchView::indexAt(const QPoint &p) const
{
    for (int i = 0; i < m_swatches.size(); ++i)
        if (itemRect(i).contains(p))
            return i;
    return -1;
}

int SwatchView::dropIndexAt(const QPoint &p) const
{
    // Insert-before index in [0, n]
    const int n = m_swatches.size();
    for (int i = 0; i < n; ++i) {
        const QRect r = itemRect(i);
        if (m_mode == Mode::List) {
            if (p.y() < r.center().y())
                return i;
        } else if (p.y() < r.top()) {
            return i;
        } else if (p.y() <= r.bottom() + gap() && p.x() < r.center().x()) {
            return i;
        }
    }
    return n;
}

static void paintSwatchChip(QPainter *p, const Swatch &s, const QRectF &r, qreal radius)
{
    QPainterPath path;
    path.addRoundedRect(r, radius, radius);
    p->save();
    p->setClipPath(path);
    paintChecker(p, r.toAlignedRect(), 5);
    p->fillPath(path, s.brush(r));
    p->restore();
    p->setPen(QPen(QColor(0, 0, 0, 70), 1));
    p->setBrush(Qt::NoBrush);
    p->drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
}

static void paintLock(QPainter *p, const QRectF &r, const QColor &fg)
{
    const QRectF b(r.right() - 11, r.bottom() - 11, 10, 10);
    p->save();
    p->setPen(Qt::NoPen);
    p->setBrush(QColor(0, 0, 0, 170));
    p->drawEllipse(b);
    p->setPen(QPen(fg, 1.2));
    p->setBrush(Qt::NoBrush);
    p->drawArc(QRectF(b.center().x() - 2, b.top() + 1.5, 4, 4), 0, 180 * 16);
    p->setPen(Qt::NoPen);
    p->setBrush(fg);
    p->drawRect(QRectF(b.center().x() - 2.5, b.center().y(), 5, 3.5));
    p->restore();
}

void SwatchView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const ThemeColors &t = Theme::colors();
    const QFontMetrics fm(font());
    for (int i = 0; i < m_swatches.size(); ++i) {
        const Swatch &s = m_swatches[i];
        const QRect r = itemRect(i);
        const bool cur = s.id == m_current;
        const bool sel = m_selection.contains(s.id);
        if (m_mode == Mode::Grid) {
            paintSwatchChip(&p, s, QRectF(r).adjusted(2, 2, -2, -2), 5);
            if (cur) {
                p.setPen(QPen(t.accent, 2));
                p.setBrush(Qt::NoBrush);
                p.drawRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), 6, 6);
            } else if (sel) {
                p.setPen(QPen(t.accent, 1, Qt::DashLine));
                p.setBrush(Qt::NoBrush);
                p.drawRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), 6, 6);
            } else if (i == m_hover) {
                p.setPen(QPen(t.textDim, 1));
                p.setBrush(Qt::NoBrush);
                p.drawRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), 6, 6);
            }
            if (s.isProtected)
                paintLock(&p, QRectF(r).adjusted(2, 2, -2, -2), Qt::white);
        } else {
            if (cur || sel || i == m_hover) {
                p.setPen(Qt::NoPen);
                QColor bg = cur ? t.accent : (sel ? t.accent : t.panelAlt);
                if (cur || sel)
                    bg.setAlpha(cur ? 70 : 40);
                p.setBrush(bg);
                p.drawRoundedRect(r, 5, 5);
            }
            const QRectF chip(r.left() + 3, r.top() + 3, 28, r.height() - 6);
            paintSwatchChip(&p, s, chip, 4);
            if (s.isProtected)
                paintLock(&p, chip, Qt::white);
            p.setPen(t.text);
            const QRect tr(r.left() + 38, r.top(), r.width() - 44, r.height());
            p.drawText(tr, Qt::AlignVCenter | Qt::AlignLeft,
                fm.elidedText(s.name, Qt::ElideRight, tr.width()));
            if (cur) {
                p.setPen(QPen(t.accent, 1.5));
                p.setBrush(Qt::NoBrush);
                p.drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 5, 5);
            }
        }
    }
    if (m_dragging && m_dropIndex >= 0) {
        p.setPen(QPen(t.accent, 2));
        const int n = m_swatches.size();
        if (m_mode == Mode::List) {
            const int y = m_dropIndex < n ? itemRect(m_dropIndex).top() - 1
                                          : itemRect(n - 1).bottom() + 1;
            p.drawLine(0, y, width(), y);
        } else if (n > 0) {
            const QRect r = m_dropIndex < n ? itemRect(m_dropIndex) : itemRect(n - 1);
            const int x = m_dropIndex < n ? r.left() - 2 : r.right() + 2;
            p.drawLine(x, r.top(), x, r.bottom());
        }
    }
}

void SwatchView::mousePressEvent(QMouseEvent *e)
{
    setFocus();
    if (e->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(e);
        return;
    }
    const int i = indexAt(e->position().toPoint());
    m_pressIndex = i;
    m_pressPos = e->position().toPoint();
    m_dragging = false;
    if (i < 0)
        return;
    const ColorId id = m_swatches[i].id;
    if (e->modifiers() & Qt::ControlModifier) {
        if (m_selection.contains(id))
            m_selection.remove(id);
        else
            m_selection.insert(id);
        m_anchor = i;
    } else if ((e->modifiers() & Qt::ShiftModifier) && m_anchor >= 0
        && m_anchor < m_swatches.size()) {
        m_selection.clear();
        for (int k = std::min(i, m_anchor); k <= std::max(i, m_anchor); ++k)
            m_selection.insert(m_swatches[k].id);
    } else {
        m_selection = { id };
        m_anchor = i;
    }
    update();
    emit selectionChanged();
    emit swatchClicked(id);
}

void SwatchView::mouseMoveEvent(QMouseEvent *e)
{
    const QPoint pos = e->position().toPoint();
    if ((e->buttons() & Qt::LeftButton) && m_pressIndex >= 0) {
        if (!m_dragging
            && (pos - m_pressPos).manhattanLength() >= QApplication::startDragDistance())
            m_dragging = true;
        if (m_dragging) {
            m_dropIndex = dropIndexAt(pos);
            setCursor(Qt::ClosedHandCursor);
            update();
        }
        return;
    }
    const int h = indexAt(pos);
    if (h != m_hover) {
        m_hover = h;
        setToolTip(h >= 0 ? m_swatches[h].name : QString());
        update();
    }
}

void SwatchView::mouseReleaseEvent(QMouseEvent *)
{
    if (m_dragging && m_pressIndex >= 0 && m_dropIndex >= 0) {
        int to = m_dropIndex;
        if (to > m_pressIndex)
            --to;
        const int from = m_pressIndex;
        m_dragging = false;
        m_pressIndex = -1;
        m_dropIndex = -1;
        unsetCursor();
        update();
        if (to != from)
            emit moveRequested(from, to);
        return;
    }
    m_dragging = false;
    m_pressIndex = -1;
    m_dropIndex = -1;
    unsetCursor();
    update();
}

void SwatchView::mouseDoubleClickEvent(QMouseEvent *e)
{
    const int i = indexAt(e->position().toPoint());
    if (i >= 0)
        emit swatchDoubleClicked(m_swatches[i].id);
}

void SwatchView::contextMenuEvent(QContextMenuEvent *e)
{
    const int i = indexAt(e->pos());
    if (i >= 0 && !m_selection.contains(m_swatches[i].id)) {
        m_selection = { m_swatches[i].id };
        update();
        emit selectionChanged();
    }
    emit contextMenuRequested(i >= 0 ? m_swatches[i].id : 0, e->globalPos());
}

void SwatchView::keyPressEvent(QKeyEvent *e)
{
    if ((e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) && m_current != 0) {
        emit deleteRequested(m_current);
        e->accept();
        return;
    }
    const int n = m_swatches.size();
    if (n > 0
        && (e->key() == Qt::Key_Left || e->key() == Qt::Key_Right || e->key() == Qt::Key_Up
            || e->key() == Qt::Key_Down)) {
        int idx = 0;
        for (int i = 0; i < n; ++i)
            if (m_swatches[i].id == m_current)
                idx = i;
        const int cols = m_mode == Mode::List ? 1 : columns(width());
        if (e->key() == Qt::Key_Left)
            idx -= 1;
        else if (e->key() == Qt::Key_Right)
            idx += 1;
        else if (e->key() == Qt::Key_Up)
            idx -= cols;
        else
            idx += cols;
        idx = std::clamp(idx, 0, n - 1);
        m_selection = { m_swatches[idx].id };
        update();
        emit selectionChanged();
        emit swatchClicked(m_swatches[idx].id);
        e->accept();
        return;
    }
    QWidget::keyPressEvent(e);
}

bool SwatchView::event(QEvent *e)
{
    if (e->type() == QEvent::ShortcutOverride) {
        auto *k = static_cast<QKeyEvent *>(e);
        if (isPlainKey(k) && (k->key() == Qt::Key_Delete || k->key() == Qt::Key_Backspace)) {
            e->accept();
            return true;
        }
    }
    return QWidget::event(e);
}

void SwatchView::leaveEvent(QEvent *e)
{
    m_hover = -1;
    update();
    QWidget::leaveEvent(e);
}

} // namespace wp
