#pragma once

#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QVector>

#include <functional>

class QBoxLayout;
class QMenu;
class QWidget;

namespace wp {

class ToolManager;

// Lets the user arrange a bar of buttons: hide, show and drag the built-in
// ones, and add commands, brushes and brush groups. In "Customise" mode a click
// hides or shows a button and a drag moves it. What was arranged is saved under
// "interface/<name>/".
class BarCustomiser : public QObject {
    Q_OBJECT

public:
    BarCustomiser(const QString &name, QWidget *bar, QBoxLayout *layout, ToolManager *tools);

    // The built-in items, in their usual order. They must sit next to each
    // other in the layout.
    void addItem(const QString &id, QWidget *widget);
    void load(); // Applies what was saved
    // Each kind of project arranges the bar for itself: `unfit` are the items
    // hidden there until the user shows them.
    void setProfile(const QString &profile, const QStringList &unfit);

    void setEditing(bool on);
    bool editing() const { return m_editing; }
    QStringList shownIds() const; // In order, without the hidden ones
    void setHidden(const QString &id, bool hidden);
    void move(const QString &id, int to); // Position among all items
    // "cmd:<command>", "brush:<preset>" or "group:<brush group>".
    bool add(const QString &id);
    void remove(const QString &id); // Added items only
    void reset();

    void fillAddMenu(QMenu *menu);
    QMenu *buttonMenu(const QString &id); // The right-click menu; "" for the bar

signals:
    void changed();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct Item {
        QString id;
        QPointer<QWidget> widget;
        bool added = false;
        bool hidden = false;
    };
    int indexOf(const QString &id) const;
    int indexOf(const QObject *widget) const;
    QWidget *makeButton(const QString &id);
    void watch(QWidget *widget);
    void apply(); // Puts the widgets into the layout as listed
    void save();
    QString nameOf(const Item &item) const;
    QString commandOf(const Item &item) const;
    QString key(const char *what) const;

    QString m_name, m_profile;
    QStringList m_unfit;
    QWidget *m_bar;
    QBoxLayout *m_layout;
    QPointer<ToolManager> m_tools;
    QVector<Item> m_items;
    QStringList m_usual; // Built-in ids in their first order
    int m_start = -1; // Layout index of the first item
    bool m_editing = false;
    QWidget *m_addButton = nullptr, *m_doneButton = nullptr;
    QString m_pressed;
    QPoint m_pressPos;
    bool m_dragged = false;
};

} // namespace wp
