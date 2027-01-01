#pragma once

#include "panels/PanelRegistry.h"

#include <QHash>
#include <QJsonObject>
#include <QPointer>
#include <QStringList>
#include <QVector>
#include <QWidget>

class QAction;
class QSplitter;
class QStackedWidget;

namespace wp {

class PanelHost;

namespace kit {
    class Card;
}

QString panelIconName(const QString &panelId);

// Panels that share one place: a row of tabs with the current panel below.
// A group can be folded down to its tabs.
class PanelGroup : public QWidget {
    Q_OBJECT

public:
    explicit PanelGroup(PanelHost *host);

    const QStringList &ids() const { return m_ids; }
    QString current() const { return m_current; }
    void insert(const QString &id, int index = -1);
    void remove(const QString &id);
    void setCurrent(const QString &id);
    bool isFolded() const { return m_folded; }
    void setFolded(bool folded);
    // The tabs are not needed for a single panel such as the timeline.
    void setHeaderHidden(bool hidden);
    QWidget *header() const { return m_header; }
    // Where a panel dropped at this place would go among the tabs, or -1.
    int tabIndexAt(const QPoint &global) const;
    QRect tabRect(int index) const; // In this widget

    QSize minimumSizeHint() const override;

signals:
    void changed();

private:
    friend class PanelTabs;
    void showMenu(const QString &id, const QPoint &global);
    void refresh();

    PanelHost *m_host;
    QStringList m_ids;
    QString m_current;
    bool m_folded = false;
    QWidget *m_header;
    QStackedWidget *m_stack;
};

// Holds the canvas in the middle and the panels around it: a column at each
// side, a row at the bottom, and floating windows. Panels are created when
// they are first shown. The arrangement is saved as JSON.
class PanelHost : public QWidget {
    Q_OBJECT
    friend class PanelGroup;

public:
    enum class Area { Left, Right, Bottom };

    PanelHost(const AppContext &ctx, QWidget *centre, QWidget *parent = nullptr);
    ~PanelHost() override;

    void add(const PanelInfo &info);
    QStringList ids() const { return m_order; }
    bool contains(const QString &id) const { return m_infos.contains(id); }
    QString title(const QString &id) const;
    // The panel itself; made now if it was never shown.
    QWidget *panel(const QString &id);
    bool isCreated(const QString &id) const { return m_panels.contains(id); }

    // Has a place on screen (perhaps behind another tab).
    bool isOpen(const QString &id) const;
    // Can be seen: open, the current tab, not folded, its column not hidden.
    bool isShown(const QString &id) const;
    // Panels that have no place for now: they close, cannot be opened and are
    // left out of layouts. Used for the timeline of what does not move.
    void setBarred(const QStringList &ids);
    const QStringList &barred() const { return m_barred; }
    // Opens the panel where it was last, and brings it to the front.
    void open(const QString &id);
    void close(const QString &id);
    // Shown panels close, others open.
    void toggle(const QString &id);
    QAction *toggleAction(const QString &id) const { return m_actions.value(id); }

    void moveTo(const QString &id, Area area, int groupIndex = -1);
    void moveToGroup(const QString &id, PanelGroup *group, int tab = -1);
    void floatPanel(const QString &id, const QRect &geometry = {});
    PanelGroup *groupOf(const QString &id) const;
    QVector<PanelGroup *> groups(Area area) const;
    bool isFloating(const QString &id) const;

    // Hides a column with all its panels without closing them.
    void setAreaHidden(Area area, bool hidden);
    bool isAreaHidden(Area area) const { return m_hidden[int(area)]; }
    // Canvas only: hides every panel and brings the same ones back.
    void setPanelsHidden(bool hidden);
    bool panelsHidden() const { return m_allHidden; }

    // A side column as a narrow strip of icons; a click on one opens that
    // panel as a card beside it.
    void setColumnCollapsed(Area area, bool collapsed);
    bool isColumnCollapsed(Area area) const { return m_collapsed[int(area)]; }
    QString cardPanel() const { return m_cardId; } // Empty: no card
    void openCard(const QString &id);
    void closeCard();

    // {"right": [[ids], {"ids": [...], "folded": true}, ...], "bottom": ..., "left": ...}
    void applyLayout(const QJsonObject &layout);
    QJsonObject layout() const;

    // During the drag of a tab.
    void dragMoved(const QString &id, const QPoint &global);
    void dragDropped(const QString &id, const QPoint &global);
    void dragCancelled();

signals:
    void changed(); // Something was opened, closed, moved or folded

private:
    struct Drop {
        enum class Kind { None, Tab, Between, Side, Float } kind = Kind::None;
        PanelGroup *group = nullptr;
        int index = 0;
        Area area = Area::Right;
        QRect mark; // In this widget
    };
    Drop dropAt(const QString &id, const QPoint &global) const;
    PanelGroup *newGroup(Area area, int index = -1);
    PanelGroup *newFloatingGroup(const QRect &geometry);
    void removeEmpty();
    void refresh();
    void refreshStrips();
    void giveRoom(PanelGroup *group);
    bool sideOf(const PanelGroup *group, Area *area) const;
    void scheduleRefresh();
    QSplitter *splitter(Area area) const { return m_areas[int(area)]; }

    AppContext m_ctx;
    QHash<QString, PanelInfo> m_infos;
    QStringList m_order;
    QStringList m_barred;
    QHash<QString, QPointer<QWidget>> m_panels;
    QHash<QString, QAction *> m_actions;
    QHash<QString, Area> m_lastArea;
    QSplitter *m_outer; // Middle above, bottom row below
    QSplitter *m_middle; // Left column, centre, right column
    QSplitter *m_areas[3] {};
    QVector<QPointer<QWidget>> m_floating; // Windows with one group each
    QWidget *m_mark = nullptr;
    bool m_hidden[3] {};
    bool m_collapsed[3] {};
    int m_columnWidth[3] {}; // Of a collapsed column, to bring it back
    QWidget *m_strips[2] {}; // Left and right
    QStringList m_stripIds[2];
    QPointer<kit::Card> m_card;
    QString m_cardId;
    QHash<QString, QRect> m_floatPlaces; // Where closed floating panels were
    bool m_allHidden = false;
    bool m_refreshPending = false;
};

} // namespace wp
