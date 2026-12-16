#pragma once

#include <QDockWidget>
#include <QHash>
#include <QMainWindow>
#include <QPointer>
#include <QStringList>
#include <QToolBar>
#include <Qt>

class QSettings;
class QToolButton;

namespace wp {

// Clip Studio style icon strip at the window edge: one button per dock panel
// registered for that side. Clicking a button shows or hides its panel; the
// chevron at the top collapses every panel of the side to the strip (and
// brings them back). Lives in the main window's tool bar area, outside the
// docks, and is saved with the window state.
class PanelStrip : public QToolBar {
    Q_OBJECT

public:
    PanelStrip(QMainWindow *window, Qt::DockWidgetArea side,
        const QHash<QString, QDockWidget *> *docks, QSettings *settings, QWidget *parent = nullptr);
    ~PanelStrip() override;

    Qt::DockWidgetArea side() const { return m_side; }
    QStringList panelIds() const { return m_ids; }
    QToolButton *buttonFor(const QString &id) const { return m_buttons.value(id); }
    QToolButton *collapseButton() const { return m_collapse; }
    bool isCollapsed() const { return m_collapsed; }
    bool hasPanels() const { return !m_ids.isEmpty(); }

    void togglePanel(const QString &id);
    void setCollapsed(bool collapsed);
    // Re-applies the collapsed state saved last session (call after the page
    // layout was restored).
    void restoreCollapsed();

private:
    void syncButtons();
    void refreshIcons();
    void save();
    bool dockShown(const QString &id) const;
    QDockWidget *dock(const QString &id) const { return m_docks.value(id); }

    // Weak pointers: the strip, the window and the docks are torn down in an
    // order we do not control, and docks report visibility changes while the
    // window closes. The dock hash passed in is copied, never kept.
    QPointer<QMainWindow> m_window;
    Qt::DockWidgetArea m_side;
    QHash<QString, QPointer<QDockWidget>> m_docks;
    QSettings *m_settings;
    QStringList m_ids;
    QHash<QString, QToolButton *> m_buttons;
    QToolButton *m_collapse = nullptr;
    bool m_collapsed = false;
    QStringList m_stash; // Panels that were open when collapsing
    bool m_busy = false;
};

} // namespace wp
