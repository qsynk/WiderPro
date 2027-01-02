#include "app/shell/PageManager.h"
#include "app/shell/Roles.h"

#include "app/shell/PanelHost.h"
#include "widgets/kit/Kit.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>

#include <algorithm>

namespace wp {

namespace {
    const char *const kCurrentKey = "pages/current";

    QJsonObject group(const QStringList &ids, int size, bool folded = false)
    {
        QJsonObject o { { "ids", QJsonArray::fromStringList(ids) }, { "current", ids.value(0) },
            { "size", size } };
        if (folded)
            o["folded"] = true;
        return o;
    }

    QJsonObject area(const QJsonArray &groups, int size)
    {
        return { { "groups", groups }, { "size", size } };
    }

} // namespace

QVector<PageDef> PageManager::builtinPages()
{
    const QJsonObject colour = group({ "colourwheel", "colour" }, 300);
    const QJsonObject brushes = group({ "brushes", "toolproperties" }, 500);
    const QJsonObject onion = group({ "onionskin" }, 260, true);
    const QJsonObject timeline = area({ group({ "timeline" }, 900) }, 176);
    auto title = [](const char *text) { return QCoreApplication::translate("wp::Pages", text); };
    const QJsonObject pagesGroup = group({ "pages" }, 900);
    // Few panels, and the canvas as large as possible: everything else is one
    // click away in the bar above the canvas. A drawing has no timeline.
    return {
        { "draw", title(QT_TRANSLATE_NOOP("wp::Pages", "Draw")),
            { { "right", area({ colour, group({ "brushes", "toolproperties" }, 380),
                               group({ "layers", "layerproperties" }, 460) },
                               262) } } },
        { "animate", title(QT_TRANSLATE_NOOP("wp::Pages", "Animate")),
            { { "right",
                  area({ group({ "colourwheel", "colour" }, 330, true),
                           group({ "layers", "layerproperties" }, 420),
                           group({ "brushes", "onionskin", "toolproperties" }, 300) },
                      262) },
                { "bottom", area({ group({ "timeline" }, 900) }, 300) } } },
        { "timesheet", title(QT_TRANSLATE_NOOP("wp::Pages", "Timesheet")),
            { { "left", area({ group({ "timesheet" }, 900) }, 560) },
                { "right", area({ colour, brushes }, 262) } } },
        { "paint", title(QT_TRANSLATE_NOOP("wp::Pages", "Paint")),
            { { "right", area({ group({ "colourwheel", "colour" }, 280),
                               group({ "brushes", "toolproperties" }, 360),
                               group({ "layers", "reference" }, 460) },
                               262) } } },
        { "composite", title(QT_TRANSLATE_NOOP("wp::Pages", "Compositing")),
            { { "right",
                  area({ group({ "nodesettings", "effects", "layerproperties", "camera" }, 420),
                           group({ "layers" }, 440) },
                      300) },
                { "bottom", area({ group({ "nodes", "timeline" }, 900) }, 340) } } },
        { "export", title(QT_TRANSLATE_NOOP("wp::Pages", "Export")),
            { { "right", area({ group({ "layerproperties", "camera" }, 500) }, 262) },
                { "bottom", timeline } } },
        // A long strip: its parts and the view of the whole at the left.
        { "webtoon", title(QT_TRANSLATE_NOOP("wp::Pages", "Webtoon")),
            { { "left", area({ pagesGroup, group({ "navigator" }, 420) }, 230) },
                { "right", area({ colour, group({ "brushes", "toolproperties" }, 380),
                               group({ "layers", "layerproperties" }, 460) },
                               262) } } },
        { "slides", title(QT_TRANSLATE_NOOP("wp::Pages", "Slides")),
            { { "left", area({ pagesGroup }, 230) },
                { "right", area({ colour, group({ "toolproperties", "brushes" }, 380),
                               group({ "layers", "layerproperties" }, 460) },
                               262) } } },
        // Shots as cards at the left, the open one on the canvas.
        { "storyboard", title(QT_TRANSLATE_NOOP("wp::Pages", "Storyboard")),
            { { "left", area({ group({ "storyboard" }, 900) }, 340) },
                { "right", area({ group({ "colourwheel", "colour" }, 280),
                               group({ "brushes", "toolproperties" }, 260),
                               group({ "layers", "layerproperties" }, 420) },
                               262) },
                { "bottom", timeline } } },
        // Working in 3D: its panel beside the canvas, the layers under it.
        { "space", title(QT_TRANSLATE_NOOP("wp::Pages", "3D")),
            { { "right", area({ group({ "space3d" }, 560),
                               group({ "layers", "layerproperties" }, 300),
                               group({ "colourwheel", "colour" }, 300, true) },
                               280) },
                { "bottom", timeline } } },
        // Everything at once, for who wants it all in one place.
        { "studio", title(QT_TRANSLATE_NOOP("wp::Pages", "Studio")),
            { { "left", area({ group({ "pages", "navigator" }, 420), group({ "onionskin" }, 380) }, 230) },
                { "right", area({ group({ "colourwheel", "colour" }, 280),
                               group({ "brushes", "toolproperties" }, 220),
                               group({ "layers", "layerproperties" }, 520),
                               group({ "space3d", "effects", "camera" }, 200, true) },
                               262) },
                { "bottom", area({ group({ "timeline" }, 900) }, 220) } } },
    };
}

PageManager::PageManager(PanelHost *host, QSettings *storage, QObject *parent)
    : QObject(parent)
    , m_host(host)
    , m_storage(storage)
    , m_pages(builtinPages())
{
    m_pages += roles::pages();
    const QJsonArray own
        = QJsonDocument::fromJson(m_storage->value(QStringLiteral("pages/own")).toByteArray())
              .array();
    for (const QJsonValue &v : own) {
        const QJsonObject o = v.toObject();
        if (isOwn(o.value("id").toString()))
            m_pages << PageDef { o.value("id").toString(), o.value("title").toString(),
                o.value("layout").toObject() };
    }
}

const PageDef *PageManager::page(const QString &id) const
{
    for (const PageDef &p : m_pages)
        if (p.id == id)
            return &p;
    return nullptr;
}

QString PageManager::key(const QString &id)
{
    // "layout" is new: what older versions saved here describes Qt docks. The
    // built-in workspaces for the kinds of project changed since, so what was
    // saved of the old ones (a drawing with a timeline) is not used.
    if (id == QLatin1String("draw") || id == QLatin1String("animate"))
        return QStringLiteral("pages/%1/layout2").arg(id);
    return QStringLiteral("pages/%1/layout").arg(id);
}

QString PageManager::pageFor(ProjectKind kind) const
{
    const QString picked = m_storage->value(QStringLiteral("pages/kind/") + projectKindId(kind)).toString();
    if (page(picked))
        return picked;
    switch (kind) {
    case ProjectKind::Animation:
        return QStringLiteral("animate");
    case ProjectKind::Webtoon:
        return QStringLiteral("webtoon");
    case ProjectKind::Slides:
        return QStringLiteral("slides");
    case ProjectKind::Illustration:
        break;
    }
    return defaultPageId();
}

QStringList PageManager::barredFor(const QString &id) const
{
    if (m_kindKnown && m_kind != ProjectKind::Animation && id != QLatin1String("studio"))
        return { QStringLiteral("timeline") };
    return {};
}

void PageManager::showKind(ProjectKind kind, bool save, const QString &asked)
{
    m_kind = kind;
    m_kindKnown = true;
    const QString id = page(asked) ? asked : pageFor(kind);
    if (save) {
        if (id == m_current && barredFor(id) == m_host->barred())
            return; // Already there, and it stays as the user has it
        saveCurrent();
    }
    activate(id);
}

QJsonObject PageManager::fitted(const QString &id, QJsonObject layout) const
{
    const QWidget *window = m_host->window();
    const double scale = kit::scale();
    const double width = window->width() / scale, height = window->height() / scale;
    if (window == m_host)
        return layout; // No window to fit into
    auto change = [&layout](const char *side, const char *what, const QJsonValue &value) {
        QJsonObject o = layout.value(QLatin1String(side)).toObject();
        if (o.isEmpty())
            return;
        o[QLatin1String(what)] = value;
        layout[QLatin1String(side)] = o;
    };
    // The canvas keeps its room: a lower timeline and a narrower column. The
    // layers stay where they are.
    if (height < 850)
        change("bottom", "size", kit::px(std::max(130.0, height * 0.17)));
    if (width < 1500)
        change("right", "size", kit::px(240));
    if (id == QLatin1String("webtoon") && width < 1500)
        change("left", "strip", true);
    if (id == QLatin1String("studio")) {
        if (width < 1700 || height < 850)
            change("left", "strip", true);
        if (height < 850) {
            change("bottom", "size", kit::px(130));
            // Brushes, effects and camera wait folded: the colour and the layers
            // can then be read.
            QJsonObject right = layout.value(QLatin1String("right")).toObject();
            QJsonArray groups = right.value(QLatin1String("groups")).toArray();
            if (groups.size() == 4) {
                for (const int i : { 1, 3 }) {
                    QJsonObject group = groups.at(i).toObject();
                    group[QLatin1String("folded")] = true;
                    groups.replace(i, group);
                }
                right[QLatin1String("groups")] = groups;
                layout[QLatin1String("right")] = right;
            }
        }
    }
    // Too low for the brush list beside colour and layers (a large interface
    // scale, or the storyboard with its timeline): it waits folded.
    if (height < 600 || (id == QLatin1String("storyboard") && height < 850)) {
        QJsonObject right = layout.value(QLatin1String("right")).toObject();
        QJsonArray groups = right.value(QLatin1String("groups")).toArray();
        for (int i = 0; i < groups.size(); ++i) {
            QJsonObject group = groups.at(i).toObject();
            if (group.value(QLatin1String("ids")).toArray().contains(QLatin1String("brushes"))) {
                group[QLatin1String("folded")] = true;
                groups.replace(i, group);
            }
        }
        if (!groups.isEmpty()) {
            right[QLatin1String("groups")] = groups;
            layout[QLatin1String("right")] = right;
        }
    }
    if (id == QLatin1String("slides") && width < 1500)
        change("left", "size", kit::px(width < 1330 ? 172 : 190));
    return layout;
}

QString PageManager::storedCurrentPage(const QSettings &storage)
{
    return storage.value(QLatin1String(kCurrentKey), defaultPageId()).toString();
}

bool PageManager::hasSavedLayout(const QString &id) const
{
    return m_storage->contains(key(id));
}

void PageManager::saveCurrent()
{
    endPreview();
    if (!page(m_current))
        return;
    QJsonObject layout = m_host->layout();
    // A timeline that is barred for now keeps its saved place.
    if (!m_host->barred().isEmpty()) {
        const QJsonValue bottom = layoutOf(m_current).value(QLatin1String("bottom"));
        if (bottom.isObject())
            layout[QLatin1String("bottom")] = bottom;
    }
    m_storage->setValue(key(m_current), QJsonDocument(layout).toJson(QJsonDocument::Compact));
}

void PageManager::switchTo(const QString &id)
{
    if (!page(id) || id == m_current)
        return;
    saveCurrent();
    activate(id);
    // Picked while a project of this kind was open: its kind opens here again.
    if (m_kindKnown)
        m_storage->setValue(QStringLiteral("pages/kind/") + projectKindId(m_kind), id);
}

void PageManager::activate(const QString &id)
{
    const PageDef *def = page(id);
    if (!def)
        def = page(defaultPageId());
    m_previewing = false;
    m_host->setBarred(barredFor(def->id));
    m_host->applyLayout(layoutOf(def->id));
    m_current = def->id;
    m_storage->setValue(QLatin1String(kCurrentKey), m_current);
    emit pageChanged(m_current);
}

void PageManager::resetPage(const QString &id)
{
    const PageDef *def = page(id);
    if (!def)
        return;
    endPreview();
    m_storage->remove(QStringLiteral("pages/%1").arg(id));
    if (id == m_current) {
        m_host->applyLayout(fitted(id, def->layout));
        emit pageChanged(m_current);
    }
}

QJsonObject PageManager::layoutOf(const QString &id) const
{
    const PageDef *def = page(id);
    if (!def)
        return {};
    const QJsonObject saved
        = QJsonDocument::fromJson(m_storage->value(key(id)).toByteArray()).object();
    return saved.isEmpty() ? fitted(id, def->layout) : saved;
}

void PageManager::storeOwn()
{
    QJsonArray own;
    for (const PageDef &p : std::as_const(m_pages))
        if (isOwn(p.id))
            own << QJsonObject { { "id", p.id }, { "title", p.title }, { "layout", p.layout } };
    m_storage->setValue(
        QStringLiteral("pages/own"), QJsonDocument(own).toJson(QJsonDocument::Compact));
    emit pagesChanged();
}

QString PageManager::insertOwn(const QString &title, const QJsonObject &layout)
{
    int n = 1;
    while (page(QStringLiteral("own-%1").arg(n)))
        ++n;
    const QString id = QStringLiteral("own-%1").arg(n);
    m_pages << PageDef { id, title.trimmed().isEmpty() ? tr("Workspace %1").arg(n) : title.trimmed(),
        layout };
    storeOwn();
    return id;
}

QString PageManager::addPage(const QString &title, const QString &from)
{
    endPreview();
    const QString id = insertOwn(title, from.isEmpty() ? m_host->layout() : layoutOf(from));
    switchTo(id);
    return id;
}

bool PageManager::renamePage(const QString &id, const QString &title)
{
    if (!isOwn(id) || title.trimmed().isEmpty())
        return false;
    for (PageDef &p : m_pages)
        if (p.id == id) {
            p.title = title.trimmed();
            storeOwn();
            if (id == m_current)
                emit pageChanged(id);
            return true;
        }
    return false;
}

bool PageManager::removePage(const QString &id)
{
    if (!isOwn(id) || !page(id))
        return false;
    endPreview();
    if (id == m_current)
        activate(defaultPageId()); // Nothing of the deleted one is saved
    m_pages.removeIf([&id](const PageDef &p) { return p.id == id; });
    m_storage->remove(QStringLiteral("pages/%1").arg(id));
    storeOwn();
    return true;
}

void PageManager::mirror()
{
    endPreview();
    QJsonObject layout = m_host->layout();
    const QJsonValue left = layout.take(QLatin1String("left"));
    const QJsonValue right = layout.take(QLatin1String("right"));
    if (right.isObject())
        layout.insert(QLatin1String("left"), right);
    if (left.isObject())
        layout.insert(QLatin1String("right"), left);
    m_host->applyLayout(layout);
}

QByteArray PageManager::exportPage(const QString &id) const
{
    const PageDef *def = page(id);
    if (!def)
        return {};
    const QJsonObject layout = id == m_current && !m_previewing ? m_host->layout() : layoutOf(id);
    return QJsonDocument(QJsonObject { { "widerproWorkspace", 1 }, { "title", def->title },
                             { "layout", layout } })
        .toJson();
}

QString PageManager::importPage(const QByteArray &data)
{
    const QJsonObject o = QJsonDocument::fromJson(data).object();
    const QJsonObject layout = o.value("layout").toObject();
    if (o.value("widerproWorkspace").toInt() != 1 || layout.isEmpty())
        return {};
    endPreview();
    const QString id = insertOwn(o.value("title").toString(), layout);
    switchTo(id);
    return id;
}

void PageManager::preview(const QString &id)
{
    if (!page(id) || id == m_current) {
        endPreview();
        return;
    }
    if (!m_previewing)
        m_beforePreview = m_host->layout();
    m_previewing = true;
    m_host->applyLayout(layoutOf(id));
}

void PageManager::endPreview()
{
    if (!m_previewing)
        return;
    m_previewing = false;
    m_host->applyLayout(m_beforePreview);
}

} // namespace wp
