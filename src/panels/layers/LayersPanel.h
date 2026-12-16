#pragma once

#include "core/Document.h"
#include "panels/PanelRegistry.h"

#include <QPointer>
#include <QStyledItemDelegate>
#include <QTreeView>
#include <QWidget>

class QComboBox;
class QLineEdit;
class QMenu;
class QToolButton;

namespace wp {

class LayerTreeModel;
class SliderSpin;
class SubLayersSection;

// Paints a layer row: type icon, thumbnail, name and the right-aligned
// visibility / lock / solo / shy toggles.
class LayerDelegate : public QStyledItemDelegate {
    Q_OBJECT

public:
    static constexpr int kRowHeight = 28;
    static constexpr int kToggleSize = 22;
    static constexpr int kToggleCount = 4;
    enum Toggle { Visible = 0, Lock = 1, Solo = 2, Shy = 3 };

    LayerDelegate(LayerTreeModel *model, Document *doc, QObject *parent = nullptr);

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
        const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option,
        const QModelIndex &index) const override;
    void setEditorData(QWidget *editor, const QModelIndex &index) const override;
    void setModelData(
        QWidget *editor, QAbstractItemModel *model, const QModelIndex &index) const override;
    void updateEditorGeometry(QWidget *editor, const QStyleOptionViewItem &option,
        const QModelIndex &index) const override;

    // Geometry shared with hit testing; `viewportWidth` is the right edge.
    static QRect toggleRect(Toggle toggle, const QRect &row, int viewportWidth);
    static QRect nameRect(const QRect &row, const Layer *layer, int viewportWidth);
    // Type icon plus thumbnail: Ctrl+click here is "Selection from Layer".
    static QRect pickRect(const QRect &row, const Layer *layer);

private:
    QPointer<LayerTreeModel> m_model;
    QPointer<Document> m_doc;
};

class LayerTreeView : public QTreeView {
    Q_OBJECT

public:
    explicit LayerTreeView(QWidget *parent = nullptr);

    // Returns the toggle under `pos` (viewport coordinates), or -1.
    int toggleAt(const QModelIndex &index, const QPoint &pos) const;

signals:
    void toggleClicked(wp::Uid layer, int toggle);
    void deleteRequested();
    // Ctrl+click on a row's icon or thumbnail; `mods` without Ctrl:
    // none = replace, Shift = add, Alt = subtract, Shift+Alt = intersect.
    void selectionFromLayerRequested(wp::Uid layer, Qt::KeyboardModifiers mods);

protected:
    void drawBranches(QPainter *painter, const QRect &rect, const QModelIndex &index) const override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    bool event(QEvent *event) override;

private:
    QPersistentModelIndex m_hover;
};

// The Layers panel: scene layer tree with search/filters, the selected
// layer's opacity and blend mode, and the cel's sub-layers below.
class LayersPanel : public QWidget {
    Q_OBJECT

public:
    LayersPanel(const AppContext &ctx, QWidget *parent = nullptr);

    LayerTreeModel *model() const { return m_model; }
    LayerTreeView *view() const { return m_view; }
    SubLayersSection *subLayers() const { return m_subLayers; }

    void setSearchText(const QString &text);
    void setDrawingLayersOnly(bool on);
    void setHideShyLayers(bool on); // ViewOptions::hideShyLayers

    // Edits (all undoable except solo, which is a view option).
    void toggleVisible(Uid layer);
    void toggleLocked(Uid layer);
    void toggleShy(Uid layer);
    void toggleSolo(Uid layer);
    void setLayerOpacity(double percent); // Current layer, current frame
    void setLayerBlend(int blendIndex);
    void setTagColor(Uid layer, const QColor &colour);
    void addLayer(LayerType type);
    void addGenerator(GeneratorSettings::Type type);
    void deleteCurrent();

private:
    void buildHeader(QLayout *layout);
    void buildFooter(QLayout *layout);
    void fillAddMenu(QMenu *menu);
    void showContextMenu(const QPoint &pos);
    void syncCurrent();
    void syncExpansion();
    void syncFooter();
    void syncHeader();
    void refreshIcons();

    QPointer<Document> m_doc;
    LayerTreeModel *m_model = nullptr;
    LayerTreeView *m_view = nullptr;
    SubLayersSection *m_subLayers = nullptr;
    QLineEdit *m_search = nullptr;
    QToolButton *m_drawingOnly = nullptr;
    QToolButton *m_hideShy = nullptr;
    QToolButton *m_add = nullptr;
    QToolButton *m_delete = nullptr;
    QWidget *m_footer = nullptr;
    QComboBox *m_blend = nullptr;
    SliderSpin *m_opacity = nullptr;
    bool m_syncing = false;
};

} // namespace wp
