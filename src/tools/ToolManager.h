#pragma once

#include "tools/Tool.h"

#include <QAction>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QVector>

namespace wp {

class ActionManager;

// Owns every registered tool and tracks the active one. Tool shortcuts are
// spring-loaded: tap to switch, hold and release to return to the previous tool.
class ToolManager : public QObject {
    Q_OBJECT

public:
    ToolManager(Document *doc, CanvasView *canvas, QObject *parent = nullptr);
    ~ToolManager() override;

    const QVector<Tool *> &tools() const { return m_tools; } // Sorted by category, then order
    Tool *tool(const QString &id) const;
    Tool *currentTool() const { return m_current; }
    Tool *previousTool() const { return m_previous; }
    void setCurrentTool(const QString &id);
    void setCurrentTool(Tool *tool);
    // Creates the "tool.<id>" actions (shortcuts) in the ActionManager.
    void createActions(QObject *actionParent);
    QAction *actionFor(const QString &id) const;

    void saveSettings();
    void loadSettings();

signals:
    void currentToolChanged(wp::Tool *tool);
    void message(const QString &message, int timeoutMs);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void activateFromShortcut(const QString &id);

    Document *m_doc;
    CanvasView *m_canvas;
    QVector<Tool *> m_tools;
    QHash<QString, QAction *> m_actions;
    QPointer<Tool> m_current;
    QPointer<Tool> m_previous;

    // Spring-loaded shortcut state
    QString m_springTool;
    QPointer<Tool> m_springReturn;
    QElapsedTimer m_springTimer;
    QKeySequence m_springKey;
    int m_lastKeyPress = 0; // Last non-repeat key press seen globally
    QElapsedTimer m_keyPressTimer;
};

} // namespace wp
