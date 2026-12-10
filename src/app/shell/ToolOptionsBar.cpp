#include "app/shell/ToolOptionsBar.h"

#include "widgets/ClipBox.h"

#include "app/Theme.h"
#include "app/shell/BarWidgets.h"
#include "tools/ToolManager.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QToolButton>

namespace wp {

ToolOptionsBar::ToolOptionsBar(ToolManager *tools, QWidget *parent)
    : QWidget(parent)
    , m_tools(tools)
    , m_layout(new QHBoxLayout(this))
{
    setObjectName(QStringLiteral("toolOptionsBar"));
    setFixedHeight(34);
    m_layout->setContentsMargins(8, 4, 8, 4);
    m_layout->setSpacing(8);

    m_rebuildTimer.setSingleShot(true);
    m_rebuildTimer.setInterval(0);
    connect(&m_rebuildTimer, &QTimer::timeout, this, &ToolOptionsBar::rebuild);

    if (m_tools) {
        connect(m_tools, &ToolManager::currentToolChanged, this, &ToolOptionsBar::setTool);
        setTool(m_tools->currentTool());
    }
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this,
        &ToolOptionsBar::scheduleRebuild);
}

void ToolOptionsBar::setTool(Tool *tool)
{
    if (m_tool)
        disconnect(m_tool, &Tool::optionsChanged, this, &ToolOptionsBar::scheduleRebuild);
    m_tool = tool;
    if (m_tool)
        connect(m_tool, &Tool::optionsChanged, this, &ToolOptionsBar::scheduleRebuild);
    rebuild();
}

void ToolOptionsBar::scheduleRebuild()
{
    // Coalesced and deferred: a control inside the bar may be what triggered
    // the change, so it must not be deleted while its signal is running.
    m_rebuildTimer.start();
}

void ToolOptionsBar::rebuild()
{
    m_rebuildTimer.stop();
    if (m_content) {
        m_layout->removeWidget(m_content);
        m_content->deleteLater();
        m_content = nullptr;
    }
    m_hasToolContent = false;

    auto *row = new QWidget(this);
    row->setObjectName(QStringLiteral("toolOptionsRow"));
    auto *outer = new QHBoxLayout(row);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(8);
    // The tool's options clip at the right instead of imposing their width
    // on the canvas column (which would squeeze every docked panel); the
    // "more" button stays visible outside the clipped part.
    auto *options = new QWidget;
    auto *h = new QHBoxLayout(options);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(8);
    outer->addWidget(new ClipBox(options, row), 1);

    Tool *tool = m_tool;
    if (tool) {
        auto *icon = new QLabel(row);
        icon->setPixmap(wp::icon(tool->iconName()).pixmap(QSize(20, 20), devicePixelRatioF()));
        icon->setFixedSize(20, 20);
        h->addWidget(icon);
        auto *name = new QLabel(tool->name(), row);
        QFont f = name->font();
        f.setBold(true);
        name->setFont(f);
        h->addWidget(name);

        QWidget *bar = tool->createOptionsBar(row);
        if (bar) {
            m_hasToolContent = true;
            h->addWidget(makeBarSeparator(row));
            h->addWidget(bar);
        } else {
            auto *hint = new QLabel(tool->description(), row);
            hint->setProperty("dim", true);
            hint->setMinimumWidth(0);
            hint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            h->addWidget(hint, 1);
        }
    }
    h->addStretch(1);

    if (!m_hasToolContent && tool) {
        auto *button = new QPushButton(tr("Tool Properties"), row);
        button->setFixedHeight(26);
        button->setFocusPolicy(Qt::NoFocus);
        connect(button, &QPushButton::clicked, this, &ToolOptionsBar::toolPropertiesRequested);
        outer->addWidget(button);
    } else if (tool) {
        auto *more = makeBarButton(QStringLiteral("actions/more"),
            tr("More options (Tool Properties)"), false, row);
        connect(more, &QToolButton::clicked, this, &ToolOptionsBar::toolPropertiesRequested);
        outer->addWidget(more);
    }

    m_content = row;
    m_layout->addWidget(row, 1);
}

void ToolOptionsBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const ThemeColors &c = Theme::colors();
    p.fillRect(rect(), c.panel);
    p.setPen(c.border);
    p.drawLine(0, height() - 1, width(), height() - 1);
}

} // namespace wp
