#include "app/shell/Roles.h"

#include "app/CommandRegistry.h"
#include "app/MainWindow.h"

#include <QCoreApplication>
#include <QJsonArray>

namespace wp::roles {

namespace {

    QJsonObject group(const QStringList &ids, int size, bool folded = false)
    {
        QJsonObject o { { "ids", QJsonArray::fromStringList(ids) }, { "current", ids.value(0) }, { "size", size } };
        if (folded)
            o["folded"] = true;
        return o;
    }

    QJsonObject area(const QJsonArray &groups, int size) { return { { "groups", groups }, { "size", size } }; }

} // namespace

bool isRole(const QString &pageId) { return pageId.startsWith(QLatin1String("role-")); }

QStringList toolSlots(const QString &pageId)
{
    if (pageId == QLatin1String("role-key"))
        return { "move", "camera", "select", "eraser", "brush", "shapes", "warp", "ruler", "text", "space",
            "view" };
    if (pageId == QLatin1String("role-inbetween"))
        return { "move", "select", "eraser", "brush", "shapes", "lines", "view" };
    if (pageId == QLatin1String("role-paint"))
        return { "select", "eraser", "brush", "fill", "dropper", "view" };
    if (pageId == QLatin1String("role-effects"))
        return { "move", "camera", "select", "space", "view" };
    return {};
}

QVector<PageDef> pages()
{
    const auto title = [](const char *text) { return QCoreApplication::translate("wp::Pages", text); };
    const QJsonObject timeline = area({ group({ "timeline" }, 900) }, 300);
    return {
        { "role-key", title(QT_TRANSLATE_NOOP("wp::Pages", "Role: Key Animation")),
            { { "right", area({ group({ "colourwheel", "colour" }, 300, true),
                               group({ "layers", "layerproperties" }, 440),
                               group({ "brushes", "toolproperties", "reference" }, 340) },
                               262) },
                { "bottom", timeline } } },
        { "role-inbetween", title(QT_TRANSLATE_NOOP("wp::Pages", "Role: In-between")),
            { { "right", area({ group({ "onionskin" }, 380), group({ "layers", "layerproperties" }, 380),
                               group({ "brushes", "toolproperties" }, 300) },
                               262) },
                { "bottom", timeline } } },
        { "role-paint", title(QT_TRANSLATE_NOOP("wp::Pages", "Role: Painting")),
            { { "right", area({ group({ "colour", "colourwheel", "colourModel" }, 460),
                               group({ "toolproperties", "cleancheck" }, 320),
                               group({ "layers" }, 300) },
                               262) },
                { "bottom", area({ group({ "timeline" }, 900) }, 176) } } },
        { "role-effects", title(QT_TRANSLATE_NOOP("wp::Pages", "Role: Effects")),
            { { "right", area({ group({ "effects", "nodesettings", "camera" }, 460),
                               group({ "layers", "layerproperties" }, 440) },
                               300) },
                { "bottom", area({ group({ "timeline", "nodes" }, 900) }, 300) } } },
    };
}

namespace {

    void show(const AppContext &c, const char *id)
    {
        if (auto *window = qobject_cast<MainWindow *>(c.window))
            window->switchPage(QLatin1String(id));
    }

} // namespace

WP_REGISTER_COMMAND({ "shell.page.role-key", QT_TRANSLATE_NOOP("wp::Commands", "Key Animation View"),
    "Window/Pages", 120, {}, [](const AppContext &c) { show(c, "role-key"); } })
WP_REGISTER_COMMAND({ "shell.page.role-inbetween", QT_TRANSLATE_NOOP("wp::Commands", "In-between View"),
    "Window/Pages", 121, {}, [](const AppContext &c) { show(c, "role-inbetween"); } })
WP_REGISTER_COMMAND({ "shell.page.role-paint", QT_TRANSLATE_NOOP("wp::Commands", "Painting View"),
    "Window/Pages", 122, {}, [](const AppContext &c) { show(c, "role-paint"); } })
WP_REGISTER_COMMAND({ "shell.page.role-effects", QT_TRANSLATE_NOOP("wp::Commands", "Effects View"),
    "Window/Pages", 123, {}, [](const AppContext &c) { show(c, "role-effects"); } })

} // namespace wp::roles
