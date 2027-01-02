// Options: shows the options widget of the active tool.

#include "app/Theme.h"
#include "panels/PanelRegistry.h"
#include "tools/ModifierKeys.h"
#include "tools/ToolManager.h"

#include <QLabel>
#include <QPointer>
#include <QScrollArea>
#include <QTimer>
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
        m_rebuildPending = false;
        if (m_connection)
            disconnect(m_connection);
        QWidget *content = tool ? tool->createOptionsWidget(nullptr) : nullptr;
        modkeys::addOptions(tool, content);
        if (!content) {
            auto *empty = new QLabel(tool ? tr("This tool has no options.") : QString());
            empty->setProperty("dim", true);
            empty->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
            empty->setContentsMargins(10, 16, 10, 10);
            content = empty;
        }
        // Never delete the old tree synchronously: rebuild() can run from a signal handler of
        // one of its own child widgets (spinbox, combo). Detach it and delete when idle.
        if (QWidget *old = m_scroll->takeWidget())
            old->deleteLater();
        m_scroll->setWidget(content);
        m_header->setText(tool ? tool->name() : QString());
        if (tool)
            m_connection
                = connect(tool, &Tool::optionsChanged, this, [this, tool]() {
                    if (m_rebuildPending)
                        return;
                    m_rebuildPending = true;
                    QPointer<Tool> guard(tool);
                    QTimer::singleShot(0, this, [this, guard]() {
                        m_rebuildPending = false;
                        // The user may have switched tools meanwhile (which
                        // rebuilt for the new tool): never go back.
                        if (guard && m_tools && guard == m_tools->currentTool())
                            rebuild(guard);
                    });
                });
    }

    QPointer<ToolManager> m_tools;
    QLabel *m_header;
    QScrollArea *m_scroll;
    QMetaObject::Connection m_connection;
    bool m_rebuildPending = false;
};

WP_REGISTER_PANEL(
    { "toolproperties", QT_TRANSLATE_NOOP("wp::Panels", "Options"), Qt::RightDockWidgetArea,
        true, 10, "right-top", [](const AppContext &ctx, QWidget *parent) -> QWidget * {
            return new ToolPropertiesPanel(ctx, parent);
        } })

} // namespace wp

#include "ToolPropertiesPanel.moc"
