#include "widgets/colour/PaletteView.h"

#include "app/Theme.h"
#include "widgets/colour/ColourWidgets.h"
#include "widgets/kit/InlineEdit.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolTip>

#include <algorithm>

namespace wp {

namespace {

    int margin() { return kit::px(8); }
    int headerHeight() { return kit::rowHeight(); }
    int gap() { return kit::px(3); }
    int wantedCell() { return kit::px(kit::touch() ? 32 : 24); }
    int blockGap() { return kit::px(6); }

    QString hexOf(const QColor &c)
    {
        return c.name(c.alpha() < 255 ? QColor::HexArgb : QColor::HexRgb).toUpper();
    }

    void paintChip(QPainter &p, const Swatch &s, const QRectF &r, qreal radius)
    {
        QPainterPath path;
        path.addRoundedRect(r, radius, radius);
        if (s.type != Swatch::Type::Solid || s.color.alpha() < 255) {
            p.save();
            p.setClipPath(path, Qt::IntersectClip);
            paintChecker(&p, r.toAlignedRect(), 5);
            p.restore();
            p.fillPath(path, s.brush(r));
        } else {
            p.fillPath(path, s.color);
        }
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Theme::colors().border, 1));
        p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
    }

    void paintLock(QPainter &p, const QRectF &r)
    {
        const qreal s = kit::px(10);
        const QRectF b(r.right() - s, r.bottom() - s, s, s);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 170));
        p.drawEllipse(b);
        p.setPen(QPen(Qt::white, 1.1));
        p.setBrush(Qt::NoBrush);
        p.drawArc(QRectF(b.center().x() - s * 0.18, b.top() + s * 0.14, s * 0.36, s * 0.4), 0, 180 * 16);
        p.setPen(Qt::NoPen);
        p.setBrush(Qt::white);
        p.drawRect(QRectF(b.center().x() - s * 0.25, b.center().y(), s * 0.5, s * 0.3));
    }

} // namespace

PaletteView::PaletteView(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    QSizePolicy sp(QSizePolicy::Expanding, QSizePolicy::Fixed);
    sp.setHeightForWidth(true);
    setSizePolicy(sp);
    connect(kit::KitNotifier::instance(), &kit::KitNotifier::metricsChanged, this, [this]() { relayout(); });
}

void PaletteView::setPalettes(const QVector<Palette> &palettes)
{
    m_palettes = palettes;
    QSet<ColorId> keep;
    const int sel = paletteIndex(m_selectionPalette);
    if (sel >= 0)
        for (ColorId id : std::as_const(m_selection))
            if (m_palettes[sel].indexOf(id) >= 0)
                keep.insert(id);
    m_selection = keep;
    m_hover = {};
    endDrag();
    relayout();
}

void PaletteView::setCurrentColour(ColorId id)
{
    if (m_current == id)
        return;
    m_current = id;
    update();
}

void PaletteView::setChosenPalette(Uid uid)
{
    if (m_chosen == uid)
        return;
    m_chosen = uid;
    update();
}

void PaletteView::setRows(bool rows)
{
    if (m_rows == rows)
        return;
    m_rows = rows;
    relayout();
}

void PaletteView::setFilter(const QString &text)
{
    if (m_filter == text)
        return;
    m_filter = text;
    relayout();
}

void PaletteView::setFolded(Uid palette, bool folded)
{
    if (folded == m_folded.contains(palette))
        return;
    if (folded)
        m_folded.insert(palette);
    else
        m_folded.remove(palette);
    relayout();
}

void PaletteView::setSelection(const QSet<ColorId> &ids)
{
    m_selection = ids;
    m_selectionPalette = m_chosen;
    m_marked = !ids.isEmpty();
    update();
    emit selectionChanged();
}

int PaletteView::paletteIndex(Uid uid) const
{
    for (int i = 0; i < m_palettes.size(); ++i)
        if (m_palettes[i].uid == uid)
            return i;
    return -1;
}

int PaletteView::layOut(int width, QVector<Block> *blocks, int *columns, int *cellWidth) const
{
    const int avail = std::max(1, width - 2 * margin());
    int cols = 1, cell = kit::rowHeight();
    if (!m_rows) {
        cols = std::max(1, (avail + gap()) / (wantedCell() + gap()));
        cell = std::max(1, (avail - gap() * (cols - 1)) / cols);
    }
    if (columns)
        *columns = cols;
    if (cellWidth)
        *cellWidth = cell;
    int y = kit::px(2);
    for (const Palette &p : m_palettes) {
        Block b;
        b.top = b.header = y;
        y += headerHeight();
        b.body = y;
        const bool searching = !m_filter.isEmpty();
        const bool open = searching || !m_folded.contains(p.uid);
        if (open) {
            b.shown.reserve(p.swatches.size());
            for (int i = 0; i < p.swatches.size(); ++i) {
                const Swatch &s = p.swatches[i];
                if (!searching || s.name.contains(m_filter, Qt::CaseInsensitive)
                    || hexOf(s.color).contains(m_filter, Qt::CaseInsensitive))
                    b.shown.push_back(i);
            }
            b.plus = !searching;
            const int n = int(b.shown.size()) + (b.plus ? 1 : 0);
            const int lines = (n + cols - 1) / cols;
            if (lines > 0)
                y += lines * cell + (m_rows ? 0 : (lines - 1) * gap()) + blockGap();
        }
        b.bottom = y;
        if (blocks)
            blocks->push_back(b);
    }
    return y + kit::px(4);
}

void PaletteView::relayout()
{
    m_blocks.clear();
    layOut(width(), &m_blocks, &m_columns, &m_cell);
    updateGeometry();
    update();
}

int PaletteView::heightForWidth(int width) const
{
    return layOut(width, nullptr, nullptr, nullptr);
}

QSize PaletteView::sizeHint() const
{
    return QSize(kit::px(230), heightForWidth(std::max(width(), kit::px(230))));
}

QSize PaletteView::minimumSizeHint() const
{
    return QSize(kit::px(120), kit::px(40));
}

QRect PaletteView::cellRect(const Block &b, int slot) const
{
    if (m_rows)
        return QRect(margin() / 2, b.body + slot * m_cell, width() - margin(), m_cell);
    const int col = slot % m_columns, line = slot / m_columns;
    return QRect(margin() + col * (m_cell + gap()), b.body + line * (m_cell + gap()), m_cell, m_cell);
}

QRect PaletteView::headerRect(Uid palette) const
{
    const int i = paletteIndex(palette);
    if (i < 0 || i >= m_blocks.size())
        return {};
    return QRect(margin() / 2, m_blocks[i].header, width() - margin(), headerHeight());
}

QRect PaletteView::swatchRect(Uid palette, ColorId id) const
{
    const int i = paletteIndex(palette);
    if (i < 0 || i >= m_blocks.size())
        return {};
    const int index = m_palettes[i].indexOf(id);
    const int slot = int(m_blocks[i].shown.indexOf(index));
    return slot < 0 ? QRect() : cellRect(m_blocks[i], slot);
}

QRect PaletteView::plusRect(Uid palette) const
{
    const int i = paletteIndex(palette);
    if (i < 0 || i >= m_blocks.size() || !m_blocks[i].plus)
        return {};
    return cellRect(m_blocks[i], int(m_blocks[i].shown.size()));
}

int PaletteView::visibleCount(Uid palette) const
{
    const int i = paletteIndex(palette);
    return i < 0 || i >= m_blocks.size() ? 0 : int(m_blocks[i].shown.size());
}

PaletteView::Hit PaletteView::hit(const QPoint &pos) const
{
    Hit h;
    for (int i = 0; i < m_blocks.size(); ++i) {
        const Block &b = m_blocks[i];
        if (pos.y() < b.top || pos.y() >= b.bottom)
            continue;
        h.palette = i;
        if (pos.y() < b.body) {
            const QRect r = headerRect(m_palettes[i].uid);
            if (pos.x() < r.left() + kit::px(20))
                h.part = Part::Fold;
            else if (pos.x() >= r.right() - kit::px(24))
                h.part = Part::Menu;
            else
                h.part = Part::Header;
            return h;
        }
        const int count = int(b.shown.size()) + (b.plus ? 1 : 0);
        const int step = m_rows ? m_cell : m_cell + gap();
        const int line = (pos.y() - b.body) / step;
        const int col = m_rows ? 0 : (pos.x() - margin()) / step;
        const int slot = line * m_columns + col;
        if (col >= 0 && col < m_columns && slot >= 0 && slot < count && cellRect(b, slot).contains(pos)) {
            h.slot = slot;
            h.part = slot < b.shown.size() ? Part::Swatch : Part::Plus;
        }
        return h;
    }
    return h;
}

PaletteView::Drop PaletteView::dropAt(const QPoint &pos) const
{
    Drop d;
    for (int i = 0; i < m_blocks.size(); ++i) {
        const Block &b = m_blocks[i];
        if (pos.y() >= b.bottom && i < m_blocks.size() - 1)
            continue;
        d.palette = i;
        if (pos.y() < b.body || b.shown.isEmpty()) {
            d.index = int(m_palettes[i].swatches.size()); // On the header: at the end
            return d;
        }
        const int step = m_rows ? m_cell : m_cell + gap();
        const int count = int(b.shown.size());
        const int line = std::max(0, (pos.y() - b.body) / step);
        int slot;
        if (m_rows) {
            slot = line + ((pos.y() - b.body) % step > m_cell / 2 ? 1 : 0);
        } else {
            const int col = std::clamp((pos.x() - margin() + m_cell / 2 + gap()) / step, 0, m_columns);
            slot = line * m_columns + col;
        }
        slot = std::clamp(slot, 0, count);
        d.index = slot < count ? b.shown[slot] : int(m_palettes[i].swatches.size());
        return d;
    }
    return d;
}

void PaletteView::paintHeader(QPainter &p, int i, const QRect &r) const
{
    const Palette &pal = m_palettes[i];
    const ThemeColors &t = Theme::colors();
    const bool chosen = pal.uid == m_chosen;
    const bool hover = m_hover.palette == i && m_hover.part != Part::Swatch && m_hover.part != Part::Plus
        && m_hover.part != Part::None;
    if (chosen || hover)
        kit::drawRow(p, r, chosen, hover);
    const QColor fg = kit::rowText(chosen);
    // Fold arrow
    const bool open = !m_filter.isEmpty() || !m_folded.contains(pal.uid);
    const QPointF c(r.left() + kit::px(11), r.center().y() + 0.5);
    const qreal a = kit::px(4);
    p.setPen(QPen(fg, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    QPolygonF arrow;
    if (open)
        arrow << c + QPointF(-a, -a / 2) << c + QPointF(0, a / 2) << c + QPointF(a, -a / 2);
    else
        arrow << c + QPointF(-a / 2, -a) << c + QPointF(a / 2, 0) << c + QPointF(-a / 2, a);
    p.drawPolyline(arrow);
    // Menu dots
    p.setPen(Qt::NoPen);
    p.setBrush(fg);
    const qreal mx = r.right() - kit::px(12);
    for (int k = -1; k <= 1; ++k)
        p.drawEllipse(QPointF(mx + k * kit::px(5), r.center().y() + 0.5), kit::px(1.4), kit::px(1.4));
    // Count
    const QFontMetrics fm(font());
    const QString count = QString::number(pal.swatches.size());
    const int countWidth = fm.horizontalAdvance(count);
    const QRect countRect(r.right() - kit::px(26) - countWidth, r.top(), countWidth, r.height());
    p.setPen(chosen ? fg : t.textDim);
    p.drawText(countRect, Qt::AlignVCenter | Qt::AlignRight, count);
    // Name
    const QRect name(r.left() + kit::px(22), r.top(), countRect.left() - r.left() - kit::px(28), r.height());
    QFont bold = font();
    bold.setBold(true);
    p.save();
    p.setFont(bold);
    p.setPen(fg);
    p.drawText(name, Qt::AlignVCenter | Qt::AlignLeft,
        QFontMetrics(bold).elidedText(pal.name, Qt::ElideRight, name.width()));
    p.restore();
}

void PaletteView::paintColour(QPainter &p, int i, int slot, const QRect &r) const
{
    const Palette &pal = m_palettes[i];
    const Swatch &s = pal.swatches[m_blocks[i].shown[slot]];
    const ThemeColors &t = Theme::colors();
    const bool current = s.id == m_current && (pal.uid == m_chosen || m_chosen == 0);
    const bool marked = m_selectionPalette == pal.uid && m_selection.contains(s.id);
    const bool hover = m_hover.palette == i && m_hover.slot == slot && m_hover.part == Part::Swatch;

    QRectF chip = QRectF(r);
    if (m_rows) {
        if (current || marked || hover)
            kit::drawRow(p, r, current || marked, hover);
        chip = QRectF(r.left() + kit::px(5), r.top() + kit::px(3), r.height() - kit::px(6),
            r.height() - kit::px(6));
    }
    const qreal radius = kit::px(5);
    paintChip(p, s, chip, radius);
    p.setBrush(Qt::NoBrush);
    if (!m_rows) {
        if (current) {
            // A ring in the accent colour with a gap, visible on every colour.
            p.setPen(QPen(t.panel, 2));
            p.drawRoundedRect(chip.adjusted(2.5, 2.5, -2.5, -2.5), radius - 2, radius - 2);
            p.setPen(QPen(t.accent, 2));
            p.drawRoundedRect(chip.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
        } else if (marked) {
            p.setPen(QPen(t.accent, 1.5, Qt::DashLine));
            p.drawRoundedRect(chip.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
        } else if (hover) {
            p.setPen(QPen(t.text, 1.5));
            p.drawRoundedRect(chip.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
        }
    }
    if (s.isProtected)
        paintLock(p, chip);
    if (m_rows) {
        const QColor fg = kit::rowText(current || marked);
        const QFontMetrics fm(font());
        const QString code = hexOf(s.color);
        const int codeWidth = fm.horizontalAdvance(code);
        const int left = int(chip.right()) + kit::px(8);
        const bool room = r.right() - left > codeWidth + kit::px(60);
        const QRect text(left, r.top(), r.right() - left - kit::px(6) - (room ? codeWidth + kit::px(6) : 0),
            r.height());
        p.setPen(fg);
        p.drawText(text, Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(s.name, Qt::ElideRight, text.width()));
        if (room) {
            p.setPen(current || marked ? fg : t.textDim);
            p.drawText(r.adjusted(0, 0, -kit::px(6), 0), Qt::AlignVCenter | Qt::AlignRight, code);
        }
    }
}

void PaletteView::paintEvent(QPaintEvent *event)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const ThemeColors &t = Theme::colors();
    const QRect clip = event->rect();
    if (m_palettes.isEmpty()) {
        p.setPen(t.textDim);
        p.drawText(rect().adjusted(margin(), 0, -margin(), 0), Qt::AlignCenter | Qt::TextWordWrap,
            tr("No palettes. Press New Palette above."));
        return;
    }
    const int step = m_rows ? m_cell : m_cell + gap();
    for (int i = 0; i < m_blocks.size(); ++i) {
        const Block &b = m_blocks[i];
        if (b.bottom < clip.top() || b.top > clip.bottom())
            continue;
        const QRect head = headerRect(m_palettes[i].uid);
        if (head.intersects(clip))
            paintHeader(p, i, head);
        const int count = int(b.shown.size()) + (b.plus ? 1 : 0);
        // Only the lines that are on screen, however long the palette is.
        const int first = std::max(0, (clip.top() - b.body) / step) * m_columns;
        const int last = std::min(count, ((clip.bottom() - b.body) / step + 1) * m_columns);
        for (int slot = first; slot < last; ++slot) {
            const QRect r = cellRect(b, slot);
            if (slot < b.shown.size()) {
                paintColour(p, i, slot, r);
                continue;
            }
            const bool hover = m_hover.palette == i && m_hover.part == Part::Plus;
            QRectF box(r);
            if (m_rows) {
                if (hover)
                    kit::drawRow(p, r, false, true);
                box = QRectF(r.left() + kit::px(5), r.top() + kit::px(3), r.height() - kit::px(6),
                    r.height() - kit::px(6));
            }
            p.setBrush(hover && !m_rows ? kit::hover() : QColor(Qt::transparent));
            p.setPen(QPen(hover ? t.text : t.textDim, 1, Qt::DashLine));
            p.drawRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), kit::px(5), kit::px(5));
            p.setPen(QPen(hover ? t.text : t.textDim, 1.6, Qt::SolidLine, Qt::RoundCap));
            const QPointF c = box.center();
            const qreal a = kit::px(4);
            p.drawLine(c + QPointF(-a, 0), c + QPointF(a, 0));
            p.drawLine(c + QPointF(0, -a), c + QPointF(0, a));
            if (m_rows) {
                p.setPen(hover ? t.text : t.textDim);
                p.drawText(r.adjusted(int(box.right()) - r.left() + kit::px(8), 0, 0, 0),
                    Qt::AlignVCenter | Qt::AlignLeft, tr("Add the current colour"));
            }
        }
    }

    if (!m_dragging)
        return;
    p.setPen(QPen(t.accent, 2.5, Qt::SolidLine, Qt::RoundCap));
    if (m_press.part == Part::Header && m_dropPalette >= 0) {
        const int y = m_dropPalette < m_blocks.size() ? m_blocks[m_dropPalette].top
                                                      : m_blocks.last().bottom;
        p.drawLine(margin(), y, width() - margin(), y);
    } else if (m_drop.palette >= 0) {
        const Block &b = m_blocks[m_drop.palette];
        int slot = 0;
        while (slot < b.shown.size() && b.shown[slot] < m_drop.index)
            ++slot;
        if (b.shown.isEmpty()) {
            const QRect head = headerRect(m_palettes[m_drop.palette].uid);
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(head, kit::px(6), kit::px(6));
        } else if (m_rows) {
            const int y = b.body + slot * m_cell;
            p.drawLine(margin(), y, width() - margin(), y);
        } else {
            const bool after = slot == b.shown.size();
            const QRect r = cellRect(b, after ? slot - 1 : slot);
            const int x = after ? r.right() + 2 : r.left() - 2;
            p.drawLine(x, r.top() + 2, x, r.bottom() - 1);
        }
    }
}

void PaletteView::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (event->size().width() != event->oldSize().width())
        relayout();
}

void PaletteView::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange)
        relayout();
}

void PaletteView::setHover(const Hit &h)
{
    if (h.part == m_hover.part && h.palette == m_hover.palette && h.slot == m_hover.slot)
        return;
    m_hover = h;
    setCursor(h.part == Part::None ? Qt::ArrowCursor : Qt::PointingHandCursor);
    update();
}

void PaletteView::select(int palette, int slot, Qt::KeyboardModifiers mods)
{
    const Palette &pal = m_palettes[palette];
    const Block &b = m_blocks[palette];
    const ColorId id = pal.swatches[b.shown[slot]].id;
    if (m_selectionPalette != pal.uid)
        m_selection.clear();
    m_selectionPalette = pal.uid;
    m_marked = mods & (Qt::ControlModifier | Qt::ShiftModifier);
    if (mods & Qt::ShiftModifier) {
        const int to = b.shown[slot];
        int from = pal.indexOf(m_anchor);
        if (from < 0)
            from = to;
        m_selection.clear();
        for (int i = std::min(from, to); i <= std::max(from, to); ++i)
            m_selection.insert(pal.swatches[i].id);
    } else if (mods & Qt::ControlModifier) {
        if (!m_selection.remove(id))
            m_selection.insert(id);
        m_anchor = id;
    } else {
        m_selection = { id };
        m_anchor = id;
    }
    update();
    emit selectionChanged();
}

void PaletteView::mousePressEvent(QMouseEvent *event)
{
    setFocus();
    if (event->button() != Qt::LeftButton)
        return;
    const QPoint pos = event->position().toPoint();
    m_press = hit(pos);
    m_pressPos = pos;
    m_dragging = false;
    if (m_press.palette < 0 || m_press.part == Part::None)
        return;
    const Uid uid = m_palettes[m_press.palette].uid;
    if (m_press.part == Part::Fold) {
        setFolded(uid, !isFolded(uid));
        m_press = {};
    } else if (m_press.part == Part::Menu) {
        const QRect r = headerRect(uid);
        m_press = {};
        emit paletteMenuRequested(uid, mapToGlobal(QPoint(r.right() - kit::px(160), r.bottom())));
    } else if (m_press.part == Part::Header) {
        emit paletteChosen(uid);
    }
}

void PaletteView::mouseMoveEvent(QMouseEvent *event)
{
    const QPoint pos = event->position().toPoint();
    if (!(event->buttons() & Qt::LeftButton)) {
        setHover(hit(pos));
        return;
    }
    if (!m_dragging) {
        const bool draggable = m_press.part == Part::Swatch || (m_press.part == Part::Header && m_palettes.size() > 1);
        if (!draggable || !m_filter.isEmpty()
            || (pos - m_pressPos).manhattanLength() < QApplication::startDragDistance())
            return;
        m_dragging = true;
        setCursor(Qt::ClosedHandCursor);
    }
    if (m_press.part == Part::Header) {
        m_dropPalette = int(m_blocks.size());
        for (int i = 0; i < m_blocks.size(); ++i)
            if (pos.y() < (m_blocks[i].top + m_blocks[i].bottom) / 2) {
                m_dropPalette = i;
                break;
            }
    } else {
        m_drop = dropAt(pos);
    }
    // Scroll along when the pointer comes to the top or bottom edge.
    m_scrollStep = 0;
    const QRect shown = visibleRegion().boundingRect();
    if (pos.y() < shown.top() + kit::px(24))
        m_scrollStep = -kit::px(12);
    else if (pos.y() > shown.bottom() - kit::px(24))
        m_scrollStep = kit::px(12);
    if (m_scrollStep && !m_scroll.isActive())
        m_scroll.start(30, this);
    else if (!m_scrollStep)
        m_scroll.stop();
    update();
}

void PaletteView::timerEvent(QTimerEvent *event)
{
    if (event->timerId() != m_scroll.timerId()) {
        QWidget::timerEvent(event);
        return;
    }
    for (QWidget *w = parentWidget(); w; w = w->parentWidget())
        if (auto *area = qobject_cast<QScrollArea *>(w)) {
            area->verticalScrollBar()->setValue(area->verticalScrollBar()->value() + m_scrollStep);
            break;
        }
}

void PaletteView::endDrag()
{
    m_scroll.stop();
    m_dragging = false;
    m_drop = {};
    m_dropPalette = -1;
    m_press = {};
    unsetCursor();
    update();
}

void PaletteView::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    const Hit press = m_press;
    const bool dragged = m_dragging;
    const Drop drop = m_drop;
    const int dropPalette = m_dropPalette;
    endDrag();
    if (press.palette < 0 || press.palette >= m_palettes.size())
        return;
    const Uid uid = m_palettes[press.palette].uid;
    if (dragged) {
        if (press.part == Part::Header) {
            if (dropPalette >= 0 && dropPalette != press.palette && dropPalette != press.palette + 1)
                emit paletteMoved(uid, dropPalette > press.palette ? dropPalette - 1 : dropPalette);
        } else if (press.part == Part::Swatch && drop.palette >= 0) {
            const Palette &pal = m_palettes[press.palette];
            const ColorId id = pal.swatches[m_blocks[press.palette].shown[press.slot]].id;
            QVector<ColorId> ids;
            if (m_selectionPalette == uid && m_selection.contains(id)) {
                for (const Swatch &s : pal.swatches)
                    if (m_selection.contains(s.id))
                        ids.push_back(s.id);
            } else {
                ids = { id };
            }
            emit coloursMoved(uid, ids, m_palettes[drop.palette].uid, drop.index);
        }
        return;
    }
    const Hit now = hit(event->position().toPoint());
    if (now.palette != press.palette || now.part != press.part || now.slot != press.slot)
        return;
    if (press.part == Part::Plus) {
        emit addRequested(uid);
    } else if (press.part == Part::Swatch) {
        const ColorId id = m_palettes[press.palette].swatches[m_blocks[press.palette].shown[press.slot]].id;
        select(press.palette, press.slot, event->modifiers());
        emit paletteChosen(uid);
        if (!(event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)))
            emit colourClicked(uid, id);
    }
}

void PaletteView::editName(int palette)
{
    const Uid uid = m_palettes[palette].uid;
    const QRect r = headerRect(uid).adjusted(kit::px(20), 1, -kit::px(26), -1);
    kit::InlineEdit *edit = kit::InlineEdit::open(this, r, m_palettes[palette].name,
        [this, uid](const QString &name) { emit paletteRenamed(uid, name); });
    edit->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
}

void PaletteView::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    const Hit h = hit(event->position().toPoint());
    if (h.palette < 0)
        return;
    if (h.part == Part::Header) {
        m_press = {};
        editName(h.palette);
    } else if (h.part == Part::Swatch) {
        m_press = {};
        const Uid uid = m_palettes[h.palette].uid;
        emit colourActivated(uid, m_palettes[h.palette].swatches[m_blocks[h.palette].shown[h.slot]].id);
    } else {
        mousePressEvent(event); // A second quick press on "+" or the arrow counts
    }
}

void PaletteView::contextMenuEvent(QContextMenuEvent *event)
{
    const Hit h = hit(event->pos());
    if (h.palette >= 0 && h.part == Part::Swatch) {
        const Uid uid = m_palettes[h.palette].uid;
        const ColorId id = m_palettes[h.palette].swatches[m_blocks[h.palette].shown[h.slot]].id;
        if (m_selectionPalette != uid || !m_selection.contains(id))
            select(h.palette, h.slot, Qt::NoModifier);
        emit paletteChosen(uid);
        emit colourMenuRequested(uid, id, event->globalPos());
        return;
    }
    emit paletteMenuRequested(h.palette >= 0 ? m_palettes[h.palette].uid : 0, event->globalPos());
}

void PaletteView::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape && m_dragging) {
        endDrag();
        return;
    }
    if ((event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) && !m_selection.isEmpty()) {
        emit removeRequested(m_selectionPalette, QVector<ColorId>(m_selection.begin(), m_selection.end()));
        return;
    }
    QWidget::keyPressEvent(event);
}

void PaletteView::leaveEvent(QEvent *)
{
    setHover({});
}

bool PaletteView::event(QEvent *event)
{
    // The window's Delete command acts on the canvas only, but would still take
    // the key. Only colours marked on purpose: a colour that was merely chosen
    // to paint with must not go when Delete was meant for the drawing.
    if (event->type() == QEvent::ShortcutOverride && m_marked && !m_selection.isEmpty()) {
        const int key = static_cast<QKeyEvent *>(event)->key();
        if (key == Qt::Key_Delete || key == Qt::Key_Backspace) {
            event->accept();
            return true;
        }
    }
    if (event->type() == QEvent::ToolTip) {
        auto *help = static_cast<QHelpEvent *>(event);
        const Hit h = hit(help->pos());
        QString tip;
        if (h.part == Part::Swatch) {
            const Swatch &s = m_palettes[h.palette].swatches[m_blocks[h.palette].shown[h.slot]];
            tip = QStringLiteral("%1  %2").arg(s.name, hexOf(s.color));
            if (s.isProtected)
                tip += QLatin1Char('\n') + tr("Protected");
        } else if (h.part == Part::Plus) {
            tip = tr("Add the current colour");
        } else if (h.part == Part::Header) {
            tip = tr("Double click to rename, drag to reorder.\nThe top palette wins when two share a colour.");
        } else if (h.part == Part::Menu) {
            tip = tr("Palette menu");
        }
        if (tip.isEmpty())
            QToolTip::hideText();
        else
            QToolTip::showText(help->globalPos(), tip, this);
        return true;
    }
    return QWidget::event(event);
}

} // namespace wp
