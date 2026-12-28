#pragma once

#include "widgets/kit/Kit.h"

#include <QStyledItemDelegate>
#include <QVector>

class QHBoxLayout;
class QLineEdit;

namespace wp::kit {

// What panels with a list have in common, so all of them look and work alike:
// a bar of icon buttons with a search field, chips to filter, and list rows.

// The bar at the top of a panel. Buttons go from the left, `addRight` ones
// from the right. The search button opens a field over the bar.
class PanelBar : public QWidget {
    Q_OBJECT

public:
    explicit PanelBar(QWidget *parent = nullptr);

    IconButton *add(const QString &iconName, const QString &tip, const std::function<void()> &run = {});
    IconButton *addRight(
        const QString &iconName, const QString &tip, const std::function<void()> &run = {});
    // A button that stays on or off.
    IconButton *addToggle(const QString &iconName, const QString &tip, bool on,
        const std::function<void(bool)> &run);
    void addWidget(QWidget *widget);
    // A thin space between groups of buttons.
    void addGap();
    // Calls `changed` with the text on every change; an empty text ends the search.
    void addSearch(const QString &placeholder, const std::function<void(const QString &)> &changed);
    QString searchText() const;
    void setSearchOpen(bool open);
    bool isSearchOpen() const;

    QSize sizeHint() const override;

protected:
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    IconButton *make(const QString &iconName, const QString &tip, const std::function<void()> &run);
    void placeSearch();

    QHBoxLayout *m_layout;
    int m_leftCount = 0;
    QLineEdit *m_search = nullptr;
    IconButton *m_searchButton = nullptr;
};

// Small buttons that wrap into as many lines as they need, to choose a group.
class Chips : public QWidget {
    Q_OBJECT

public:
    struct Item {
        QString id;
        QString text;
        QString iconName; // Optional
    };

    explicit Chips(QWidget *parent = nullptr);
    void setItems(const QVector<Item> &items);
    const QVector<Item> &items() const { return m_items; }
    QString current() const { return m_current; }
    void setCurrent(const QString &id); // No signal

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void picked(const QString &id);
    void menuRequested(const QString &id, const QPoint &global); // Id empty: beside the chips

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    QVector<QRectF> cells(int width, int *height = nullptr) const;
    int at(const QPointF &pos) const;

    QVector<Item> m_items;
    QString m_current;
    int m_hover = -1;
};

// A list that lies on its panel without a frame of its own.
void makeFlat(QAbstractItemView *view);

// The background of a list row or tile. Text on it is painted in rowText().
void drawRow(QPainter &p, const QRectF &rect, bool selected, bool hovered);
QColor rowText(bool selected);

// Rows of an ordinary item view in the same look: icon, text, and on the right
// a dimmed note from `NoteRole`.
class RowDelegate : public QStyledItemDelegate {
public:
    enum { NoteRole = Qt::UserRole + 900 };
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
};

} // namespace wp::kit
