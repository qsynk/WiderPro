#include "app/CommandRegistry.h"

#include <algorithm>

namespace wp {

static QVector<CommandInfo> &registry()
{
    static QVector<CommandInfo> list;
    return list;
}

bool CommandRegistry::add(const CommandInfo &info)
{
    registry().push_back(info);
    return true;
}

QVector<CommandInfo> CommandRegistry::commands()
{
    QVector<CommandInfo> list = registry();
    std::stable_sort(list.begin(), list.end(), [](const CommandInfo &a, const CommandInfo &b) {
        if (a.menu != b.menu)
            return a.menu < b.menu;
        return a.order < b.order;
    });
    return list;
}

} // namespace wp
