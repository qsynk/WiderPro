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
    const QJsonObject saved
        = QJsonDocument::fromJson(m_storage->value(key(def->id)).toByteArray()).object();
    m_host->applyLayout(saved.isEmpty() ? def->layout : saved);
    m_current = def->id;
    m_storage->setValue(QLatin1String(kCurrentKey), m_current);
    emit pageChanged(m_current);
}

void PageManager::resetPage(const QString &id)
{
    const PageDef *def = page(id);
    if (!def)
        return;
    m_storage->remove(QStringLiteral("pages/%1").arg(id));
    if (id == m_current) {
        m_host->applyLayout(def->layout);
        emit pageChanged(m_current);
    }
}

} // namespace wp
