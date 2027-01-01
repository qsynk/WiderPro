#pragma once

#include "core/Document.h"

#include <QPointer>
#include <QWidget>

class QCheckBox;
class QLabel;
class QLineEdit;

namespace wp {

class BlendChoice;
class CanvasView;
class OptionsForm;
class SliderSpin;
class SwatchRow;

// Everything about the current layer: name, colour label, blend mode, opacity,
// tint and what it does. Used by the Layer Properties panel and by the card
// that opens on a row of the Layers panel. Changes go to every chosen layer.
class LayerForm : public QWidget {
    Q_OBJECT

public:
    LayerForm(Document *doc, CanvasView *canvas, QWidget *parent = nullptr);

    void refresh();
    QLineEdit *nameEdit() const { return m_name; }

private:
    QVector<Uid> targets() const;
    void apply(const QString &text, const std::function<void(Layer &)> &fn);
    void toggleOpacityKey();

    QPointer<Document> m_doc;
    OptionsForm *m_form = nullptr;
    QLabel *m_heading = nullptr;
    QLineEdit *m_name = nullptr;
    SwatchRow *m_label = nullptr;
    BlendChoice *m_blend = nullptr;
    SliderSpin *m_opacity = nullptr;
    QWidget *m_key = nullptr;
    SwatchRow *m_tint = nullptr;
    SliderSpin *m_tintAmount = nullptr;
    QCheckBox *m_visible = nullptr;
    QCheckBox *m_lock = nullptr;
    QCheckBox *m_lockAlpha = nullptr;
    QCheckBox *m_clip = nullptr;
    QCheckBox *m_mask = nullptr;
    QCheckBox *m_draft = nullptr;
    QCheckBox *m_reference = nullptr;
    QCheckBox *m_follow = nullptr;
    QCheckBox *m_loop = nullptr;
    int m_drag = 0;
    bool m_updating = false;
};

} // namespace wp
