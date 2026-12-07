#pragma once

#include "core/Document.h"
#include "panels/PanelRegistry.h"

#include <QPointer>
#include <QWidget>

class QCheckBox;
class QListWidget;
class QToolButton;
class QVBoxLayout;

namespace wp {

// Manages the scene's drawing guides: list, add/remove/duplicate/reorder,
// properties of the selected guide, view toggles and JSON import/export.
class GuidesPanel : public QWidget {
    Q_OBJECT

public:
    GuidesPanel(const AppContext &ctx, QWidget *parent = nullptr);

    Uid selectedUid() const { return m_selected; }
    void selectGuide(Uid uid);
    // Adds a guide of `type` centred at the camera centre and selects it.
    Uid addGuide(Guide::Type type);
    void removeSelected();
    void duplicateSelected();
    void moveSelected(int delta); // -1 up, +1 down
    // Edits the selected guide (undoable; same mergeKey merges).
    void modifySelected(
        const QString &text, const std::function<void(Guide &)> &fn, const QString &mergeKey = {});

    bool exportGuides(const QString &path, QString *error = nullptr) const;
    // Appends the guides of a .wpguides file. Returns the number imported (-1 on error).
    int importGuides(const QString &path, QString *error = nullptr);

private:
    void refresh();
    void refreshList();
    void updateButtons();
    void rebuildProperties();
    int indexOf(Uid uid) const;
    QPointF cameraCentre() const;
    void doImport();
    void doExport();

    QPointer<Document> m_doc;
    Uid m_selected = 0;
    bool m_updating = false;
    bool m_selfEdit = false;
    QListWidget *m_list = nullptr;
    QWidget *m_propsHost = nullptr;
    QVBoxLayout *m_propsLayout = nullptr;
    QCheckBox *m_showGuides = nullptr;
    QCheckBox *m_align = nullptr;
    QToolButton *m_remove = nullptr;
    QToolButton *m_duplicate = nullptr;
    QToolButton *m_up = nullptr;
    QToolButton *m_down = nullptr;
};

} // namespace wp
