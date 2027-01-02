#pragma once

#include "core/Document.h"
#include "panels/PanelRegistry.h"
#include "panels/layers/LayerView.h"

#include <QPointer>
#include <QWidget>

class QLabel;
class QMenu;

namespace wp {

class BlendChoice;
class LayerTreeModel;
class SliderSpin;
class SubLayersSection;

namespace kit {
    class Card;
    class IconButton;
    class PanelBar;
}

// The Layers panel: commands on top, opacity and blend mode, the layer tree,
// and the cel's sub-layers below.
class LayersPanel : public QWidget {
    Q_OBJECT

public:
    LayersPanel(const AppContext &ctx, QWidget *parent = nullptr);
    ~LayersPanel() override;

    LayerTreeModel *model() const { return m_model; }
    LayerTreeView *view() const { return m_view; }
    SubLayersSection *subLayers() const { return m_subLayers; }

    void setSearchText(const QString &text);
    void setDrawingLayersOnly(bool on);
    void setHideShyLayers(bool on); // ViewOptions::hideShyLayers
    void setRowSize(LayerRowSize size);
    // Everything about one layer, on a card beside its row.
    void showCard(Uid layer);
    void showSets(QWidget *anchor);

    // Edits (all undoable except solo, which is a view option). A layer that is
    // one of several chosen ones takes the others with it.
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

protected:
    void hideEvent(QHideEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void buildBars();
    void fillAddMenu(QMenu *menu);
    void fillViewMenu(QMenu *menu);
    void fillContextMenu(QMenu *menu, Uid layer);
    void showContextMenu(Uid layer, const QPoint &viewportPos);
    void showRowMenu(Uid layer, const QPoint &global);
    void addCommand(QMenu *menu, const QString &id);
    void runCommand(const QString &id);
    AppContext context() const;
    void syncCurrent();
    void syncExpansion();
    void syncSettings(); // Blend, opacity and the toggles of the current layer
    void syncFilters();
    // The layers come first: the sub-layers give way when the panel is low.
    void syncRoom();

    QPointer<Document> m_doc;
    QPointer<CanvasView> m_canvas;
    LayerTreeModel *m_model = nullptr;
    LayerTreeView *m_view = nullptr;
    SubLayersSection *m_subLayers = nullptr;
    kit::PanelBar *m_bar = nullptr;
    kit::PanelBar *m_toggles = nullptr;
    kit::IconButton *m_duplicate = nullptr;
    kit::IconButton *m_merge = nullptr;
    kit::IconButton *m_delete = nullptr;
    kit::IconButton *m_mask = nullptr;
    kit::IconButton *m_clip = nullptr;
    kit::IconButton *m_lockAlpha = nullptr;
    kit::IconButton *m_lock = nullptr;
    kit::IconButton *m_solo = nullptr;
    BlendChoice *m_blend = nullptr;
    SliderSpin *m_opacity = nullptr;
    QWidget *m_settings = nullptr;
    QLabel *m_filterNote = nullptr;
    QPointer<kit::Card> m_card;
    int m_sliderDrag = 1;
    Uid m_revealed = 0; // Last layer the tree was opened for
    bool m_syncing = false;
};

} // namespace wp
