#pragma once

#include "app/shell/PageManager.h"

#include <QString>
#include <QVector>
#include <QWidget>

class QMenuBar;
class QToolButton;

namespace wp {

class PageManager;
class TabStrip;

// The first row of the window: menus, the open document, and the workspace at
// the right. Installed with QMainWindow::setMenuWidget().
class TopBar : public QWidget {
    Q_OBJECT

public:
    explicit TopBar(QWidget *parent = nullptr);

    QMenuBar *menuBar() const { return m_menuBar; }
    void setPages(const QVector<PageDef> &pages);
    void setCurrentPage(const QString &id);
    void setPageManager(PageManager *manager);
    QString currentPage() const { return m_current; }
    TabStrip *tabs() const { return m_tabs; }
    // The short cut number ("S01 C012") of the project in front, or empty.
    void setCut(const QString &cut);
    QToolButton *pageButton() const { return m_page; }
    QToolButton *homeButton() const { return m_home; }
    // Something that is going on, such as a running export: shown at the right
    // until the widget is deleted.
    void addIndicator(QWidget *widget);

    QSize minimumSizeHint() const override;
    QSize sizeHint() const override;

signals:
    void homeRequested();
    void pageRequested(const QString &id);
    void pageSaveRequested();
    void pageResetRequested();
    void cutInfoRequested();

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void showPages();

    QMenuBar *m_menuBar;
    QToolButton *m_home;
    TabStrip *m_tabs;
    QToolButton *m_cut;
    QToolButton *m_page;
    QVector<PageDef> m_pages;
    PageManager *m_manager = nullptr;
    QString m_current;
};

} // namespace wp
