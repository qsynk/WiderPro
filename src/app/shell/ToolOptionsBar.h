#pragma once

#include <QPointer>
#include <QTimer>
#include <QWidget>

class QHBoxLayout;

namespace wp {

class Tool;
class ToolManager;

// The 34 px strip above the canvas. Shows Tool::createOptionsBar() of the
// current tool (rebuilt on tool change and on Tool::optionsChanged); tools
// without a bar get their icon and name plus a "Tool Properties" button.
class ToolOptionsBar : public QWidget {
    Q_OBJECT

public:
    explicit ToolOptionsBar(ToolManager *tools, QWidget *parent = nullptr);

    // True when the current content comes from the tool's own options bar.
    bool hasToolContent() const { return m_hasToolContent; }

signals:
    void toolPropertiesRequested();

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void setTool(Tool *tool);
    void scheduleRebuild();
    void rebuild();

    QPointer<ToolManager> m_tools;
    QPointer<Tool> m_tool;
    QHBoxLayout *m_layout;
    QWidget *m_content = nullptr;
    QTimer m_rebuildTimer;
    bool m_hasToolContent = false;
};

} // namespace wp
