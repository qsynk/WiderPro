#include "panels/layers/SwatchRow.h"

#include "app/Theme.h"
#include "panels/layers/TagColours.h"
#include "widgets/kit/Kit.h"

#include <QColorDialog>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>

#include <algorithm>

namespace wp {

SwatchRow::SwatchRow(const QString &title, bool custom, QWidget *parent)
    : QWidget(parent)
    , m_title(title)
    , m_custom(custom)
{
    QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
}

void SwatchRow::setCurrent(const QColor &colour)
{
    m_current = colour;
    update();
}

int SwatchRow::count() const
{
    return 1 + int(layerTagColours().size()) + (m_custom ? 1 : 0);
}

int SwatchRow::columns(int width) const
{
    return std::clamp(width / kit::px(22), 1, count());
}

int SwatchRow::heightForWidth(int width) const
{
    const int rows = (count() + columns(width) - 1) / columns(width);
    return kit::px(16) + rows * kit::px(22);
}

QSize SwatchRow::sizeHint() const
{
    const int w = kit::px(22) * count();
    return QSize(w, heightForWidth(w));
}

QSize SwatchRow::minimumSizeHint() const
{
    return QSize(kit::px(110), kit::px(38));
}

QRect SwatchRow::swatchRect(int index) const
{
    const int per = columns(width());
    const int cell = kit::px(22);
    return QRect((index % per) * cell, kit::px(16) + (index / per) * cell, cell, cell);
}

void SwatchRow::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const ThemeColors &c = Theme::colors();
    p.setPen(c.textDim);
    p.drawText(QRect(0, 0, width(), kit::px(15)), Qt::AlignLeft | Qt::AlignVCenter, m_title);
    const auto &tags = layerTagColours();
    bool named = !m_current.isValid();
    for (int i = 0; i < count(); ++i) {
        const QRectF dot = QRectF(swatchRect(i)).adjusted(
            kit::px(3), kit::px(3), -kit::px(3), -kit::px(3));
        const bool custom = i > tags.size();
        const QColor colour = i == 0 ? QColor() : custom ? QColor() : tags[i - 1].colour;
        bool on = i == 0 ? !m_current.isValid() : !custom && m_current == colour;
        named = named || on;
        if (custom)
            on = !named;
        p.setPen(Qt::NoPen);
        p.setBrush(custom && on ? m_current : colour.isValid() ? colour : kit::track());
        p.drawEllipse(dot);
        p.setPen(QPen(c.textDim, kit::px(1.4), Qt::SolidLine, Qt::RoundCap));
        if (i == 0) {
            p.drawLine(dot.bottomLeft() + QPointF(kit::px(4), -kit::px(4)),
                dot.topRight() + QPointF(-kit::px(4), kit::px(4)));
        } else if (custom && !on) {
            const QPointF m = dot.center();
            p.drawLine(m - QPointF(kit::px(3.5), 0), m + QPointF(kit::px(3.5), 0));
            p.drawLine(m - QPointF(0, kit::px(3.5)), m + QPointF(0, kit::px(3.5)));
        }
        if (on) {
            p.setPen(QPen(c.text, kit::px(1.6)));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(dot.adjusted(-kit::px(2), -kit::px(2), kit::px(2), kit::px(2)));
        }
    }
}

void SwatchRow::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    const auto &tags = layerTagColours();
    for (int i = 0; i < count(); ++i) {
        if (!swatchRect(i).contains(event->position().toPoint()))
            continue;
        QColor colour;
        if (i > tags.size()) {
            colour = QColorDialog::getColor(
                m_current.isValid() ? m_current : QColor(64, 128, 255), window(), m_title);
            if (!colour.isValid())
                return;
        } else if (i > 0) {
            colour = tags[i - 1].colour;
        }
        setCurrent(colour);
        emit picked(colour);
        return;
    }
}

bool SwatchRow::event(QEvent *e)
{
    if (e->type() == QEvent::ToolTip) {
        const auto *help = static_cast<QHelpEvent *>(e);
        const auto &tags = layerTagColours();
        for (int i = 0; i < count(); ++i) {
            if (!swatchRect(i).contains(help->pos()))
                continue;
            const QString name = i == 0 ? tr("None")
                : i > tags.size()
                ? tr("Another colour")
                : QCoreApplication::translate("wp::LayerTags", tags[i - 1].name);
            QToolTip::showText(help->globalPos(), name, this);
            return true;
        }
    }
    return QWidget::event(e);
}

} // namespace wp
