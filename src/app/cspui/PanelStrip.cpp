#include "app/cspui/PanelStrip.h"

#include "app/Theme.h"
#include "panels/PanelRegistry.h"

#include <QCoreApplication>
#include <QDockWidget>
#include <QFile>
#include <QMainWindow>
#include <QSettings>
#include <QToolButton>

#include <utility>

namespace wp {

namespace {

    QString iconNameFor(const QString &id)
    {
        static const QHash<QString, QString> alias {
            { "onionskin", "onion" },
            { "layerproperties", "properties" },
            { "toolproperties", "tool" },
            { "timesheet", "timeline" },
            { "xsheet", "timeline" },
            { "functions", "effects" },
            { "substitutions", "library" },
            { "colourModel", "colourmodel" },
        };
        const QString base = alias.value(id, id);
        const QString name = QStringLiteral("cspui/panel-") + base;
        return QFile::exists(QStringLiteral(":/icons/%1.svg").arg(name))
            ? name
            : QStringLiteral("cspui/panel-generic");
    }

} // namespace

PanelStrip::PanelStrip(QMainWindow *window, Qt::DockWidgetArea side,
    const QHash<QString, QDockWidget *> *docks, QSettings *settings, QWidget *parent)
    : QToolBar(parent ? parent : window)
    , m_window(window)
    , m_side(side)
    , m_settings(settings)
{
    if (docks)
        for (auto it = docks->cbegin(); it != docks->cend(); ++it)
            if (it.value())
                m_docks.insert(it.key(), it.value());

    const bool right = side == Qt::RightDockWidgetArea;
    setObjectName(right ? QStringLiteral("panelStripRight") : QStringLiteral("panelStripLeft"));
    setWindowTitle(right ? tr("Right panels") : tr("Left panels"));
    setMovable(false);
    setFloatable(false);
    setIconSize(QSize(20, 20));
    setOrientation(Qt::Vertical);
    setContextMenuPolicy(Qt::PreventContextMenu);

    m_collapse = new QToolButton(this);
    m_collapse->setAutoRaise(true);
    m_collapse->setFixedSize(32, 26);
    m_collapse->setCheckable(true);
    connect(m_collapse, &QToolButton::clicked, this, [this]() { setCollapsed(!m_collapsed); });
    addWidget(m_collapse);
    addSeparator();

    for (const PanelInfo &info : PanelRegistry::panels()) {
        if (info.area != side || !m_docks.contains(info.id))
            continue;
        m_ids << info.id;
        auto *b = new QToolButton(this);
        b->setAutoRaise(true);
        b->setCheckable(true);
        b->setFixedSize(32, 32);
        b->setToolTip(QCoreApplication::translate("wp::Panels", info.title));
        const QString id = info.id;
        connect(b, &QToolButton::clicked, this, [this, id]() { togglePanel(id); });
        m_buttons.insert(id, b);
        addWidget(b);
        connect(dock(id), &QDockWidget::visibilityChanged, this, [this](bool) { syncButtons(); });
    }
    refreshIcons();
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this,
        &PanelStrip::refreshIcons);
    syncButtons();
}

PanelStrip::~PanelStrip()
{
    // Our buttons die in ~QWidget, before ~QObject drops the connections:
    // ignore any dock visibility change that arrives in between.
    m_busy = true;
    for (const QPointer<QDockWidget> &d : std::as_const(m_docks))
        if (d)
            disconnect(d, nullptr, this, nullptr);
}

bool PanelStrip::dockShown(const QString &id) const
{
    QDockWidget *d = dock(id);
    if (!d || d->isHidden())
        return false;
    return m_window ? d->isVisibleTo(m_window) : d->isVisible();
}

void PanelStrip::refreshIcons()
{
    const bool right = m_side == Qt::RightDockWidgetArea;
    m_collapse->setIcon(icon(right ? (m_collapsed ? QStringLiteral("cspui/chevron-left")
                                                  : QStringLiteral("cspui/collapse-right"))
                                   : (m_collapsed ? QStringLiteral("cspui/chevron-right")
                                                  : QStringLiteral("cspui/collapse-left"))));
    for (auto it = m_buttons.cbegin(); it != m_buttons.cend(); ++it)
        it.value()->setIcon(icon(iconNameFor(it.key())));
    const ThemeColors &c = Theme::colors();
    setStyleSheet(QStringLiteral("QToolBar { background: %1; border: none; padding: 4px 2px; "
                                 "spacing: 3px; border-%2: 1px solid %3; }"
                                 "QToolButton { border: none; border-radius: 5px; padding: 0; }"
                                 "QToolButton:hover { background: %4; }"
                                 "QToolButton:checked { background: %5; }")
                      .arg(c.window.name(), m_side == Qt::RightDockWidgetArea ? "left" : "right",
                          c.border.name(), c.panelAlt.name(), c.panel.name()));
}

void PanelStrip::syncButtons()
{
    if (m_busy)
        return;
    bool any = false;
    for (const QString &id : m_ids) {
        const bool shown = dockShown(id);
        any = any || shown;
        if (QToolButton *b = m_buttons.value(id))
            b->setChecked(shown);
    }
    if (any && m_collapsed) {
        // A panel was opened by other means (menu, page change): not collapsed any more.
        m_collapsed = false;
        m_stash.clear();
        save();
    }
    m_collapse->setChecked(m_collapsed);
    m_collapse->setToolTip(m_collapsed ? tr("Expand the panels") : tr("Collapse the panels to the strip"));
    refreshIcons();
}

void PanelStrip::togglePanel(const QString &id)
{
    QDockWidget *d = dock(id);
    if (!d)
        return;
    if (dockShown(id)) {
        d->hide();
    } else {
        d->show();
        d->raise();
    }
    syncButtons();
}

void PanelStrip::setCollapsed(bool collapsed)
{
    if (collapsed == m_collapsed)
        return;
    m_busy = true;
    if (collapsed) {
        m_stash.clear();
        for (const QString &id : m_ids)
            if (dockShown(id))
                m_stash << id;
        // Hiding the current tab of a tabified group reveals a sibling tab: keep hiding until
        // nothing is shown (bounded by the number of docks). Only the docks that were open
        // before are remembered.
        for (int pass = 0; pass <= m_ids.size(); ++pass) {
            bool hidAny = false;
            for (const QString &id : m_ids)
                if (dockShown(id)) {
                    dock(id)->hide();
                    hidAny = true;
                }
            if (!hidAny)
                break;
        }
        m_collapsed = true;
    } else {
        m_collapsed = false;
        for (const QString &id : m_stash)
            if (QDockWidget *d = dock(id)) {
                d->show();
                d->raise();
            }
        m_stash.clear();
    }
    m_busy = false;
    save();
    syncButtons();
}

void PanelStrip::save()
{
    if (!m_settings)
        return;
    const QString key = m_side == Qt::RightDockWidgetArea ? QStringLiteral("cspui/right")
                                                          : QStringLiteral("cspui/left");
    m_settings->setValue(key + QStringLiteral("/collapsed"), m_collapsed);
    m_settings->setValue(key + QStringLiteral("/stash"), m_stash);
}

void PanelStrip::restoreCollapsed()
{
    if (!m_settings)
        return;
    const QString key = m_side == Qt::RightDockWidgetArea ? QStringLiteral("cspui/right")
                                                          : QStringLiteral("cspui/left");
    if (!m_settings->value(key + QStringLiteral("/collapsed"), false).toBool())
        return;
    const QStringList stash = m_settings->value(key + QStringLiteral("/stash")).toStringList();
    m_busy = true;
    for (const QString &id : m_ids)
        if (QDockWidget *d = dock(id))
            d->hide();
    m_busy = false;
    m_collapsed = true;
    m_stash = stash;
    syncButtons();
}

} // namespace wp
