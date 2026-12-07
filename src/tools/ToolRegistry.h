#pragma once

#include <QVector>

#include <functional>

namespace wp {

class Tool;

// Tools register a factory at static-initialisation time:
//   WP_REGISTER_TOOL(BrushTool)
class ToolRegistry {
public:
    using Factory = std::function<Tool *()>;
    static bool add(Factory factory);
    static const QVector<Factory> &factories();
};

} // namespace wp

#define WP_TOOL_CONCAT_INNER(a, b) a##b
#define WP_TOOL_CONCAT(a, b) WP_TOOL_CONCAT_INNER(a, b)
#define WP_REGISTER_TOOL(ClassName)                                                                \
    namespace {                                                                                    \
        [[maybe_unused]] const bool WP_TOOL_CONCAT(wpToolRegistered_, ClassName)                   \
            = ::wp::ToolRegistry::add([]() -> ::wp::Tool * { return new ClassName(); });           \
    }
