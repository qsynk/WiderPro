#pragma once

#include "core/Palette.h"

#include <QWidget>

class QComboBox;
class QDoubleSpinBox;
class QLineEdit;
class QSpinBox;
class QToolButton;

namespace wp {

class AlphaSlider;
class GradientBar;
class HsvPicker;
class EditorWheel;
class ColourHistory;

// Edits one swatch: solid colour (HSV picker, RGBA/HSV/hex fields) or a
// linear/radial gradient (stops bar + the same picker for the selected stop).
class ColourEditor : public QWidget {
    Q_OBJECT

public:
    explicit ColourEditor(QWidget *parent = nullptr);

    // Loads a swatch without emitting edited(). The "current" half of the
    // comparison chip is reset when the swatch id changes.
    void setSwatch(const Swatch &swatch);
    const Swatch &swatch() const { return m_sw; }
    void setEditingEnabled(bool on);

    // Programmatic edits (same as user interaction; emit edited()).
    void setColor(const QColor &c); // Colour of the solid swatch / selected stop
    QColor color() const; // Colour being edited
    void setType(Swatch::Type type);
    void setAngle(double degrees);
    GradientBar *gradientBar() const { return m_bar; }
    QToolButton *eyedropperButton() const { return m_dropper; }

signals:
    // `finished` is false while dragging.
    void edited(const wp::Swatch &swatch, bool finished);
    void eyedropperRequested();
    // A drag (or discrete edit) ended: the next edit starts a new undo step.
    void interactionFinished();

private:
    void editedColor(const QColor &c, bool finished);
    void syncFields(const QColor &c, QObject *source = nullptr);
    void syncType();
    void emitEdited(bool finished);
    void fromRgbFields();
    void fromHsvFields();

    Swatch m_sw;
    QColor m_original;
    ColorId m_loadedId = 0;
    double m_h = 0, m_s = 0, m_v = 0, m_a = 1;
    bool m_updating = false;

    QComboBox *m_type;
    QDoubleSpinBox *m_angle;
    QWidget *m_gradientBox;
    GradientBar *m_bar;
    HsvPicker *m_picker;
    EditorWheel *m_wheel;
    ColourHistory *m_history;
    AlphaSlider *m_alpha;
    QSpinBox *m_r, *m_g, *m_b, *m_aSpin, *m_hSpin, *m_sSpin, *m_vSpin;
    QLineEdit *m_hex;
    QWidget *m_chip;
    QToolButton *m_dropper;
};

} // namespace wp
