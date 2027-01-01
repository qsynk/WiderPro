#include "canvas/gestures/TouchGestures.h"

#include "app/ActionManager.h"
#include "app/Preferences.h"
#include "canvas/CanvasView.h"
#include "canvas/StripControls.h"
#include "core/Document.h"
#include "tools/ToolManager.h"

#include <QCoreApplication>
#include <QLineF>
#include <QMouseEvent>
#include <QPointingDevice>
#include <QTouchEvent>
#include <QUndoStack>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {
    constexpr double kSlop = 12; // View pixels a resting finger may wander
    constexpr double kSwipe = 70;
    constexpr double kSnap = 6; // Degrees

    // A finger flat on the glass presses harder than its tip.
    double pressureOf(const QEventPoint &point, const QInputDevice *device)
    {
        if (device && device->capabilities().testFlag(QInputDevice::Capability::Pressure) && point.pressure() > 0
            && point.pressure() < 1)
            return point.pressure();
        const QSizeF contact = point.ellipseDiameters();
        const double size = (contact.width() + contact.height()) / 2;
        return size > 0 ? std::clamp((size - 5) / 20, 0.1, 1.0) : -1;
    }
} // namespace

TouchSettings TouchSettings::load()
{
    const Preferences *p = Preferences::instance();
    const auto on = [p](const char *key, bool standard) {
        return p->value(QString::fromLatin1(key), standard).toBool();
    };
    TouchSettings s;
    s.oneFingerDraws = p->value(QStringLiteral("touch/oneFinger")).toString() != QLatin1String("move");
    s.navigate = on("touch/navigate", true);
    s.tapUndo = on("touch/tapUndo", true);
    s.tapRedo = on("touch/tapRedo", true);
    s.holdPicks = on("touch/hold", true);
    s.swipeCopies = on("touch/swipe", true);
    s.ignorePalm = on("touch/palm", true);
    s.sizePresses = on("touch/pressure", false);
    return s;
}

TouchGestures::TouchGestures(CanvasView *canvas)
    : QObject(canvas)
    , m_canvas(canvas)
{
    m_holdTimer.setSingleShot(true);
    m_holdTimer.setInterval(kHoldMs);
    connect(&m_holdTimer, &QTimer::timeout, this, &TouchGestures::hold);
}

void TouchGestures::penSeen()
{
    m_pen.start();
    if (m_mode == Mode::Idle || !m_settings.ignorePalm)
        return;
    if (m_mode == Mode::Drawing)
        m_canvas->cancelStroke();
    m_holdTimer.stop();
    m_mode = Mode::Done;
}

void TouchGestures::say(const QString &text) const
{
    if (ToolManager *tools = m_canvas->toolManager())
        if (Tool *tool = tools->currentTool())
            tool->showMessage(text, 1200);
}

void TouchGestures::send(int type, const QPointF &at)
{
    const auto kind = QEvent::Type(type);
    const Qt::MouseButton button = kind == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
    QMouseEvent event(kind, at, m_canvas->mapToGlobal(at), button,
        kind == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(m_canvas, &event);
}

// The finger is drawing: what it did while that was open is drawn first.
void TouchGestures::startDrawing()
{
    m_mode = Mode::Drawing;
    m_holdTimer.stop();
    for (qsizetype i = 0; i < m_path.size(); ++i) {
        m_canvas->setFingerPressure(m_pressures[i]);
        send(i == 0 ? QEvent::MouseButtonPress : QEvent::MouseMove, m_path[i]);
    }
    m_path.clear();
    m_pressures.clear();
}

void TouchGestures::hold()
{
    if (m_mode != Mode::Waiting || !m_settings.holdPicks)
        return;
    m_mode = Mode::Done;
    m_canvas->pickColourAt(m_start);
}

void TouchGestures::begin()
{
    m_settings = TouchSettings::load();
    m_path.clear();
    m_pressures.clear();
    m_most = 0;
    m_travelled = m_turning = false;
    m_clock.start();
    const bool resting = m_settings.ignorePalm && m_pen.isValid() && m_pen.elapsed() < kPenAwayMs;
    m_mode = resting ? Mode::Done : Mode::Waiting;
}

void TouchGestures::finish(bool cancelled)
{
    m_holdTimer.stop();
    const bool tap = !cancelled && !m_travelled && m_clock.elapsed() <= kTapMs;
    if (m_mode == Mode::Waiting && !cancelled && m_most == 1 && !m_path.isEmpty()) {
        // A tap of one finger: a dot, or whatever a click does with this tool.
        if (m_settings.oneFingerDraws) {
            const QPointF at = m_path.last();
            startDrawing();
            send(QEvent::MouseButtonRelease, at);
        }
    } else if (m_mode == Mode::Drawing) {
        if (cancelled)
            m_canvas->cancelStroke();
        else
            send(QEvent::MouseButtonRelease, m_middle);
    } else if (m_mode == Mode::Moving) {
        m_canvas->endNavigation();
    } else if (m_mode == Mode::Two && tap && m_settings.tapUndo) {
        m_canvas->document()->undoStack()->undo();
        say(tr("Undo"));
    } else if (m_mode == Mode::Three && tap && m_settings.tapRedo) {
        m_canvas->document()->undoStack()->redo();
        say(tr("Redo"));
    }
    if (m_mode == Mode::Two)
        m_canvas->endNavigation();
    m_canvas->setFingerPressure(-1);
    m_mode = Mode::Idle;
}

void TouchGestures::moveView(const QPointF &from, const QPointF &to, double zoomBy, double turnBy)
{
    if (m_canvas->isScrolled()) {
        // A strip is read downwards: it zooms and scrolls, and stays upright.
        m_canvas->setZoomAt(m_canvas->zoom() * zoomBy, to);
        m_canvas->panBy({ to.x() - from.x(), 0 });
        m_canvas->scrollBy(from.y() - to.y(), false);
        return;
    }
    const QPointF held = m_canvas->mapToStage(from);
    m_canvas->setZoomAt(m_canvas->zoom() * zoomBy, from);
    if (turnBy != 0) {
        m_turn += turnBy;
        const double upright = std::round(m_turn / 90) * 90;
        m_canvas->setRotation(std::abs(m_turn - upright) < kSnap ? upright : m_turn);
    }
    m_canvas->panBy(to - m_canvas->mapToView(held));
}

bool TouchGestures::handle(QTouchEvent *event)
{
    event->accept();
    if (event->type() == QEvent::TouchBegin)
        begin();
    if (m_mode == Mode::Idle)
        return true;
    if (event->type() == QEvent::TouchCancel) {
        finish(true);
        return true;
    }
    const bool end = event->type() == QEvent::TouchEnd;
    QVector<QEventPoint> down;
    for (const QEventPoint &p : event->points()) {
        if (p.state() != QEventPoint::Released)
            down.push_back(p);
    }
    const int fingers = int(event->points().size());
    m_most = std::max(m_most, fingers);
    if (m_mode == Mode::Done) {
        if (end)
            finish(true);
        return true;
    }

    // More fingers than before: a gesture, and no line after all.
    const Mode wanted = fingers >= 3 ? Mode::Three : fingers == 2 ? Mode::Two : Mode::Waiting;
    const bool more = (wanted == Mode::Two && (m_mode == Mode::Waiting || m_mode == Mode::Drawing || m_mode == Mode::Moving))
        || (wanted == Mode::Three && m_mode != Mode::Three);
    QPointF middle;
    for (const QEventPoint &p : event->points())
        middle += p.position();
    middle /= std::max(1, fingers);
    if (more) {
        if (m_mode == Mode::Drawing)
            m_canvas->cancelStroke();
        else if (m_mode == Mode::Moving)
            m_canvas->endNavigation();
        else
            m_canvas->cancelStroke(); // Whatever the mouse was doing stops too
        m_holdTimer.stop();
        m_path.clear();
        m_pressures.clear();
        m_mode = wanted;
        m_middle = m_start = middle;
        if (wanted == Mode::Two) {
            const QLineF between(event->points()[0].position(), event->points()[1].position());
            m_span = std::max(1.0, between.length());
            m_angle = between.angle();
            m_turn = m_canvas->rotation();
        }
    }

    const QEventPoint &first = event->points().first();
    const double pressure = m_settings.sizePresses ? pressureOf(first, event->device()) : -1;
    switch (m_mode) {
    case Mode::Waiting:
        if (m_path.isEmpty()) {
            m_start = first.position();
            if (m_settings.holdPicks)
                m_holdTimer.start();
        }
        if (!end) {
            m_path.push_back(first.position());
            m_pressures.push_back(pressure);
        }
        m_middle = first.position();
        if (QLineF(m_start, first.position()).length() > kSlop) {
            m_travelled = true;
            m_holdTimer.stop();
            if (m_settings.oneFingerDraws) {
                startDrawing();
            } else {
                m_mode = Mode::Moving;
                moveView(m_start, first.position(), 1, 0);
            }
        }
        break;
    case Mode::Drawing:
        if (first.state() == QEventPoint::Updated) {
            m_canvas->setFingerPressure(pressure);
            send(QEvent::MouseMove, first.position());
        }
        m_middle = first.position();
        break;
    case Mode::Moving:
        moveView(m_middle, first.position(), 1, 0);
        m_middle = first.position();
        break;
    case Mode::Two: {
        if (down.size() < 2)
            break;
        const QLineF between(down[0].position(), down[1].position());
        const double span = std::max(1.0, between.length());
        double turned = m_angle - between.angle(); // Clockwise, as the view turns
        turned -= std::round(turned / 360) * 360;
        if (!m_travelled
            && (QLineF(m_start, middle).length() > kSlop || std::abs(span - m_span) > kSlop
                || std::abs(turned) > 8))
            m_travelled = true;
        if (!m_travelled || !m_settings.navigate)
            break;
        // Turning starts only when clearly meant, or every zoom would tilt the page.
        if (!m_turning && std::abs(turned) > 8) {
            m_turning = true;
            m_angle = between.angle();
            turned = 0;
        }
        moveView(m_middle, middle, span / m_span, m_turning ? turned : 0);
        m_middle = middle;
        m_span = span;
        if (m_turning)
            m_angle = between.angle();
        break;
    }
    case Mode::Three: {
        const double moved = middle.y() - m_start.y();
        if (QLineF(m_start, middle).length() > kSlop)
            m_travelled = true;
        if (m_settings.swipeCopies && std::abs(moved) > kSwipe && !end) {
            const QString id = moved > 0 ? QStringLiteral("edit.copy") : QStringLiteral("edit.paste");
            if (QAction *action = ActionManager::instance()->action(id))
                action->trigger();
            say(moved > 0 ? tr("Copy") : tr("Paste"));
            m_mode = Mode::Done;
        }
        break;
    }
    case Mode::Idle:
    case Mode::Done:
        break;
    }
    if (end)
        finish(false);
    return true;
}

} // namespace wp
