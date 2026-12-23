#pragma once

#include "core/Document.h"
#include "panels/PanelRegistry.h"

#include <QHash>
#include <QPointer>
#include <QWidget>

class QCheckBox;
class QLabel;
class QVBoxLayout;

namespace wp {

class EffectStack;
class OptionsForm;
class SliderSpin;

// Effect stack, presets, generator settings and camera shake of the current layer.
class EffectsPanel : public QWidget {
    Q_OBJECT

public:
    explicit EffectsPanel(const AppContext &ctx, QWidget *parent = nullptr);

    // Edit operations on the current layer (all undoable).
    void addEffect(LayerEffect::Type type);
    void removeEffect(int index);
    void moveEffect(int from, int to); // `to` = final index
    void setEffectEnabled(int index, bool enabled);
    void setEffectParam(int index, const QString &key, const QVariant &value);
    void addFilterMask(int index, bool revealAll = false);
    void setFilterMaskEnabled(int index, bool enabled);
    void deleteFilterMask(int index);

    void rebuild();

private:
    void scheduleRebuild();
    void rebuildGenerator();
    void rebuildEffects();
    void refreshShake();
    void edit(const QString &text, const std::function<void(Layer &)> &fn,
        const QString &mergeKey = {});
    // edit() that moves or removes effects; keeps the painted filter mask on its effect.
    void editEffectList(
        const QString &text, int editing, int nextEditing, const std::function<void(Layer &)> &fn);
    void editShake(const std::function<void(CameraShake &)> &fn, const QString &key);
    Layer *layer() const;

    QPointer<Document> m_doc;
    QLabel *m_layerLabel = nullptr;
    QWidget *m_generatorHost = nullptr;
    QVBoxLayout *m_generatorLayout = nullptr;
    QWidget *m_effectsHost = nullptr;
    QVBoxLayout *m_effectsLayout = nullptr;
    EffectStack *m_stack = nullptr;
    QCheckBox *m_shakeEnabled = nullptr;
    SliderSpin *m_shakeSliders[7] {};
    QWidget *m_shakeBody = nullptr;
    QHash<Uid, QVector<bool>> m_collapsed;
    bool m_selfEdit = false;
    bool m_rebuildPending = false;
    bool m_shakeUpdating = false;
};

} // namespace wp
