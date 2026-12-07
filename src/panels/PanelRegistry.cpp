#include "panels/PanelRegistry.h"

#include <algorithm>

namespace wp {

static QVector<PanelInfo> &registry()
{
    static QVector<PanelInfo> list;
    return list;
}

bool PanelRegistry::add(const PanelInfo &info)
{
    registry().push_back(info);
    return true;
}

QVector<PanelInfo> PanelRegistry::panels()
{
    QVector<PanelInfo> list = registry();
    std::stable_sort(list.begin(), list.end(), [](const PanelInfo &a, const PanelInfo &b) {
        if (a.area != b.area)
            return int(a.area) < int(b.area);
        return a.order < b.order;
    });
    return list;
}

} // namespace wp
