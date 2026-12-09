#pragma once

#include "app/shell/PageManager.h"

#include <QString>
#include <QVector>
#include <QWidget>

class QMenuBar;
class QPushButton;
class QToolButton;

namespace wp {

// Segmented control with the page names (Draw, Animate, ...).
class PageTabs : public QWidget {
    Q_OBJECT

public:
    explicit PageTabs(QWidget *parent = nullptr);

    struct Tab {
        QString id;
        QString title;
    };
    void setTabs(const QVector<Tab> &tabs);
    void setCurrent(const QString &id);
    QString current() const { return m_current; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

signals:
    void activated(const QString &id);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    int segmentWidth(int index) const;
    QRect segmentRect(int index) const;
    int indexAt(const QPoint &pos) const;

    QVector<Tab> m_tabs;
    QString m_current;
    int m_hover = -1;
};

// The 40 px strip at the top of the window: menus on the left, page tabs in
// the middle, cut chip / undo / redo / command palette / settings on the
// right. Installed with QMainWindow::setMenuWidget().
class TopBar : public QWidget {
    Q_OBJECT

public:
    explicit TopBar(QWidget *parent = nullptr);

    QMenuBar *menuBar() const { return m_menuBar; }
    void setPages(const QVector<PageDef> &pages);
    void setCurrentPage(const QString &id) { m_tabs->setCurrent(id); }
    PageTabs *pageTabs() const { return m_tabs; }
    void setCutText(const QString &sceneName, const QString &cutChip);
    void setUndoState(bool canUndo, const QString &undoText, bool canRedo, const QString &redoText);
    void setPaletteHint(const QString &shortcutText);

    QSize minimumSizeHint() const override { return QSize(640, 40); }
    QSize sizeHint() const override { return QSize(1200, 40); }

signals:
    void pageRequested(const QString &id);
    void paletteRequested();
    void settingsRequested();
    void cutInfoRequested();
    void undoRequested();
    void redoRequested();

protected:
    void resizeEvent(QResizeEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void layoutChildren();

    QMenuBar *m_menuBar;
    PageTabs *m_tabs;
    QToolButton *m_cutChip;
    QToolButton *m_undo;
    QToolButton *m_redo;
    QPushButton *m_palette;
    QToolButton *m_settings;
    QString m_cutText;
};

} // namespace wp
