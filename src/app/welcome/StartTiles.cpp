#include "app/welcome/StartTiles.h"

#include "app/Theme.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"

#include <QEvent>
#include <QPainter>

#include <algorithm>

namespace wp {

namespace {
    constexpr double kSmall = 0.9;

    QFont smaller(QFont f)
    {
        f.setPointSizeF(f.pointSizeF() * kSmall);
        return f;
    }
} // namespace

StartTile::StartTile(const QString &iconName, const QString &name, const QString &detail, QWidget *parent)
    : QAbstractButton(parent)
    , m_iconName(iconName)
    , m_detail(detail)
{
    setText(name);
    setCheckable(true);
    setAutoExclusive(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
    setAccessibleName(name);
    setAccessibleDescription(detail);
}

void StartTile::setDetail(const QString &detail)
{
    m_detail = detail;
    setAccessibleDescription(detail);
    update();
}

QSize StartTile::sizeHint() const
{
    const QFontMetrics name(font()), detail(smaller(font()));
    const int picture = m_iconName.isEmpty() ? 0 : kit::px(52);
    const int height = kit::px(14) + picture + name.height() + (m_detail.isEmpty() ? 0 : detail.height())
        + kit::px(12);
    const int width = std::max({ name.horizontalAdvance(text()), detail.horizontalAdvance(m_detail),
                          kit::px(96) })
        + kit::px(16);
    return QSize(width, std::max(height, kit::px(52)));
}

QSize StartTile::minimumSizeHint() const
{
    return QSize(kit::px(96), sizeHint().height());
}

void StartTile::enterEvent(QEnterEvent *)
{
    update();
}

void StartTile::leaveEvent(QEvent *)
{
    update();
}

void StartTile::paintEvent(QPaintEvent *)
{
    const ThemeColors &c = Theme::colors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
    const bool chosen = isChecked();
    p.setPen(QPen(chosen ? c.accent : c.border, chosen ? 2 : 1));
    p.setBrush(chosen ? kit::selected() : underMouse() ? kit::hover() : kit::card());
    p.drawRoundedRect(r, kit::px(10), kit::px(10));
    if (hasFocus()) {
        p.setPen(QPen(c.accent, 1, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(4, 4, -4, -4), kit::px(7), kit::px(7));
    }
    const QColor ink = kit::rowText(chosen);
    const QFontMetrics nameMetrics(font()), detailMetrics(smaller(font()));
    const int picture = m_iconName.isEmpty() ? 0 : kit::px(52);
    const int block = picture + nameMetrics.height() + (m_detail.isEmpty() ? 0 : detailMetrics.height());
    double y = (height() - block) / 2.0;
    if (picture) {
        const int s = kit::px(44);
        wp::icon(m_iconName).paint(&p, QRect((width() - s) / 2, int(y), s, s));
        y += picture;
    }
    p.setFont(font());
    QFont bold = font();
    bold.setBold(true);
    p.setFont(bold);
    kit::drawLabel(p, QRectF(4, y, width() - 8, nameMetrics.height()), text(), ink, Qt::AlignCenter);
    if (!m_detail.isEmpty()) {
        p.setFont(smaller(font()));
        kit::drawLabel(p, QRectF(4, y + nameMetrics.height(), width() - 8, detailMetrics.height()), m_detail,
            chosen ? kit::rowText(true) : c.textDim, Qt::AlignCenter);
    }
}

// ---- FlowGrid ------------------------------------------------------------------------

FlowGrid::FlowGrid(int minimumColumnWidth, QWidget *parent)
    : QWidget(parent)
    , m_minimum(minimumColumnWidth)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void FlowGrid::add(QWidget *widget)
{
    widget->setParent(this);
    m_items << widget;
    widget->show();
    arrange();
}

void FlowGrid::clear()
{
    for (QWidget *w : std::as_const(m_items)) {
        w->hide();
        w->setParent(nullptr);
        w->deleteLater();
    }
    m_items.clear();
}

QVector<QWidget *> FlowGrid::items() const
{
    QVector<QWidget *> out;
    for (QWidget *w : m_items)
        if (!w->isHidden())
            out << w;
    return out;
}

int FlowGrid::columnsFor(int width) const
{
    const int gap = kit::px(8);
    const int count = std::max<int>(1, int(items().size()));
    int columns = std::clamp((width + gap) / (kit::px(m_minimum) + gap), 1, count);
    // No row with a single one left over.
    while (columns > 2 && count % columns == 1)
        --columns;
    return columns;
}

void FlowGrid::arrange()
{
    const QVector<QWidget *> shown = items();
    if (shown.isEmpty())
        return;
    const int gap = kit::px(8), columns = columnsFor(width());
    const int column = (width() - gap * (columns - 1)) / columns;
    int y = 0;
    for (int first = 0; first < shown.size(); first += columns) {
        const auto row = shown.mid(first, columns);
        int height = 0;
        for (QWidget *w : row)
            height = std::max(height, w->sizeHint().height());
        for (int i = 0; i < row.size(); ++i)
            row[i]->setGeometry(i * (column + gap), y, column, height);
        y += height + gap;
    }
    if (height() != y - gap || minimumHeight() != y - gap)
        setFixedHeight(y - gap);
}

QSize FlowGrid::sizeHint() const
{
    return QSize(kit::px(m_minimum) * 2, height());
}

QSize FlowGrid::minimumSizeHint() const
{
    return QSize(kit::px(m_minimum), minimumHeight());
}

void FlowGrid::resizeEvent(QResizeEvent *)
{
    arrange();
}

bool FlowGrid::event(QEvent *event)
{
    // A widget changed its size or was hidden.
    if (event->type() == QEvent::LayoutRequest)
        arrange();
    return QWidget::event(event);
}

} // namespace wp
