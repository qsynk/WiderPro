#include "app/shell/TopBar.h"

#include "app/shell/PageManager.h"

#include "app/Theme.h"
#include "app/tabs/TabStrip.h"
#include "widgets/kit/Kit.h"

#include <QHBoxLayout>
#include <QMenu>
#include <QMenuBar>
#include <QPainter>
#include <QToolButton>

namespace wp {

TopBar::TopBar(QWidget *parent)
    : QWidget(parent)
    , m_menuBar(new QMenuBar(this))
    , m_tabs(new TabStrip(this))
    , m_cut(new QToolButton(this))
    , m_page(new QToolButton(this))
{
    setObjectName(QStringLiteral("topBar"));
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(6, 2, 8, 0);
    h->setSpacing(kit::px(6));
    m_menuBar->setObjectName(QStringLiteral("topMenuBar"));
    m_menuBar->setNativeMenuBar(false);
    m_menuBar->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    auto *home = new kit::IconButton(QStringLiteral("actions/home"), tr("Home: new and recent projects"), this);
    home->setExtent(24);
    home->setFocusPolicy(Qt::NoFocus);
    m_home = home;
    connect(m_home, &QToolButton::clicked, this, &TopBar::homeRequested);
    h->addWidget(m_home);
    h->addWidget(m_menuBar);
    for (QToolButton *b : { m_cut, m_page }) {
        b->setObjectName(QStringLiteral("topChip"));
        b->setToolButtonStyle(Qt::ToolButtonTextOnly);
        b->setFocusPolicy(Qt::NoFocus);
        b->setAutoRaise(true);
    }
    m_cut->setToolTip(tr("Cut Information"));
    m_cut->hide();
    m_page->setToolTip(tr("Workspace"));
    h->addWidget(m_tabs, 1);
    h->addWidget(m_cut);
    h->addWidget(m_page);
    connect(m_tabs, &TabStrip::infoRequested, this, &TopBar::cutInfoRequested);
    connect(m_tabs, &TabStrip::newRequested, this, &TopBar::homeRequested);
    connect(m_cut, &QToolButton::clicked, this, &TopBar::cutInfoRequested);
    connect(m_page, &QToolButton::clicked, this, &TopBar::showPages);
}

void TopBar::addIndicator(QWidget *widget)
{
    auto *h = static_cast<QHBoxLayout *>(layout());
    h->insertWidget(h->indexOf(m_page), widget);
    widget->setMaximumHeight(kit::px(24));
    widget->show();
}

QSize TopBar::sizeHint() const
{
    return QSize(900, kit::px(30));
}

QSize TopBar::minimumSizeHint() const
{
    return QSize(320, kit::px(30));
}

void TopBar::setPages(const QVector<PageDef> &pages)
{
    m_pages = pages;
    setCurrentPage(m_current);
}

void TopBar::setCurrentPage(const QString &id)
{
    m_current = id;
    for (const PageDef &p : std::as_const(m_pages))
        if (p.id == id)
            m_page->setText(p.title + QStringLiteral("  \u25be"));
}

void TopBar::setCut(const QString &cut)
{
    m_cut->setText(cut);
    m_cut->setVisible(!cut.isEmpty());
}

void TopBar::setPageManager(PageManager *manager)
{
    m_manager = manager;
    connect(manager, &PageManager::pagesChanged, this,
        [this, manager]() { setPages(manager->pages()); });
    connect(manager, &PageManager::saveRequested, this, &TopBar::pageSaveRequested);
    connect(manager, &PageManager::resetRequested, this, &TopBar::pageResetRequested);
}

void TopBar::showPages()
{
    if (m_manager)
        m_manager->showMenu(m_page->mapToGlobal(QPoint(m_page->width(), m_page->height())), this);
}

void TopBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), Theme::colors().window);
}

} // namespace wp
