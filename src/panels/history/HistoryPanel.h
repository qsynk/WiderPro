#pragma once

// Dockable History palette (G73): lists every recorded undo step starting from
// the initial state, highlights the current point, dims undone future steps,
// and jumps directly to any clicked state.

#include "panels/PanelRegistry.h"

#include <QWidget>

class QLabel;
class QLineEdit;
class QListWidget;
class QToolButton;

namespace wp {

class HistoryPanel : public QWidget {
    Q_OBJECT

public:
    HistoryPanel(const AppContext &ctx, QWidget *parent = nullptr);

    QListWidget *listWidget() const { return m_list; }
    QLineEdit *filterEdit() const { return m_filter; }
    int entryCount() const; // Includes row 0 ("Initial State")
    int currentStepIndex() const;

    // Jumps the document's undo stack directly to `targetIndex` (0 = Initial State).
    void jumpToIndex(int targetIndex);
    void setFilterText(const QString &text);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void rebuild();
    void applyFilter();
    void updateFooter();
    void refreshIcons();

    AppContext m_ctx;
    bool m_updating = false;

    QLineEdit *m_filter = nullptr;
    QListWidget *m_list = nullptr;
    QToolButton *m_undoBtn = nullptr;
    QToolButton *m_redoBtn = nullptr;
    QLabel *m_statusLabel = nullptr;
};

} // namespace wp
