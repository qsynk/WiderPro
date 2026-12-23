#pragma once

// Dockable Render Profiler panel (G198).

#include "panels/PanelRegistry.h"
#include "panels/profiler/RenderProfiler.h"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QTimer;
class QTreeWidget;

namespace wp {

class RenderProfilerPanel : public QWidget {
    Q_OBJECT

public:
    RenderProfilerPanel(const AppContext &ctx, QWidget *parent = nullptr);

    void runProfile();
    const FrameProfile &lastProfile() const { return m_last; }
    QTreeWidget *treeWidget() const { return m_tree; }

private:
    void populateTree();
    void scheduleAutoProfile();
    double selectedScale() const;

    AppContext m_ctx;
    FrameProfile m_last;

    QPushButton *m_profileBtn = nullptr;
    QComboBox *m_scaleCombo = nullptr;
    QCheckBox *m_autoCheck = nullptr;
    QPushButton *m_copyBtn = nullptr;
    QLabel *m_summary = nullptr;
    QTreeWidget *m_tree = nullptr;
    QTimer *m_autoTimer = nullptr;
};

} // namespace wp
