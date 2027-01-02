#include "agent/ViewOps.h"

#include "app/MainWindow.h"
#include "core/Document.h"
#include "panels/timeline/TimelinePanel.h"

namespace wp::agent {

namespace {

    // timeline split [FRAME] [WIDTH] | timeline split off
    Reply timeline(const AppContext &ctx, const QStringList &w)
    {
        const Reply usage { QStringLiteral("timeline split [FRAME] [FRAMEWIDTH 6..40] | timeline split off"), true };
        if (w.value(1) != QLatin1String("split") || w.size() > 4)
            return usage;
        if (auto *window = qobject_cast<MainWindow *>(ctx.window))
            window->showPanel(QStringLiteral("timeline"));
        auto *panel = ctx.window ? ctx.window->findChild<TimelinePanel *>() : nullptr;
        if (!panel)
            return { QStringLiteral("there is no timeline"), true };
        if (w.value(2) == QLatin1String("off")) {
            panel->setSplit(false);
            return { QStringLiteral("ok"), false };
        }
        bool ok = true, fine = true;
        const int frame = w.size() > 2 ? w[2].toInt(&ok) : 0;
        const int width = w.size() > 3 ? w[3].toInt(&fine) : 0;
        if (!ok || !fine || (w.size() > 2 && (frame < 1 || frame > ctx.doc->scene().frameCount))
            || (w.size() > 3 && (width < 6 || width > 40)))
            return usage;
        panel->setSplit(true);
        if (width)
            panel->secondView()->setFrameWidth(width);
        if (frame)
            panel->secondView()->showFrom(frame - 1);
        return { QStringLiteral("ok"), false };
    }

} // namespace

std::optional<Reply> viewOperation(const AppContext &ctx, const QString &line)
{
    const QStringList w = line.simplified().split(QLatin1Char(' '));
    if (w.value(0) == QLatin1String("timeline"))
        return timeline(ctx, w);
    return {};
}

} // namespace wp::agent
