#include "app/pen/HandSide.h"

#include "app/Preferences.h"

#include <QMenu>
#include <QMouseEvent>
#include <QScreen>
#include <QTabletEvent>
#include <QTouchEvent>

#include <algorithm>

namespace wp {

bool HandSide::leftHanded()
{
    return Preferences::instance()->value(QStringLiteral("pen/leftHanded"), false).toBool();
}

void HandSide::setLeftHanded(bool left)
{
    Preferences::instance()->setValue(QStringLiteral("pen/leftHanded"), left);
}

QPoint HandSide::beside(const QPoint &at, const QSize &size, const QRect &screen, bool leftHanded)
{
    constexpr int kGap = 6; // Clear of the tip
    const int toLeft = at.x() - kGap - size.width(), toRight = at.x() + kGap;
    const bool fitsLeft = toLeft >= screen.left(), fitsRight = toRight + size.width() <= screen.right() + 1;
    const int x = leftHanded ? (fitsRight || !fitsLeft ? toRight : toLeft)
                             : (fitsLeft || !fitsRight ? toLeft : toRight);
    const int y = std::clamp(at.y(), screen.top(), std::max(screen.top(), screen.bottom() + 1 - size.height()));
    return { x, y };
}

bool HandSide::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::TabletPress:
        m_at = static_cast<QTabletEvent *>(event)->globalPosition().toPoint();
        m_touched.start();
        break;
    case QEvent::TouchBegin: {
        const auto &points = static_cast<QTouchEvent *>(event)->points();
        if (!points.isEmpty()) {
            m_at = points.first().globalPosition().toPoint();
            m_touched.start();
        }
        break;
    }
    case QEvent::Show: {
        auto *menu = qobject_cast<QMenu *>(watched);
        // Only a menu that opened where the pen or finger just was: not one of
        // the menu bar's, nor a submenu.
        if (menu && m_touched.isValid() && m_touched.elapsed() < 2000
            && (menu->pos() - m_at).manhattanLength() < 24 && menu->screen())
            menu->move(beside(m_at, menu->size(), menu->screen()->availableGeometry(), leftHanded()));
        break;
    }
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

} // namespace wp
