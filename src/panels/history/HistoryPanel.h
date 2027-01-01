#pragma once

// The History panel: every undo step with when it was made and what it costs,
// the current one marked, the ones taken back dimmed, and a click goes there.

#include "panels/PanelRegistry.h"

#include <QHash>
#include <QTime>
#include <QWidget>

class QLabel;
class QLineEdit;
class QListWidget;
class QUndoCommand;

namespace wp {

namespace kit {
    class IconButton;
    class PanelBar;
}

class HistoryPanel : public QWidget {
    Q_OBJECT

public:
    HistoryPanel(const AppContext &ctx, QWidget *parent = nullptr);

    QListWidget *listWidget() const { return m_list; }
    QLineEdit *filterEdit() const;
    int entryCount() const; // Includes row 0 ("Initial State")
    int currentStepIndex() const;

    // Jumps the document's undo stack directly to `targetIndex` (0 = Initial State).
    void jumpToIndex(int targetIndex);
    void setFilterText(const QString &text);
    // Forgets all steps; the picture stays as it is. No question asked.
    void clearHistory();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void rebuild();
    void applyFilter();
    void updateFooter();
    void askToClear();

    AppContext m_ctx;
    QHash<const QUndoCommand *, QTime> m_times; // When each step was first seen

    kit::PanelBar *m_bar = nullptr;
    QListWidget *m_list = nullptr;
    kit::IconButton *m_undoBtn = nullptr;
    kit::IconButton *m_redoBtn = nullptr;
    kit::IconButton *m_clearBtn = nullptr;
    QLabel *m_statusLabel = nullptr;
};

} // namespace wp
