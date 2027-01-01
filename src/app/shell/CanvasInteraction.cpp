#include "app/shell/CanvasInteraction.h"

#include "app/Theme.h"
#include "app/pen/PenButtons.h"
#include "app/shell/RadialMenu.h"
#include "canvas/CanvasView.h"
#include "tools/ToolManager.h"

#include <QCursor>
#include <QEvent>
#include <QKeyEvent>
#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QSettings>
#include <QTabletEvent>

#include <algorithm>
#include <cmath>

namespace wp {

namespace quickresize {

    double dragSize(double startSize, double dx)
    {
        return std::clamp(startSize * std::pow(1.012, dx), kMinSize, kMaxSize);
    }

    double dragOpacity(double startOpacity, double dx)
    {
        return std::clamp(startOpacity + dx / 200.0, 0.01, 1.0);
    }

    std::optional<double> sizeOf(Tool *tool)
    {
        if (tool && tool->hasBrushSize())
            return tool->brushSize();
        return std::nullopt;
    }

    std::optional<double> opacityOf(Tool *tool)
    {
        if (tool && tool->hasBrushOpacity())
            return tool->brushOpacity();
        return std::nullopt;
    }

    void setSize(Tool *tool, double size)
    {
        if (tool && tool->hasBrushSize())
            tool->setBrushSize(std::clamp(size, kMinSize, std::min(kMaxSize, tool->brushSizeMaximum())));
    }

    void setOpacity(Tool *tool, double opacity)
    {
        if (tool && tool->hasBrushOpacity())
            tool->setBrushOpacity(std::clamp(opacity, 0.01, 1.0));
    }

} // namespace quickresize

// Transparent child of the canvas that shows the size circle / opacity while
// dragging with Ctrl+Alt.
class QuickOverlay : public QWidget {
public:
    explicit QuickOverlay(QWidget *parent)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_TranslucentBackground);
        setFocusPolicy(Qt::NoFocus);
        hide();
    }

    void setFeedback(const QPointF &centre, double diameterPx, const QString &label, double opacity)
    {
        m_centre = centre;
        m_diameter = std::max(2.0, diameterPx);
        m_label = label;
        m_opacity = opacity;
        if (parentWidget())
            setGeometry(parentWidget()->rect());
        show();
        raise();
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const ThemeColors &c = Theme::colors();
        const double r = m_diameter / 2;
        if (m_opacity >= 0) {
            QColor fill = c.text;
            fill.setAlphaF(m_opacity);
            p.setPen(Qt::NoPen);
            p.setBrush(fill);
            p.drawEllipse(m_centre, r, r);
        }
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0, 0, 0, 200), 3));
        p.drawEllipse(m_centre, r, r);
        p.setPen(QPen(QColor(255, 255, 255, 235), 1.25));
        p.drawEllipse(m_centre, r, r);

        // Value label below the circle.
        QFont f = font();
        f.setBold(true);
        p.setFont(f);
        const QFontMetrics fm(f);
        const int w = fm.horizontalAdvance(m_label) + 20;
        const QRectF box(m_centre.x() - w / 2.0, m_centre.y() + r + 10, w, 24);
        p.setPen(Qt::NoPen);
        QColor bg = c.panel;
        bg.setAlpha(235);
        p.setBrush(bg);
        p.drawRoundedRect(box, 6, 6);
        p.setPen(c.text);
        p.drawText(box, Qt::AlignCenter, m_label);
    }

private:
    QPointF m_centre;
    double m_diameter = 10;
    double m_opacity = -1;
    QString m_label;
};

// ---------------------------------------------------------------------------

CanvasInteraction::CanvasInteraction(
    CanvasView *canvas, ToolManager *tools, QSettings *settings, QObject *parent)
    : QObject(parent)
    , m_canvas(canvas)
    , m_tools(tools)
    , m_settings(settings)
{
    m_radial = new RadialMenu(tools, canvas);
    m_overlay = new QuickOverlay(canvas);
    if (m_settings)
        m_radial->setSlots(RadialSlots::load(*m_settings));
    connect(m_radial, &RadialMenu::toolChosen, this,
        [this](const QString &id) { m_tools->setCurrentTool(id); });
    connect(m_radial, &RadialMenu::slotsChanged, this, [this]() { saveSlots(); });

    m_holdTimer.setSingleShot(true);
    m_holdTimer.setInterval(250);
    connect(&m_holdTimer, &QTimer::timeout, this, [this]() {
        if (!m_holdPending || !m_canvas)
            return;
        m_holdPending = false;
        if (Tool *t = m_tools->currentTool())
            t->cancel();
        openRadial();
    });
    canvas->installEventFilter(this);
}

void CanvasInteraction::saveSlots()
{
    if (m_settings)
        RadialSlots::save(*m_settings, m_radial->slotIds());
}

void CanvasInteraction::assignCurrentToolToSlot(int slot)
{
    Tool *t = m_tools->currentTool();
    if (!t)
        return;
    m_radial->setSlots(RadialSlots::assign(m_radial->slotIds(), slot, t->id()));
    saveSlots();
}

void CanvasInteraction::resetRadialSlots()
{
    m_radial->setSlots(RadialSlots::defaults());
    saveSlots();
}

void CanvasInteraction::openRadial()
{
    if (!m_canvas)
        return;
    QPoint centre = m_canvas->mapFromGlobal(QCursor::pos());
    const int margin = 130;
    const QRect area = m_canvas->rect().adjusted(margin, margin, -margin, -margin);
    QPoint clamped = centre;
    if (area.isValid()) {
        clamped.setX(std::clamp(centre.x(), area.left(), area.right()));
        clamped.setY(std::clamp(centre.y(), area.top(), area.bottom()));
    }
    if (clamped != centre)
        QCursor::setPos(m_canvas->mapToGlobal(clamped));
    m_radial->openAt(clamped);
    m_radial->setPointer(clamped);
}

void CanvasInteraction::closeRadial(bool choose)
{
    if (!m_radial->isOpen())
        return;
    if (choose)
        m_radial->chooseHovered();
    else
        m_radial->close();
}

void CanvasInteraction::beginDrag(Drag kind, const QPointF &pos)
{
    m_drag = kind;
    m_dragStart = pos;
    m_dragTool = m_tools->currentTool();
    if (kind == Drag::Size) {
        m_dragValue = quickresize::sizeOf(m_dragTool).value_or(0);
    } else if (kind == Drag::Opacity) {
        m_dragValue = quickresize::opacityOf(m_dragTool).value_or(0);
    } else if (kind == Drag::Rotate) {
        m_dragValue = m_canvas->rotation();
        const QPointF c(m_canvas->width() / 2.0, m_canvas->height() / 2.0);
        m_dragAngle = QLineF(c, pos).angle();
    }
    updateDrag(pos, {});
}

void CanvasInteraction::updateDrag(const QPointF &pos, Qt::KeyboardModifiers)
{
    const double dx = pos.x() - m_dragStart.x();
    switch (m_drag) {
    case Drag::Size:
        if (quickresize::sizeOf(m_dragTool)) {
            quickresize::setSize(m_dragTool, quickresize::dragSize(m_dragValue, dx));
            const double v = quickresize::sizeOf(m_dragTool).value_or(0);
            // The outline as large as the tool will paint it.
            const double shown = m_dragTool->brushCursorSize() > 0 ? m_dragTool->brushCursorSize() : v;
            m_overlay->setFeedback(m_dragStart, shown * m_canvas->viewScale(),
                tr("Size  %1 px").arg(v, 0, 'f', v < 10 ? 1 : 0), -1);
            m_dragTool->requestRepaint();
        }
        break;
    case Drag::Opacity:
        if (quickresize::opacityOf(m_dragTool)) {
            quickresize::setOpacity(m_dragTool, quickresize::dragOpacity(m_dragValue, dx));
            const double v = quickresize::opacityOf(m_dragTool).value_or(1);
            const double size = quickresize::sizeOf(m_dragTool).value_or(20.0);
            m_overlay->setFeedback(m_dragStart, size * m_canvas->viewScale(),
                tr("Opacity  %1 %").arg(std::lround(v * 100)), v);
            m_dragTool->requestRepaint();
        }
        break;
    case Drag::Rotate: {
        const QPointF c(m_canvas->width() / 2.0, m_canvas->height() / 2.0);
        const double angle = QLineF(c, pos).angle();
        m_canvas->setRotation(m_dragValue - (angle - m_dragAngle));
        break;
    }
    case Drag::None:
        break;
    }
}

void CanvasInteraction::endDrag()
{
    const Drag kind = m_drag;
    m_drag = Drag::None;
    m_overlay->hide();
    if ((kind == Drag::Size || kind == Drag::Opacity) && m_dragTool)
        emit m_dragTool->optionsChanged(); // Panels re-read the new value
    m_dragTool = nullptr;
}

bool CanvasInteraction::handlePointer(QEvent *event, const QPointF &pos, Qt::MouseButton button,
    Qt::MouseButtons buttons, Qt::KeyboardModifiers mods, bool press, bool release)
{
    Q_UNUSED(buttons);
    const bool tablet = event->type() == QEvent::TabletPress
        || event->type() == QEvent::TabletMove || event->type() == QEvent::TabletRelease;
    auto consume = [&]() {
        if (tablet)
            event->accept(); // Otherwise Qt would synthesize a mouse event from it
        return true;
    };

    if (press) {
        if (button == Qt::LeftButton && m_drag == Drag::None && !m_radial->isOpen()) {
            const bool ctrlAlt = (mods & Qt::ControlModifier) && (mods & Qt::AltModifier);
            // Only claim Ctrl+Alt+drag when the tool has a size/opacity to change; otherwise
            // let CanvasView rotate the canvas.
            Tool *cur = m_tools->currentTool();
            if (ctrlAlt && (quickresize::sizeOf(cur) || quickresize::opacityOf(cur))) {
                beginDrag((mods & Qt::ShiftModifier) ? Drag::Opacity : Drag::Size, pos);
                return consume();
            }
            if (m_rotateKey && !(mods & (Qt::ControlModifier | Qt::AltModifier))) {
                beginDrag(Drag::Rotate, pos);
                return consume();
            }
        }
        if (button == Qt::RightButton && mods == Qt::NoModifier && m_drag == Drag::None
            && !m_radial->isOpen()
            && (!tablet || penbuttons::action(penbuttons::Part::Lower) == penbuttons::Action::RightClick)) {
            m_holdPending = true;
            m_holdTimer.start();
        }
        return m_drag != Drag::None;
    }
    if (release) {
        if (m_drag != Drag::None) {
            endDrag();
            return consume();
        }
        if (button == Qt::RightButton) {
            m_holdTimer.stop();
            m_holdPending = false;
            if (m_radial->isOpen()) {
                closeRadial(true);
                return false; // The canvas still gets the release to finish its gesture
            }
        }
        return false;
    }
    // Move
    if (m_drag != Drag::None) {
        updateDrag(pos, mods);
        return consume();
    }
    if (m_radial->isOpen()) {
        m_radial->setPointer(pos);
        return consume();
    }
    return false;
}

bool CanvasInteraction::eventFilter(QObject *watched, QEvent *event)
{
    if (watched != m_canvas)
        return QObject::eventFilter(watched, event);

    switch (event->type()) {
    case QEvent::KeyPress: {
        auto *ke = static_cast<QKeyEvent *>(event);
        if (ke->key() == Qt::Key_Tab && ke->modifiers() == Qt::NoModifier) {
            if (!ke->isAutoRepeat() && m_canvas->underMouse() && !m_radial->isOpen()) {
                m_tabHeld = true;
                openRadial();
            }
            return m_tabHeld || m_canvas->underMouse();
        }
        if (ke->key() == Qt::Key_R && !ke->isAutoRepeat() && ke->modifiers() == Qt::NoModifier)
            m_rotateKey = true;
        if (ke->key() == Qt::Key_Escape && m_radial->isOpen()) {
            m_tabHeld = false;
            closeRadial(false);
            return true;
        }
        return false;
    }
    case QEvent::KeyRelease: {
        auto *ke = static_cast<QKeyEvent *>(event);
        if (ke->isAutoRepeat())
            return ke->key() == Qt::Key_Tab && m_tabHeld;
        if (ke->key() == Qt::Key_Tab && m_tabHeld) {
            m_tabHeld = false;
            closeRadial(true);
            return true;
        }
        if (ke->key() == Qt::Key_R) {
            m_rotateKey = false;
            if (m_drag == Drag::Rotate)
                endDrag();
        }
        return false;
    }
    case QEvent::FocusOut:
        m_rotateKey = false;
        m_tabHeld = false;
        m_holdTimer.stop();
        m_holdPending = false;
        if (m_drag != Drag::None)
            endDrag();
        closeRadial(false);
        return false;
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseMove: {
        auto *me = static_cast<QMouseEvent *>(event);
        return handlePointer(event, me->position(), me->button(), me->buttons(), me->modifiers(),
            event->type() == QEvent::MouseButtonPress,
            event->type() == QEvent::MouseButtonRelease);
    }
    case QEvent::TabletPress:
    case QEvent::TabletRelease:
    case QEvent::TabletMove: {
        auto *te = static_cast<QTabletEvent *>(event);
        return handlePointer(event, te->position(), te->button(), te->buttons(), te->modifiers(),
            event->type() == QEvent::TabletPress, event->type() == QEvent::TabletRelease);
    }
    default:
        break;
    }
    return false;
}

} // namespace wp
