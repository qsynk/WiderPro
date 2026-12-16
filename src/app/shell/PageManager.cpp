#include "app/shell/PageManager.h"

#include <QCoreApplication>
#include <QDockWidget>
#include <QMainWindow>
#include <QPointer>
#include <QSettings>
#include <QTimer>

#include <algorithm>

namespace wp {

namespace {
    const char *const kCurrentKey = "pages/current";

} // namespace

QVector<PageDef> PageManager::builtinPages()
{
    // Panel ids that do not exist (yet) are skipped when a page is applied.
    return {
        // Animators flip drawings all the time: Draw keeps the timeline.
        { QStringLiteral("draw"), QCoreApplication::translate("wp::Pages", "Draw"),
            { "brushes", "navigator", "toolproperties", "colour", "layers", "timeline" }, {} },
        { QStringLiteral("animate"), QCoreApplication::translate("wp::Pages", "Animate"),
            { "timeline", "onionskin", "substitutions" }, {} },
        { QStringLiteral("timesheet"), QCoreApplication::translate("wp::Pages", "Timesheet"),
            { "timesheet", "colour" }, { "timesheet" } },
        { QStringLiteral("paint"), QCoreApplication::translate("wp::Pages", "Paint"),
            { "brushes", "navigator", "colour", "reference", "layers" }, {} },
        { QStringLiteral("composite"), QCoreApplication::translate("wp::Pages", "Composite"),
            { "navigator", "layers", "effects", "layerproperties", "camera" }, {} },
        { QStringLiteral("export"), QCoreApplication::translate("wp::Pages", "Export"),
            { "timeline", "layerproperties" }, {} },
    };
}

PageManager::PageManager(QMainWindow *window, const QHash<QString, QDockWidget *> *docks,
    QSettings *storage, QObject *parent)
    : QObject(parent)
    , m_window(window)
    , m_docks(docks)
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

QString PageManager::key(const QString &id, const char *field) const
{
    return QStringLiteral("pages/%1/%2").arg(id, QLatin1String(field));
}

QString PageManager::storedCurrentPage(const QSettings &storage)
{
    return storage.value(QLatin1String(kCurrentKey), defaultPageId()).toString();
}

bool PageManager::hasSavedLayout(const QString &id) const
{
    return m_storage->contains(key(id, "state"));
}

QStringList PageManager::visiblePanels() const
{
    QStringList ids;
    for (auto it = m_docks->cbegin(); it != m_docks->cend(); ++it)
        if (!it.value()->isHidden())
            ids << it.key();
    ids.sort();
    return ids;
}

void PageManager::writeLayout(const QString &id)
{
    if (!page(id))
        return;
    m_storage->setValue(key(id, "state"), m_window->saveState());
    m_storage->setValue(key(id, "panels"), visiblePanels());
    QStringList known = m_docks->keys();
    known.sort();
    m_storage->setValue(key(id, "known"), known);
}

void PageManager::saveCurrent()
{
    if (!m_current.isEmpty())
        writeLayout(m_current);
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
    if (!def)
        return;
    if (hasSavedLayout(def->id))
        applySaved(*def);
    else
        applyDefault(*def);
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
        applyDefault(*def);
        emit pageChanged(m_current);
    }
}

void PageManager::applyDefault(const PageDef &def)
{
    if (!m_base.isEmpty())
        m_window->restoreState(m_base);
    for (auto it = m_docks->cbegin(); it != m_docks->cend(); ++it) {
        QDockWidget *dock = it.value();
        if (dock->isFloating())
            dock->setFloating(false);
        dock->setVisible(def.panels.contains(it.key()));
    }
    // Panels that live on the left (the vertical timesheet) are big.
    QList<QDockWidget *> left;
    for (const QString &id : def.leftPanels)
        if (QDockWidget *dock = m_docks->value(id)) {
            if (m_window->dockWidgetArea(dock) != Qt::LeftDockWidgetArea) {
                dock->setFloating(false);
                m_window->addDockWidget(Qt::LeftDockWidgetArea, dock);
            }
            dock->setVisible(true);
            left << dock;
        }
    if (!left.isEmpty()) {
        m_window->resizeDocks(left, QList<int>(left.size(), 520), Qt::Horizontal);
        // A dock just moved to an area is laid out later, which drops the
        // size asked for above: ask again once the layout has settled.
        QList<QPointer<QDockWidget>> docks(left.cbegin(), left.cend());
        QTimer::singleShot(0, m_window, [window = m_window, docks]() {
            QList<QDockWidget *> alive;
            for (const QPointer<QDockWidget> &d : docks)
                if (d && d->isVisible())
                    alive << d;
            if (!alive.isEmpty())
                window->resizeDocks(alive, QList<int>(alive.size(), 520), Qt::Horizontal);
        });
    }
    // First listed panel ends up on top of its tab group.
    for (int i = def.panels.size() - 1; i >= 0; --i)
        if (QDockWidget *dock = m_docks->value(def.panels.at(i)))
            dock->raise();
}

void PageManager::applySaved(const PageDef &def)
{
    m_window->restoreState(m_storage->value(key(def.id, "state")).toByteArray());
    const QStringList known = m_storage->value(key(def.id, "known")).toStringList();
    const QStringList panels = m_storage->value(key(def.id, "panels")).toStringList();
    for (auto it = m_docks->cbegin(); it != m_docks->cend(); ++it) {
        if (known.contains(it.key())) {
            // Visibility came with the saved state; make sure panels the
            // user had open are still open (tabbed groups).
            if (panels.contains(it.key()) && it.value()->isHidden())
                it.value()->setVisible(true);
        } else {
            // A panel registered after the layout was saved: follow the default.
            it.value()->setVisible(def.panels.contains(it.key()));
        }
    }
}

} // namespace wp
