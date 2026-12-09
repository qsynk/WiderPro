#include "app/shell/RadialMenu.h"

#include "app/Theme.h"
#include "tools/ToolManager.h"

#include <QAction>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace wp {

namespace {
    const char *const kSlotsKey = "shell/radialSlots";
}

QStringList RadialSlots::defaults()
{
    return { QStringLiteral("brush"), QStringLiteral("pencil"), QStringLiteral("eraser"),
        QStringLiteral("paint"), QStringLiteral("select"), QStringLiteral("transform"),
        QStringLiteral("dropper"), QStringLiteral("hand") };
}

QStringList RadialSlots::load(const QSettings &settings)
{
    QStringList ids = settings.value(QLatin1String(kSlotsKey)).toStringList();
    const QStringList def = defaults();
    while (ids.size() < kCount)
        ids << def.at(ids.size());
    while (ids.size() > kCount)
        ids.removeLast();
    for (int i = 0; i < kCount; ++i)
        if (ids.at(i).isEmpty())
            ids[i] = def.at(i);
    return ids;
}

void RadialSlots::save(QSettings &settings, const QStringList &ids)
{
    settings.setValue(QLatin1String(kSlotsKey), ids);
}

QStringList RadialSlots::assign(const QStringList &ids, int index, const QString &toolId)
{
    QStringList out = ids;
    if (index >= 0 && index < out.size() && !toolId.isEmpty())
        out[index] = toolId;
    return out;
}

int RadialSlots::slotAt(const QPointF &p, double innerRadius)
{
    if (std::hypot(p.x(), p.y()) <= innerRadius)
        return -1;
    const double angle = std::atan2(p.x(), -p.y()); // 0 = up, clockwise positive
    const double step = 2 * std::numbers::pi / kCount;
    int slot = int(std::floor((angle + step / 2) / step));
    slot = ((slot % kCount) + kCount) % kCount;
    return slot;
}

// ---------------------------------------------------------------------------

RadialMenu::RadialMenu(ToolManager *tools, QWidget *parent)
    : QWidget(parent)
    , m_slots(RadialSlots::defaults())
    , m_tools(tools)
{
    setObjectName(QStringLiteral("radialMenu"));
    setMouseTracking(true);
    setAttribute(Qt::WA_TranslucentBackground);
    setFocusPolicy(Qt::NoFocus);
    hide();
}

void RadialMenu::setSlots(const QStringList &ids)
{
    m_slots = ids;
    while (m_slots.size() < RadialSlots::kCount)
        m_slots << RadialSlots::defaults().at(m_slots.size());
    update();
}

void RadialMenu::openAt(const QPointF &centre)
{
    if (parentWidget())
        setGeometry(parentWidget()->rect());
    m_centre = centre;
    m_hover = -1;
    show();
    raise();
    update();
}

void RadialMenu::close()
{
    hide();
    m_hover = -1;
}

void RadialMenu::setPointer(const QPointF &parentPos)
{
    const int slot = RadialSlots::slotAt(parentPos - m_centre, kInner);
    if (slot != m_hover) {
        m_hover = slot;
        update();
    }
}

QString RadialMenu::chooseHovered()
{
    const int slot = m_hover;
    close();
    if (slot < 0 || slot >= m_slots.size())
        return {};
    const QString id = m_slots.at(slot);
    if (m_tools && m_tools->tool(id))
        emit toolChosen(id);
    return id;
}

void RadialMenu::mouseMoveEvent(QMouseEvent *event)
{
    setPointer(event->position());
}

void RadialMenu::mousePressEvent(QMouseEvent *event)
{
    setPointer(event->position());
    if (event->button() == Qt::LeftButton) {
        chooseHovered();
        return;
    }
    if (event->button() == Qt::RightButton && m_hover >= 0 && m_tools
        && m_tools->currentTool()) {
        const int slot = m_hover;
        Tool *current = m_tools->currentTool();
        QMenu menu(this);
        QAction *assign = menu.addAction(tr("Assign current tool (%1) to this slot").arg(current->name()));
        if (menu.exec(event->globalPosition().toPoint()) == assign) {
            m_slots = RadialSlots::assign(m_slots, slot, current->id());
            emit slotsChanged(m_slots);
        }
        close();
    }
}

void RadialMenu::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape)
        close();
    else
        QWidget::keyPressEvent(event);
}

void RadialMenu::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const ThemeColors &c = Theme::colors();
    p.fillRect(rect(), QColor(0, 0, 0, 56));

    const double step = 360.0 / RadialSlots::kCount;
    const QRectF outer(m_centre.x() - kOuter, m_centre.y() - kOuter, kOuter * 2, kOuter * 2);
    const QRectF inner(m_centre.x() - kInner, m_centre.y() - kInner, kInner * 2, kInner * 2);
    const QString currentId
        = m_tools && m_tools->currentTool() ? m_tools->currentTool()->id() : QString();

    for (int i = 0; i < RadialSlots::kCount; ++i) {
        const double centreDeg = i * step; // Clockwise from up
        const double start = 90.0 - centreDeg - step / 2;
        QPainterPath path;
        path.arcMoveTo(outer, start);
        path.arcTo(outer, start, step);
        path.arcTo(inner, start + step, -step);
        path.closeSubpath();

        const bool hovered = i == m_hover;
        QColor fill = hovered ? c.accent : c.panel;
        fill.setAlpha(hovered ? 235 : 225);
        p.setPen(QPen(c.window, 2));
        p.setBrush(fill);
        p.drawPath(path);

        Tool *tool = m_tools ? m_tools->tool(m_slots.value(i)) : nullptr;
        const double rad = centreDeg * std::numbers::pi / 180.0;
        const double mid = (kInner + kOuter) / 2;
        const QPointF pos(m_centre.x() + mid * std::sin(rad), m_centre.y() - mid * std::cos(rad));
        if (tool) {
            const QIcon ic = icon(tool->iconName());
            const bool isCurrent = tool->id() == currentId;
            // On the accent-coloured hovered slot the plain (light) icon stays readable.
            const bool active = isCurrent && !hovered;
            ic.paint(&p, QRect(int(pos.x()) - 15, int(pos.y()) - 15, 30, 30), Qt::AlignCenter,
                active ? QIcon::Selected : QIcon::Normal, active ? QIcon::On : QIcon::Off);
            if (isCurrent && !hovered) {
                p.setPen(Qt::NoPen);
                p.setBrush(c.accent);
                p.drawEllipse(QPointF(pos.x(), pos.y() + 21), 2.5, 2.5);
            }
        }
    }

    // Centre disc with the name of the hovered (else current) tool.
    p.setPen(QPen(c.window, 2));
    QColor disc = c.panel;
    disc.setAlpha(235);
    p.setBrush(disc);
    p.drawEllipse(m_centre, kInner - 6, kInner - 6);
    Tool *label = m_hover >= 0 && m_tools ? m_tools->tool(m_slots.value(m_hover))
                                          : (m_tools ? m_tools->currentTool() : nullptr);
    if (label) {
        QFont f = font();
        f.setPointSizeF(f.pointSizeF() * 0.85);
        p.setFont(f);
        p.setPen(c.text);
        const QRectF r(m_centre.x() - kInner + 8, m_centre.y() - 12, (kInner - 8) * 2, 24);
        p.drawText(r, Qt::AlignCenter | Qt::TextWordWrap, label->name());
    }
}

} // namespace wp
