#include "agent/ViewOps.h"

#include "app/MainWindow.h"
#include "agent/Output.h"
#include "core/Document.h"
#include "panels/layers/BlendChoice.h"
#include "panels/library/LibraryOps.h"
#include "panels/reference/ReferencePanel.h"
#include "panels/timeline/TimelinePanel.h"
#include "tools/ModifierKeys.h"
#include "tools/ToolManager.h"

#include <QDir>
#include <QFileInfo>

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

    // reference add NAME... | next | prev | show N | remove | list
    Reply reference(const AppContext &ctx, const QString &line)
    {
        const Reply usage { QStringLiteral("reference add NAME (a file or folder of the files folder or the library) | "
                                           "next | prev | show N | remove | list"), true };
        auto *window = qobject_cast<MainWindow *>(ctx.window);
        if (window)
            window->showPanel(QStringLiteral("reference"));
        auto *panel = ctx.window ? ctx.window->findChild<ReferencePanel *>() : nullptr;
        if (!panel)
            return { QStringLiteral("there is no reference panel"), true };
        const QString what = line.section(QLatin1Char(' '), 1, 1);
        const QString rest = line.section(QLatin1Char(' '), 2).trimmed();
        if (what == QLatin1String("add") && !rest.isEmpty()) {
            // Only from the two folders a client may name.
            const QString clean = QDir::cleanPath(rest);
            if (QDir::isAbsolutePath(clean) || clean.startsWith(QLatin1String("..")))
                return usage;
            for (const QString &root : { filesFolder(), library::ensureLibraryFolder() })
                if (const QString file = QDir(root).filePath(clean); !root.isEmpty() && QFileInfo::exists(file)) {
                    const int n = panel->addFiles({ file });
                    return { QStringLiteral("ok %1 added, %2 in the list").arg(n).arg(panel->count()), false };
                }
            return { QStringLiteral("no picture or folder \"%1\"").arg(rest.left(80)), true };
        }
        bool ok = false;
        const int n = rest.toInt(&ok);
        if (what == QLatin1String("next") || what == QLatin1String("prev")) {
            panel->step(what == QLatin1String("next") ? 1 : -1);
        } else if (what == QLatin1String("show") && ok && n >= 1 && n <= panel->count()) {
            panel->showPicture(n - 1);
        } else if (what == QLatin1String("remove")) {
            panel->closeCurrent();
        } else if (what == QLatin1String("list")) {
            QStringList rows;
            for (int i = 0; i < panel->count() && i < 200; ++i)
                rows << QStringLiteral("%1%2 %3").arg(i + 1).arg(i == panel->current() ? QStringLiteral("*") : QString(),
                    QFileInfo(panel->path(i)).fileName());
            return { rows.isEmpty() ? QStringLiteral("none") : rows.join(QLatin1Char('\n')), false };
        } else {
            return usage;
        }
        return { QStringLiteral("ok %1 of %2").arg(panel->current() + 1).arg(panel->count()), false };
    }

    // modifiers [TOOL] | modifiers TOOL shift|ctrl|alt|space ACTION|default
    Reply modifiers(const AppContext &ctx, const QStringList &w)
    {
        const Reply usage { QStringLiteral("modifiers [TOOL] | modifiers TOOL shift|ctrl|alt|space ACTION|default"), true };
        if (!ctx.tools)
            return { QStringLiteral("there are no tools here"), true };
        const Tool *tool = w.size() > 1 ? ctx.tools->tool(w[1]) : ctx.tools->currentTool();
        if (!tool || w.size() == 3 || w.size() > 4)
            return usage;
        if (w.size() < 4) {
            QStringList rows { tool->id() };
            for (int k = 0; k < modkeys::kKeys; ++k)
                rows << modkeys::keyId(modkeys::Key(k)) + QLatin1Char(' ')
                        + modkeys::action(tool->id(), modkeys::Key(k));
            rows << QStringLiteral("actions: ") + modkeys::actions(tool).join(QLatin1Char(' '));
            return { rows.join(QLatin1Char('\n')), false };
        }
        for (int k = 0; k < modkeys::kKeys; ++k)
            if (modkeys::keyId(modkeys::Key(k)) == w[2]) {
                const bool back = w[3] == QLatin1String("default");
                if (!back && !modkeys::actions(tool).contains(w[3]))
                    return { QStringLiteral("one of: ") + modkeys::actions(tool).join(QLatin1Char(' ')), true };
                modkeys::setAction(tool->id(), modkeys::Key(k), back ? QString() : w[3]);
                return { QStringLiteral("ok"), false };
            }
        return usage;
    }

    // flags lock | unlock
    Reply flagLock(const AppContext &ctx, const QStringList &w)
    {
        if (w.size() != 2 || (w[1] != QLatin1String("lock") && w[1] != QLatin1String("unlock")))
            return { QStringLiteral("flags lock | flags unlock"), true };
        ctx.doc->setFlagsLocked(w[1] == QLatin1String("lock"));
        return { QStringLiteral("ok"), false };
    }

    // blendfav [NAME on|off]: the blend modes kept at the top of the list.
    Reply favouriteBlends(const QStringList &w)
    {
        const auto plain = [](const QString &name) { return name.toLower().remove(QLatin1Char(' ')); };
        if (w.size() == 1) {
            QStringList out;
            for (const BlendMode m : BlendChoice::favourites())
                out << plain(blendModeName(m));
            return { out.isEmpty() ? QStringLiteral("none") : out.join(QLatin1Char(' ')), false };
        }
        const QStringList names = blendModeNames();
        for (int i = 0; w.size() == 3 && i < names.size(); ++i)
            if (plain(names[i]) == w[1].toLower() && (w[2] == QLatin1String("on") || w[2] == QLatin1String("off"))) {
                BlendChoice::setFavourite(BlendMode(i), w[2] == QLatin1String("on"));
                return { QStringLiteral("ok"), false };
            }
        return { QStringLiteral("blendfav [NAME on|off]"), true };
    }

} // namespace

std::optional<Reply> viewOperation(const AppContext &ctx, const QString &line)
{
    const QStringList w = line.simplified().split(QLatin1Char(' '));
    if (w.value(0) == QLatin1String("timeline"))
        return timeline(ctx, w);
    if (w.value(0) == QLatin1String("flags"))
        return flagLock(ctx, w);
    if (w.value(0) == QLatin1String("blendfav"))
        return favouriteBlends(w);
    if (w.value(0) == QLatin1String("modifiers"))
        return modifiers(ctx, w);
    if (w.value(0) == QLatin1String("reference"))
        return reference(ctx, line.simplified());
    return {};
}

} // namespace wp::agent
