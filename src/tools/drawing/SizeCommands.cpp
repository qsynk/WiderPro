// Drawing > Increase / Decrease Tool Size.

#include "app/CommandRegistry.h"
#include "tools/BrushTool.h"
#include "tools/ToolManager.h"
#include "tools/drawing/EraserTool.h"
#include "tools/drawing/PencilTool.h"

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

double stepSize(double size, int direction)
{
    const double step = std::max(1.0, std::round(size * 0.12));
    return std::clamp(size + direction * step, 0.5, 300.0);
}

void changeToolSize(const AppContext &ctx, int direction)
{
    if (!ctx.tools)
        return;
    Tool *tool = ctx.tools->currentTool();
    if (!tool)
        return;
    if (auto *b = qobject_cast<BrushTool *>(tool))
        b->settings().maxSize = stepSize(b->settings().maxSize, direction);
    else if (auto *p = qobject_cast<PencilTool *>(tool))
        p->settings().size = stepSize(p->settings().size, direction);
    else if (auto *e = qobject_cast<EraserTool *>(tool))
        e->settings().size = stepSize(e->settings().size, direction);
    else
        return;
    emit tool->optionsChanged();
    tool->requestRepaint();
}

} // namespace

WP_REGISTER_COMMAND({ "tools.sizeUp", QT_TRANSLATE_NOOP("wp::Commands", "Increase Tool Size"),
    "Drawing", 600, "Ctrl+]", [](const AppContext &ctx) { changeToolSize(ctx, +1); } })
WP_REGISTER_COMMAND({ "tools.sizeDown", QT_TRANSLATE_NOOP("wp::Commands", "Decrease Tool Size"),
    "Drawing", 610, "Ctrl+[", [](const AppContext &ctx) { changeToolSize(ctx, -1); } })

} // namespace wp
