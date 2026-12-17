#pragma once

// Dockable Auto Actions panel (G74).

#include "panels/PanelRegistry.h"
#include "panels/actions/AutoActions.h"

#include <QWidget>

class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QToolButton;

namespace wp {

class AutoActionsPanel : public QWidget {
    Q_OBJECT

public:
    AutoActionsPanel(const AppContext &ctx, QWidget *parent = nullptr);

    AutoActionStore *store() const { return m_store; }
    int currentSetIndex() const;
    int currentActionIndex() const;

    void playSelected();
    void toggleRecording();
    void addStepDialog();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void refreshSets();
    void refreshActions();
    void refreshSteps();
    void updateControls();
    void applyThemeStyling();

    AppContext m_ctx;
    AutoActionStore *m_store = nullptr;
    bool m_updating = false;

    QComboBox *m_setCombo = nullptr;
    QListWidget *m_actionList = nullptr;
    QListWidget *m_stepList = nullptr;
    QLabel *m_recBanner = nullptr;

    QPushButton *m_playBtn = nullptr;
    QPushButton *m_recBtn = nullptr;
    QToolButton *m_dupActionBtn = nullptr;
    QToolButton *m_delActionBtn = nullptr;
    QToolButton *m_addStepBtn = nullptr;
    QToolButton *m_upStepBtn = nullptr;
    QToolButton *m_downStepBtn = nullptr;
    QToolButton *m_delStepBtn = nullptr;
};

} // namespace wp
