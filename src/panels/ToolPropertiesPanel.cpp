// Tool Properties: shows the options widget of the active tool.

#include "app/Theme.h"
#include "panels/PanelRegistry.h"
#include "tools/ToolManager.h"

#include <QLabel>
#include <QPointer>
#include <QScrollArea>
#include <QVBoxLayout>

namespace wp {

class ToolPropertiesPanel : public QWidget {
    Q_OBJECT

public:
    ToolPropertiesPanel(const AppContext &ctx, QWidget *parent)
        : QWidget(parent)
        , m_tools(ctx.tools)
    {
        auto *v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(0);
        m_header = new QLabel(this);
        m_header->setContentsMargins(10, 8, 10, 2);
        QFont f = m_header->font();
        f.setBold(true);
        m_header->setFont(f);
        v->addWidget(m_header);
        m_scroll = new QScrollArea(this);
        m_scroll->setWidgetResizable(true);
        m_scroll->setFrameShape(QFrame::NoFrame);
        v->addWidget(m_scroll, 1);
        connect(m_tools, &ToolManager::currentToolChanged, this, &ToolPropertiesPanel::rebuild);
        rebuild(m_tools->currentTool());
    }

private:
    void rebuild(Tool *tool)
    {
        if (m_connection)
            disconnect(m_connection);
        QWidget *content = tool ? tool->createOptionsWidget(nullptr) : nullptr;
        if (!content) {
            auto *empty = new QLabel(tool ? tr("This tool has no options.") : QString());
            empty->setProperty("dim", true);
            empty->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
            empty->setContentsMargins(10, 16, 10, 10);
            content = empty;
        }
        m_scroll->setWidget(content); // Deletes the previous widget
        m_header->setText(tool ? tool->name() : QString());
        if (tool)
            m_connection
                = connect(tool, &Tool::optionsChanged, this, [this, tool]() { rebuild(tool); });
    }

    QPointer<ToolManager> m_tools;
    QLabel *m_header;
    QScrollArea *m_scroll;
    QMetaObject::Connection m_connection;
};

WP_REGISTER_PANEL(
    { "toolproperties", QT_TRANSLATE_NOOP("wp::Panels", "Tool Properties"), Qt::RightDockWidgetArea,
        true, 10, "right-top", [](const AppContext &ctx, QWidget *parent) -> QWidget * {
            return new ToolPropertiesPanel(ctx, parent);
        } })

} // namespace wp

#include "ToolPropertiesPanel.moc"
