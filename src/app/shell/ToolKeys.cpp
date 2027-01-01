#include "app/shell/ToolKeys.h"

#include "app/ActionManager.h"
#include "app/Preferences.h"
#include "app/shell/ToolStrip.h"

#include <algorithm>

namespace wp {

int springHoldMs()
{
    return std::clamp(Preferences::instance()->value("input/springMs", 350).toInt(), 150, 1500);
}

SameKey sameKeyAction()
{
    return SameKey(std::clamp(Preferences::instance()->value("input/sameKey", 0).toInt(), 0, 2));
}

QString toolAfterRepeat(const QString &current, const QString &previous,
    const std::function<bool(const QString &)> &exists)
{
    switch (sameKeyAction()) {
    case SameKey::Nothing: break;
    case SameKey::Back:
        if (!previous.isEmpty() && exists(previous))
            return previous;
        break;
    case SameKey::Family:
        for (const ToolSlot &slot : ToolStrip::defaultSlots()) {
            const int at = int(slot.tools.indexOf(current));
            if (at < 0)
                continue;
            for (int step = 1; step < slot.tools.size(); ++step) {
                const QString &next = slot.tools.at((at + step) % slot.tools.size());
                if (exists(next))
                    return next;
            }
        }
        break;
    }
    return current;
}

QString nextToolForKey(const QKeySequence &key, const QString &current)
{
    QStringList sharing;
    for (const ActionManager::Info &info : ActionManager::instance()->all()) {
        if (!info.action->shortcuts().contains(key))
            continue;
        if (!info.id.startsWith(QLatin1String("tool.")))
            return {};
        sharing << info.id.mid(5);
    }
    if (sharing.isEmpty())
        return {};
    return sharing.at((sharing.indexOf(current) + 1) % sharing.size());
}

} // namespace wp
