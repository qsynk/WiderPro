#pragma once

#include "app/shell/PageManager.h"

#include <QString>
#include <QVector>
#include <QWidget>

class QMenuBar;
class QToolButton;

namespace wp {

class PageManager;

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
    // `cut` is the short cut number ("S01 C012"), empty when not given.
    void setDocument(const QString &name, bool modified, const QString &cut);
    QToolButton *documentButton() const { return m_document; }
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
    QToolButton *m_document;
    QToolButton *m_page;
    QVector<PageDef> m_pages;
    PageManager *m_manager = nullptr;
    QString m_current;
};

} // namespace wp
