#pragma once

#include "core/Document.h"
#include "panels/PanelRegistry.h"

#include <QPointer>
#include <QWidget>

#include <array>
#include <functional>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QToolButton;
class QSpinBox;
class QVBoxLayout;

namespace wp {

class KeyedSpin;
class OptionsForm;
class SliderSpin;

// Properties of the current layer: name, visibility, blend, opacity, transform
// (with keyframe toggles), art layer modes and layer effects.
// All edits go through the public slots-like methods so they can be driven by
// tests; the widgets simply call them.
class LayerPropertiesPanel : public QWidget {
    Q_OBJECT

public:
    LayerPropertiesPanel(const AppContext &ctx, QWidget *parent = nullptr);

    Layer *layer() const; // The layer being shown (null when none)

    void setLayerName(const QString &name);
    void setLayerVisible(bool visible);
    void setLayerLocked(bool locked);
    void setTagColor(const QColor &color); // Invalid = none
    void setBlendMode(int index);
    void setOpacity(double percent);
    void setKeyStep(int step);
    // Edits a transform channel at the current frame (honours the aspect lock).
    void setTransformValue(Channel channel, double value);
    void toggleKey(Channel channel);
    void setAspectLocked(bool locked);
    bool aspectLocked() const { return m_lockAspect; }
    void setArtMode(ArtLayer art, ArtMode mode);
    void makeCurrentArtLayer(ArtLayer art);
    void addEffect(LayerEffect::Type type);
    void removeEffect(int index);
    void moveEffect(int index, int delta);
    void setEffectEnabled(int index, bool enabled);
    void setEffectParam(int index, const QString &key, const QVariant &value);

private:
    void build();
    void refresh(); // Re-reads everything from the document
    void refreshValues();
    void rebuildArt();
    void rebuildEffects();
    void setEmpty(bool empty);
    void editLayer(const QString &text, const std::function<void(Layer &)> &fn,
        const QString &mergeKey = {});
    void addParamEditors(OptionsForm *form, int index, const LayerEffect &fx);

    QPointer<Document> m_doc;
    Uid m_uid = 0;
    bool m_updating = false;
    bool m_selfEdit = false;
    bool m_lockAspect = true;

    QWidget *m_emptyLabel = nullptr;
    QWidget *m_content = nullptr;
    QLineEdit *m_name = nullptr;
    QLabel *m_type = nullptr;
    QCheckBox *m_visible = nullptr;
    QCheckBox *m_locked = nullptr;
    QComboBox *m_tag = nullptr;
    QComboBox *m_blend = nullptr;
    SliderSpin *m_opacity = nullptr;
    QToolButton *m_opacityKey = nullptr;
    QSpinBox *m_step = nullptr; // Stepped keyframe evaluation (on Ns)
    std::array<KeyedSpin *, kChannelCount> m_spins {};
    QToolButton *m_lockButton = nullptr;
    QWidget *m_artHost = nullptr;
    QVBoxLayout *m_artLayout = nullptr;
    QWidget *m_effectsHost = nullptr;
    QVBoxLayout *m_effectsLayout = nullptr;
    QWidget *m_effectsList = nullptr;
};

} // namespace wp
