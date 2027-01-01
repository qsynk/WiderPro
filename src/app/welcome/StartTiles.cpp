#include "app/welcome/StartTiles.h"

#include "app/Theme.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"

#include <QEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <utility>

namespace wp {

namespace {
    constexpr double kSmall = 0.9;

    QFont smaller(QFont f)
    {
        f.setPointSizeF(f.pointSizeF() * kSmall);
        return f;
    }
} // namespace

StartTile::StartTile(const QString &name, const QString &detail, Picture picture, QWidget *parent)
    : QAbstractButton(parent)
    , m_detail(detail)
    , m_picture(std::move(picture))
{
    setText(name);
    setCheckable(true);
    setAutoExclusive(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
    setAccessibleName(name);
    setAccessibleDescription(detail);
}

QSize StartTile::sizeHint() const
{
    const QFontMetrics name(font()), detail(smaller(font()));
    const int picture = m_picture ? kit::px(112) : 0;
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
    const bool chosen = isChecked();
    const double line = chosen ? 2 : 1, round = kit::px(12);
    const QRectF r = QRectF(rect()).adjusted(line / 2, line / 2, -line / 2, -line / 2);
    p.setPen(Qt::NoPen);
    p.setBrush(chosen ? kit::selected() : underMouse() ? kit::hover() : m_picture ? kit::card() : kit::track());
    p.drawRoundedRect(r, round, round);

    const QFontMetrics nameMetrics(font()), detailMetrics(smaller(font()));
    const int lines = nameMetrics.height() + (m_detail.isEmpty() ? 0 : detailMetrics.height());
    double top = 0;
    if (m_picture) {
        top = height() - lines - kit::px(24);
        QPainterPath card;
        card.addRoundedRect(r, round, round);
        p.save();
        p.setClipPath(card);
        p.setClipRect(QRectF(0, 0, width(), top), Qt::IntersectClip);
        p.setOpacity(chosen || underMouse() ? 1.0 : 0.82);
        m_picture(p, QRectF(0, 0, width(), top));
        p.restore();
    }
    p.setPen(QPen(chosen ? c.accent : c.border, line));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(r, round, round);
    if (hasFocus()) {
        p.setPen(QPen(c.accent, 1, Qt::DashLine));
        p.drawRoundedRect(r.adjusted(4, 4, -4, -4), round - 3, round - 3);
    }

    const double y = top + (height() - top - lines) / 2.0;
    QFont bold = font();
    bold.setBold(true);
    p.setFont(bold);
    kit::drawLabel(p, QRectF(4, y, width() - 8, nameMetrics.height()), text(), kit::rowText(chosen), Qt::AlignCenter);
    if (!m_detail.isEmpty()) {
        p.setFont(smaller(font()));
        kit::drawLabel(p, QRectF(4, y + nameMetrics.height(), width() - 8, detailMetrics.height()), m_detail,
            chosen ? kit::rowText(true) : c.textDim, Qt::AlignCenter);
    }
}

// ---- FlowGrid ------------------------------------------------------------------------

FlowGrid::FlowGrid(int minimumColumnWidth, QWidget *parent, int gap)
    : QWidget(parent)
    , m_minimum(minimumColumnWidth)
    , m_gap(gap)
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
    const int gap = kit::px(m_gap);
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
    const int gap = kit::px(m_gap), columns = columnsFor(width());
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
