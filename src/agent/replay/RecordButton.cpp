#include "agent/replay/RecordButton.h"

#include "app/Theme.h"
#include "widgets/kit/Kit.h"

#include <QContextMenuEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>

namespace wp::agent {
RecordButton::RecordButton(QWidget *parent)
    : QAbstractButton(parent)
    , m_menu(new QMenu(this))
{
    setObjectName("wpRecordButton");
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_Hover);
    setState(State::Idle, 0);
}

QString RecordButton::text() const
{
    if (m_state == State::Idle)
        return tr("Record");
    const QString time = QStringLiteral("%1:%2:%3")
                             .arg(m_seconds / 3600)
                             .arg(m_seconds / 60 % 60, 2, 10, QLatin1Char('0'))
                             .arg(m_seconds % 60, 2, 10, QLatin1Char('0'));
    return m_state == State::Paused ? tr("Paused %1").arg(time) : time;
}

void RecordButton::setState(State state, qint64 seconds)
{
    const bool resize = state != m_state || (seconds >= 36000) != (m_seconds >= 36000);
    m_state = state;
    m_seconds = seconds;
    setToolTip(state == State::Idle ? tr("Record (Ctrl+F9): keep how you draw on this computer.")
                                    : tr("Stop recording (Ctrl+F9). The arrow has more."));
    if (resize)
        updateGeometry();
    update();
}

QSize RecordButton::sizeHint() const
{
    // Room for the widest text, so the bar does not move every second.
    const QFontMetrics metrics(font());
    int text = metrics.horizontalAdvance(this->text());
    if (m_state != State::Idle)
        text = metrics.horizontalAdvance(
            m_state == State::Paused ? tr("Paused %1").arg("0:00:00") : QString("00:00:00"));
    return { kit::px(22) + text + kit::px(8) + kit::px(18), kit::px(24) };
}

QRect RecordButton::arrow() const
{
    return { width() - kit::px(18), 0, kit::px(18), height() };
}

void RecordButton::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto &colors = Theme::colors();
    p.setPen(Qt::NoPen);
    p.setBrush(m_state == State::Idle && !underMouse() ? kit::track() : kit::hover());
    p.drawRoundedRect(rect(), height() / 2.0, height() / 2.0);
    const QColor red(0xe5, 0x48, 0x4d);
    const QPointF centre(kit::px(13), height() / 2.0);
    if (m_state == State::Paused) {
        p.setBrush(colors.textDim);
        p.drawRect(QRectF(centre.x() - kit::px(4), centre.y() - kit::px(4), kit::px(3), kit::px(8)));
        p.drawRect(QRectF(centre.x() + kit::px(1), centre.y() - kit::px(4), kit::px(3), kit::px(8)));
    } else {
        p.setBrush(red);
        p.drawEllipse(centre, kit::px(5), kit::px(5));
        if (m_state == State::Recording) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(red, 1.2));
            p.drawEllipse(centre, kit::px(8), kit::px(8));
        }
    }
    p.setPen(colors.text);
    p.drawText(rect().adjusted(kit::px(24), 0, -arrow().width(), 0),
        Qt::AlignVCenter | Qt::AlignLeft, text());
    const QPointF tip = arrow().center();
    p.setPen(QPen(colors.textDim, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const double s = kit::px(3);
    p.drawPolyline(QPolygonF { tip + QPointF(-s, -s / 2), tip + QPointF(0, s / 2),
        tip + QPointF(s, -s / 2) });
}

void RecordButton::openMenu()
{
    m_menu->popup(mapToGlobal(QPoint(0, height())));
}

void RecordButton::mousePressEvent(QMouseEvent *event)
{
    m_arrowPressed = event->button() == Qt::LeftButton && arrow().contains(event->pos());
    if (m_arrowPressed)
        openMenu();
    else
        QAbstractButton::mousePressEvent(event);
}

void RecordButton::mouseReleaseEvent(QMouseEvent *event)
{
    if (!m_arrowPressed)
        QAbstractButton::mouseReleaseEvent(event);
    m_arrowPressed = false;
}

void RecordButton::contextMenuEvent(QContextMenuEvent *event)
{
    openMenu();
    event->accept();
}
}
