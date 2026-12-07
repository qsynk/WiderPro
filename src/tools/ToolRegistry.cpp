#include "tools/ToolRegistry.h"

namespace wp {

static QVector<ToolRegistry::Factory> &registry()
{
    static QVector<ToolRegistry::Factory> list;
    return list;
}

bool ToolRegistry::add(Factory factory)
{
    registry().push_back(std::move(factory));
    return true;
}

const QVector<ToolRegistry::Factory> &ToolRegistry::factories()
{
    return registry();
}

} // namespace wp
