#pragma once

#include "panels/PanelRegistry.h"

#include <QWidget>

class QListView;
class QMenu;

namespace wp {

class BrushListModel;

namespace kit {
    class Chips;
    class IconButton;
    class PanelBar;
}

// The brushes: chips choose a group, a click on a row or tile the brush. Each
// shows a stroke made with it.
class BrushesPanel : public QWidget {
    Q_OBJECT

public:
    BrushesPanel(const AppContext &ctx, QWidget *parent = nullptr);

    BrushListModel *model() const { return m_model; }
    QString group() const { return m_group; }
    void setGroup(const QString &group);
    QString selectedId() const;
    void selectId(const QString &id);
    // Makes the preset current for its group's tool and switches to that tool.
    void activatePreset(const QString &id);

    void setGrid(bool on); // Tiles instead of rows

    // Actions (also used by the bar and the context menu).
    QString duplicateSelected(const QString &newName = {}); // Returns the new id
    QString newPreset(); // A copy of the selected preset to start from
    bool deleteSelected(bool confirm = true); // User presets only
    bool resetSelected(); // Modified built-ins only
    bool renameSelected(const QString &name); // User presets only
    QStringList importFiles(const QStringList &paths);
    bool exportSelected(const QString &path);
    void openSettings();
    bool moveSelectedTo(const QString &group);
    // The menu of the selected brush; the caller shows and deletes it.
    QMenu *brushMenu();
    QMenu *groupMenu(const QString &group);

protected:
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void timerEvent(QTimerEvent *event) override;

private:
    void rebuildGroups();
    void updatePreviewSize();
    void updateButtons();
    void doImport();
    void doExport();
    void showContextMenu(const QPoint &pos);
    QString askName(const QString &title, const QString &now = {});
    void showMenu(const QPoint &global);

    AppContext m_ctx;
    BrushListModel *m_model = nullptr;
    QListView *m_view = nullptr;
    QString m_group;
    QPointF m_pressAt;
    int m_holdTimer = 0;
    bool m_held = false;
    kit::PanelBar *m_bar = nullptr;
    kit::Chips *m_chips = nullptr;
    kit::IconButton *m_new = nullptr, *m_reset = nullptr, *m_settings = nullptr, *m_grid = nullptr,
                    *m_more = nullptr;
};

} // namespace wp
