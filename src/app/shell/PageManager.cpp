#include "app/shell/PageManager.h"

#include "app/shell/PanelHost.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>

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
    const QJsonObject colour = group({ "colourwheel", "colour" }, 330);
    const QJsonObject brushes = group({ "brushes", "toolproperties" }, 500);
    const QJsonObject onion = group({ "onionskin" }, 260, true);
    const QJsonObject timeline = area({ group({ "timeline" }, 900) }, 176);
    auto title = [](const char *text) { return QCoreApplication::translate("wp::Pages", text); };
    // Few panels, and the canvas as large as possible: everything else is one
    // click away in the bar above the canvas.
    return {
        { "draw", title(QT_TRANSLATE_NOOP("wp::Pages", "Draw")),
            { { "right", area({ colour, brushes, onion }, 262) }, { "bottom", timeline } } },
        { "animate", title(QT_TRANSLATE_NOOP("wp::Pages", "Animate")),
            { { "right",
                  area({ group({ "colourwheel", "colour" }, 330, true),
                           group({ "layers", "layerproperties" }, 420), group({ "onionskin" }, 300) },
                      262) },
                { "bottom", area({ group({ "timeline" }, 900) }, 300) } } },
        { "timesheet", title(QT_TRANSLATE_NOOP("wp::Pages", "Timesheet")),
            { { "left", area({ group({ "timesheet" }, 900) }, 520) },
                { "right", area({ colour, brushes }, 262) } } },
        { "paint", title(QT_TRANSLATE_NOOP("wp::Pages", "Paint")),
            { { "right", area({ colour, brushes, group({ "layers", "reference" }, 300) }, 262) } } },
        { "composite", title(QT_TRANSLATE_NOOP("wp::Pages", "Composite")),
            { { "right",
                  area({ group({ "effects", "layerproperties", "camera" }, 520),
                           group({ "layers" }, 320) },
                      300) },
                { "bottom", timeline } } },
        { "export", title(QT_TRANSLATE_NOOP("wp::Pages", "Export")),
            { { "right", area({ group({ "layerproperties", "camera" }, 500) }, 262) },
                { "bottom", timeline } } },
    };
}

PageManager::PageManager(PanelHost *host, QSettings *storage, QObject *parent)
    : QObject(parent)
    , m_host(host)
    , m_storage(storage)
    , m_pages(builtinPages())
{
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
    // "layout" is new: what older versions saved here describes Qt docks.
    return QStringLiteral("pages/%1/layout").arg(id);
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
    if (page(m_current))
        m_storage->setValue(key(m_current),
            QJsonDocument(m_host->layout()).toJson(QJsonDocument::Compact));
}

void PageManager::switchTo(const QString &id)
{
    if (!page(id) || id == m_current)
        return;
    saveCurrent();
    activate(id);
}

void PageManager::activate(const QString &id)
{
    const PageDef *def = page(id);
    if (!def)
        def = page(defaultPageId());
    m_previewing = false;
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
        m_host->applyLayout(def->layout);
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
    return saved.isEmpty() ? def->layout : saved;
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
