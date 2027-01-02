#include "widgets/kit/Panel.h"

#include "app/Theme.h"

#include <QLinearGradient>
#include <QAbstractItemView>
#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace wp::kit {

// ---- PanelBar ----------------------------------------------------------------------

PanelBar::PanelBar(QWidget *parent)
    : QWidget(parent)
    , m_layout(new QHBoxLayout(this))
{
    m_layout->setContentsMargins(px(4), px(2), px(4), px(2));
    m_layout->setSpacing(px(1));
    m_layout->addStretch(1);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QSize PanelBar::sizeHint() const
{
    return QSize(m_layout->sizeHint().width(), px(touch() ? 34 : 30));
}

IconButton *PanelBar::make(
    const QString &iconName, const QString &tip, const std::function<void()> &run)
{
    auto *b = new IconButton(iconName, tip, this);
    b->setExtent(26);
    if (run)
        connect(b, &QToolButton::clicked, this, [run]() { run(); });
    return b;
}

IconButton *PanelBar::add(const QString &iconName, const QString &tip, const std::function<void()> &run)
{
    IconButton *b = make(iconName, tip, run);
    m_layout->insertWidget(m_leftCount++, b);
    return b;
}

IconButton *PanelBar::addRight(
    const QString &iconName, const QString &tip, const std::function<void()> &run)
{
    IconButton *b = make(iconName, tip, run);
    m_layout->addWidget(b);
    return b;
}

IconButton *PanelBar::addToggle(
    const QString &iconName, const QString &tip, bool on, const std::function<void(bool)> &run)
{
    IconButton *b = make(iconName, tip, {});
    b->setCheckable(true);
    b->setChecked(on);
    if (run)
        connect(b, &QToolButton::clicked, this, [run](bool now) { run(now); });
    m_layout->insertWidget(m_leftCount++, b);
    return b;
}

void PanelBar::addWidget(QWidget *widget)
{
    m_layout->insertWidget(m_leftCount++, widget);
}

void PanelBar::addGap()
{
    m_layout->insertSpacing(m_leftCount++, px(8));
}

void PanelBar::addSearch(
    const QString &placeholder, const std::function<void(const QString &)> &changed)
{
    m_searchButton = addRight(QStringLiteral("actions/search"), tr("Search"),
        [this]() { setSearchOpen(true); });
    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(placeholder);
    m_search->setClearButtonEnabled(true);
    m_search->installEventFilter(this);
    m_search->hide();
    connect(m_search, &QLineEdit::textChanged, this, [changed](const QString &t) {
        if (changed)
            changed(t.trimmed());
    });
}

QString PanelBar::searchText() const
{
    return m_search ? m_search->text().trimmed() : QString();
}

bool PanelBar::isSearchOpen() const
{
    return m_search && !m_search->isHidden();
}

void PanelBar::setSearchOpen(bool open)
{
    if (!m_search || open == isSearchOpen())
        return;
    m_search->setVisible(open);
    if (open) {
        placeSearch();
        m_search->raise();
        m_search->setFocus();
    } else {
        m_search->clear();
    }
}

void PanelBar::placeSearch()
{
    if (m_search)
        m_search->setGeometry(rect().adjusted(px(4), px(2), -px(4), -px(2)));
}

void PanelBar::resizeEvent(QResizeEvent *)
{
    placeSearch();
}

bool PanelBar::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_search) {
        if (event->type() == QEvent::KeyPress
            && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
            setSearchOpen(false);
            return true;
        }
        // Left empty: the buttons are wanted back.
        if (event->type() == QEvent::FocusOut && m_search->text().trimmed().isEmpty()
            && static_cast<QFocusEvent *>(event)->reason() != Qt::PopupFocusReason)
            setSearchOpen(false);
    }
    return QWidget::eventFilter(watched, event);
}

// ---- Chips -------------------------------------------------------------------------

Chips::Chips(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    QSizePolicy policy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
    connect(KitNotifier::instance(), &KitNotifier::metricsChanged, this, &QWidget::updateGeometry);
}

namespace {
    constexpr int kFoldButton = -2;
}

void Chips::setItems(const QVector<Item> &items)
{
    m_items = items;
    m_widths.clear();
    m_hover = -1;
    updateGeometry();
    showCurrent();
    update();
}

void Chips::setCurrent(const QString &id)
{
    if (id == m_current)
        return;
    m_current = id;
    showCurrent();
    update();
}

void Chips::setFoldable(bool on, bool unfolded)
{
    m_foldable = on;
    m_unfolded = unfolded;
    updateGeometry();
    showCurrent();
    update();
}

QVector<QRectF> Chips::cells(int width, int *height) const
{
    const double h = px(touch() ? 28 : 22), gap = px(4);
    const bool oneLine = m_foldable && !m_unfolded && overflows(width);
    const double left = px(6);
    const double right = std::max(left + 1.0, double(width - px(6)) - (oneLine || overflows(width) ? h + gap : 0));
    double x = left - (oneLine ? m_scroll : 0), y = px(2);
    const QVector<double> &widths = textWidths();
    QVector<QRectF> out;
    for (int i = 0; i < m_items.size(); ++i) {
        const Item &item = m_items[i];
        double w = widths[i] + 1 + 2 * px(8);
        if (!item.iconName.isEmpty())
            w += item.text.isEmpty() ? px(10) : px(18);
        w = std::min(w, right - left);
        if (!oneLine && x > left && x + w > right) {
            x = left;
            y += h + gap;
        }
        out << QRectF(x, y, w, h);
        x += w + gap;
    }
    if (height)
        *height = m_items.isEmpty() ? 0 : int(std::ceil(y + h + px(2)));
    return out;
}

// Measuring text means shaping it, and a layout asks again and again: once for
// each font. Rounded up: a width that is a fraction short cuts the text off.
const QVector<double> &Chips::textWidths() const
{
    if (m_widths.size() != m_items.size()) {
        const QFontMetricsF fm(font());
        m_widths.clear();
        for (const Item &item : m_items)
            m_widths << std::ceil(fm.horizontalAdvance(item.text));
    }
    return m_widths;
}

bool Chips::overflows(int width) const
{
    if (!m_foldable)
        return false;
    const QVector<double> &widths = textWidths();
    double all = 2 * px(6) - px(4);
    for (int i = 0; i < m_items.size(); ++i)
        all += widths[i] + 1 + 2 * px(8) + px(4)
            + (m_items[i].iconName.isEmpty() ? 0 : m_items[i].text.isEmpty() ? px(10) : px(18));
    return all > width;
}

QRectF Chips::foldButton(int width) const
{
    if (!overflows(width))
        return {};
    const double h = px(touch() ? 28 : 22);
    return QRectF(width - px(6) - h, px(2), h, h);
}

void Chips::scrollTo(double x)
{
    const double before = m_scroll;
    m_scroll = 0;
    if (m_foldable && !m_unfolded && overflows(width()) && !m_items.isEmpty()) {
        const double end = cells(width()).last().right(), room = foldButton(width()).left() - px(4);
        m_scroll = std::clamp(x, 0.0, std::max(0.0, end - room));
    }
    if (m_scroll != before)
        update();
}

// The chosen one is seen, with a piece of its neighbours.
void Chips::showCurrent()
{
    scrollTo(m_scroll);
    if (!m_foldable || m_unfolded || !overflows(width()))
        return;
    const auto r = cells(width());
    const double left = px(6), right = foldButton(width()).left() - px(4), more = px(24);
    for (int i = 0; i < r.size(); ++i) {
        if (m_items[i].id != m_current)
            continue;
        if (r[i].left() < left)
            scrollTo(m_scroll - (left - r[i].left()) - more);
        else if (r[i].right() > right)
            scrollTo(m_scroll + (r[i].right() - right) + more);
        return;
    }
}

int Chips::heightForWidth(int width) const
{
    int h = 0;
    cells(width, &h);
    return h;
}

QSize Chips::sizeHint() const
{
    const int w = std::max(width(), px(200));
    return QSize(w, heightForWidth(w));
}

QSize Chips::minimumSizeHint() const
{
    return QSize(px(80), heightForWidth(std::max(width(), px(80))));
}

int Chips::at(const QPointF &pos) const
{
    const QRectF button = foldButton(width());
    if (!button.isNull() && button.contains(pos))
        return kFoldButton;
    const auto r = cells(width());
    const bool cut = !button.isNull() && !m_unfolded;
    if (cut && pos.x() > button.left() - px(4))
        return -1;
    for (int i = 0; i < r.size(); ++i)
        if (r[i].contains(pos))
            return i;
    return -1;
}

void Chips::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const ThemeColors &c = Theme::colors();
    const auto r = cells(width());
    const QRectF button = foldButton(width());
    if (!button.isNull()) {
        if (m_hover == kFoldButton) {
            p.setPen(Qt::NoPen);
            p.setBrush(hover());
            p.drawRoundedRect(button, button.height() / 2, button.height() / 2);
        }
        const double s = px(14);
        wp::icon(m_unfolded ? QStringLiteral("actions/chevron-up") : QStringLiteral("actions/chevron-down"))
            .paint(&p, QRectF(button.center() - QPointF(s / 2, s / 2), QSizeF(s, s)).toAlignedRect());
        if (!m_unfolded)
            p.setClipRect(QRectF(0, 0, button.left() - px(2), height()));
    }
    for (int i = 0; i < r.size(); ++i) {
        const bool on = m_items[i].id == m_current;
        p.setPen(Qt::NoPen);
        p.setBrush(on ? selected() : i == m_hover ? hover() : track());
        p.drawRoundedRect(r[i], r[i].height() / 2, r[i].height() / 2);
        QRectF inside = r[i].adjusted(px(8), 0, -px(8), 0);
        if (!m_items[i].iconName.isEmpty()) {
            const double s = px(14);
            const QRectF where(m_items[i].text.isEmpty() ? r[i].center().x() - s / 2 : inside.left(),
                r[i].center().y() - s / 2, s, s);
            wp::icon(m_items[i].iconName).paint(&p, where.toAlignedRect());
            inside.setLeft(inside.left() + px(18));
        }
        drawLabel(p, inside, m_items[i].text, on ? c.text : c.textDim, Qt::AlignCenter);
    }
    // Where the line goes on, it fades out: a chip cut in half reads as a fault.
    if (!button.isNull() && !m_unfolded && !r.isEmpty()) {
        p.setClipping(false);
        const double fade = px(26), end = button.left() - px(2);
        auto veil = [&](double solid, double clear) {
            QLinearGradient g(solid, 0, clear, 0);
            QColor none = card();
            g.setColorAt(0, none);
            g.setColorAt(0.25, none);
            none.setAlpha(0);
            g.setColorAt(1, none);
            p.fillRect(QRectF(std::min(solid, clear), 0, std::abs(clear - solid), height()), g);
        };
        if (m_scroll > 0.5)
            veil(0, fade);
        if (r.last().right() > end + 0.5)
            veil(end, end - fade);
    }
}

void Chips::pick(int index)
{
    if (index == kFoldButton) {
        m_unfolded = !m_unfolded;
        updateGeometry();
        showCurrent();
        update();
        emit unfolded(m_unfolded);
    } else if (index >= 0) {
        const QString id = m_items[index].id;
        setCurrent(id);
        emit picked(id);
    }
}

void Chips::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    m_pressed = event->position();
    m_dragged = false;
    m_dragScroll = m_scroll;
    // A folded line can also be dragged, so that one waits for the release.
    if (isUnfolded() || !overflows(width()))
        pick(at(event->position()));
}

void Chips::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && !isUnfolded() && overflows(width()) && !m_dragged
        && !m_pressed.isNull() && at(m_pressed) == at(event->position()))
        pick(at(event->position()));
    m_pressed = {};
    m_dragged = false;
}

void Chips::mouseMoveEvent(QMouseEvent *event)
{
    if ((event->buttons() & Qt::LeftButton) && !m_pressed.isNull() && !isUnfolded()) {
        const double by = event->position().x() - m_pressed.x();
        m_dragged = m_dragged || std::abs(by) > px(6);
        if (m_dragged)
            scrollTo(m_dragScroll - by);
        return;
    }
    const int i = at(event->position());
    if (i == m_hover)
        return;
    m_hover = i;
    setToolTip(i == kFoldButton ? (m_unfolded ? tr("Show one line") : tr("Show all"))
            : i >= 0 && m_items[i].text.isEmpty() ? m_items[i].id
                                                  : QString());
    update();
}

void Chips::wheelEvent(QWheelEvent *event)
{
    if (isUnfolded() || !overflows(width())) {
        event->ignore();
        return;
    }
    const QPoint by = event->pixelDelta().isNull() ? event->angleDelta() / 2 : event->pixelDelta();
    scrollTo(m_scroll - (by.x() ? by.x() : by.y()));
    event->accept();
}

void Chips::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    showCurrent();
}

void Chips::leaveEvent(QEvent *)
{
    m_hover = -1;
    update();
}

void Chips::contextMenuEvent(QContextMenuEvent *event)
{
    const int i = at(event->pos());
    m_pressed = {}; // A long press of the pen is no choice
    emit menuRequested(i >= 0 ? m_items[i].id : QString(), event->globalPos());
}

void Chips::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) {
        m_widths.clear();
        updateGeometry();
    }
    QWidget::changeEvent(event);
}

// ---- Rows --------------------------------------------------------------------------

void makeFlat(QAbstractItemView *view)
{
    view->setProperty("flat", true); // See the style sheet in app/Theme.cpp
    view->setFrameShape(QFrame::NoFrame);
    view->viewport()->setAutoFillBackground(false);
    view->setMouseTracking(true);
}

void drawRow(QPainter &p, const QRectF &rect, bool isSelected, bool hovered)
{
    if (!isSelected && !hovered)
        return;
    p.setPen(Qt::NoPen);
    p.setBrush(isSelected ? selected() : hover());
    p.drawRoundedRect(rect, px(6), px(6));
}

QColor rowText(bool isSelected)
{
    const ThemeColors &c = Theme::colors();
    if (!isSelected)
        return c.text;
    return c.dark ? QColor(Qt::white) : c.text;
}

QSize RowDelegate::sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const
{
    return QSize(px(100), rowHeight());
}

void RowDelegate::paint(
    QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    const bool on = option.state & QStyle::State_Selected;
    const QRectF r = QRectF(option.rect).adjusted(px(3), 0.5, -px(3), -0.5);
    drawRow(*p, r, on, option.state & QStyle::State_MouseOver);
    QRectF inside = r.adjusted(px(8), 0, -px(8), 0);
    const bool enabled = index.flags() & Qt::ItemIsEnabled;
    const ThemeColors &c = Theme::colors();
    const QVariant deco = index.data(Qt::DecorationRole);
    const double s = iconSize();
    const QRect where = QRectF(inside.left(), r.center().y() - s / 2, s, s).toAlignedRect();
    if (deco.canConvert<QIcon>() && !deco.value<QIcon>().isNull()) {
        deco.value<QIcon>().paint(p, where, Qt::AlignCenter, enabled ? QIcon::Normal : QIcon::Disabled);
        inside.setLeft(inside.left() + s + px(8));
    } else if (deco.typeId() == QMetaType::QColor) {
        p->setPen(QPen(c.border, 1));
        p->setBrush(deco.value<QColor>());
        p->drawRoundedRect(where, px(4), px(4));
        inside.setLeft(inside.left() + s + px(8));
    }
    if (const QString note = index.data(NoteRole).toString(); !note.isEmpty()) {
        const double w = std::min<double>(p->fontMetrics().horizontalAdvance(note), inside.width() / 2);
        drawLabel(*p, QRectF(inside.right() - w, inside.top(), w, inside.height()), note, c.textDim,
            Qt::AlignRight | Qt::AlignVCenter);
        inside.setRight(inside.right() - w - px(8));
    }
    drawLabel(*p, inside, index.data(Qt::DisplayRole).toString(), enabled ? rowText(on) : c.textDim);
    p->restore();
}

} // namespace wp::kit
