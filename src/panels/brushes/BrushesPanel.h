#pragma once

#include "panels/PanelRegistry.h"

#include <QWidget>

class QLabel;
class QListView;
class QToolButton;
class QHBoxLayout;

namespace wp {

class BrushListModel;

// Clip Studio style sub-tool palette: a row of group buttons and the group's
// presets as rows with a stroke preview and the name on the right.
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

    // Actions (also used by the footer buttons and the context menu).
    QString duplicateSelected(const QString &newName = {}); // Returns the new id
    QString newPreset(); // A copy of the selected preset to start from
    bool deleteSelected(bool confirm = true); // User presets only
    bool resetSelected(); // Modified built-ins only
    bool renameSelected(const QString &name); // User presets only
    QStringList importFiles(const QStringList &paths);
    bool exportSelected(const QString &path);
    void openSettings();

protected:
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void rebuildGroups();
    void updatePreviewSize();
    void updateButtons();
    void doImport();
    void doExport();
    void showContextMenu(const QPoint &pos);

    AppContext m_ctx;
    BrushListModel *m_model = nullptr;
    QListView *m_view = nullptr;
    QString m_group;
    QHBoxLayout *m_groupRow = nullptr;
    QWidget *m_groupHost = nullptr;
    QLabel *m_groupName = nullptr;
    QToolButton *m_new = nullptr, *m_duplicate = nullptr, *m_delete = nullptr, *m_reset = nullptr,
                *m_import = nullptr, *m_export = nullptr, *m_settings = nullptr;
};

} // namespace wp
