#include "app/shell/DockTitleBar.h"

#include "app/Theme.h"
#include "app/shell/BarWidgets.h"

#include <QDockWidget>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>

namespace wp {

DockTitleBar::DockTitleBar(QDockWidget *dock)
    : QWidget(dock)
    , m_dock(dock)
    , m_title(new QLabel(this))
    , m_float(makeBarButton(QStringLiteral("shell/float"), tr("Float"), false, this))
    , m_close(makeBarButton(QStringLiteral("actions/close"), tr("Close"), false, this))
{
    setObjectName(QStringLiteral("dockTitle"));
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(10, 0, 4, 0);
    h->setSpacing(2);
    m_title->setObjectName(QStringLiteral("dockTitleLabel"));
    QFont f = m_title->font();
    f.setBold(true);
    f.setPointSizeF(f.pointSizeF() * 0.95);
    m_title->setFont(f);
    m_title->setProperty("dim", true);
    m_title->setAttribute(Qt::WA_TransparentForMouseEvents);
    h->addWidget(m_title, 1);
    for (QToolButton *b : { m_float, m_close }) {
        b->setFixedSize(22, 22);
        b->setIconSize(QSize(14, 14));
        h->addWidget(b);
    }
    connect(m_float, &QToolButton::clicked, this, [this]() { m_dock->setFloating(!m_dock->isFloating()); });
    connect(m_close, &QToolButton::clicked, m_dock, &QDockWidget::close);
    connect(dock, &QDockWidget::windowTitleChanged, this, &DockTitleBar::refresh);
    connect(dock, &QDockWidget::featuresChanged, this, &DockTitleBar::refresh);
    refresh();
}

void DockTitleBar::refresh()
{
    m_title->setText(m_dock->windowTitle());
    m_float->setVisible(m_dock->features().testFlag(QDockWidget::DockWidgetFloatable));
    m_close->setVisible(m_dock->features().testFlag(QDockWidget::DockWidgetClosable));
}

void DockTitleBar::paintEvent(QPaintEvent *)
{
    // Transparent: the window background shows through, the panel body below
    // carries the rounded border.
}

} // namespace wp
