#pragma once

// The clean-up queue (G139): looks through the cels for gaps, specks and
// unpainted areas, shows them one after the other and repairs what is safe.

#include "panels/PanelRegistry.h"
#include "tools/inkpaint/CleanCheck.h"

#include <QFutureWatcher>
#include <QWidget>

class QLabel;
class QListWidget;

namespace wp {

namespace kit {
    class IconButton;
    class PillRow;
}

class CleanCheckPanel : public QWidget {
    Q_OBJECT

public:
    CleanCheckPanel(const AppContext &ctx, QWidget *parent = nullptr);

    // Starts looking; findings arrive cel by cel. finish() does the rest at once.
    void start();
    void finish();
    bool isChecking() const { return m_checking; }
    const QVector<cleancheck::Finding> &findings() const { return m_findings; }
    QListWidget *list() const { return m_list; }
    void setAllLayers(bool on);

    void show(int index); // Goes there: layer, frame and view
    void step(int by);
    void repairCurrent();
    void repairAll();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void startNext(); // The next cel, on another thread
    void take(); // What it found
    void addRows(const QVector<cleancheck::Finding> &more);
    void repairThese(const QVector<cleancheck::Finding> &which);
    void updateState();
    void clear();

    AppContext m_ctx;
    cleancheck::Settings m_settings;
    bool m_allLayers = true;
    QVector<cleancheck::Cel> m_cels;
    int m_done = 0;
    QVector<cleancheck::Finding> m_findings;
    bool m_checking = false;
    QFutureWatcher<QVector<cleancheck::Finding>> m_work;
    QWidget *m_look = nullptr;
    QListWidget *m_list = nullptr;
    QLabel *m_status = nullptr;
    kit::PillRow *m_scope = nullptr;
    kit::IconButton *m_prev = nullptr, *m_next = nullptr, *m_fix = nullptr, *m_fixAll = nullptr;
};

} // namespace wp
