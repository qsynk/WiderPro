#pragma once

#include "core/Palette.h"

#include <QTimer>
#include <QVector>
#include <QWidget>

#include <utility>

class QLabel;
class QLineEdit;

namespace wp {

class ColourSliders;
class ColourWheel;
class Document;
class GradientBar;

namespace kit {
    class PillRow;
    class SliderBar;
    class Toggle;
}

// Everything about one palette colour, in the card beside it: name, wheel,
// sliders, gradient, protection, where it is used and delete. Changes show at
// once; a drag is one undo step.
class SwatchCard : public QWidget {
    Q_OBJECT

public:
    SwatchCard(Document *doc, Uid palette, ColorId id, QWidget *parent = nullptr);

    Uid palette() const { return m_palette; }
    ColorId colourId() const { return m_id; }
    ColourWheel *wheel() const { return m_wheel; }
    GradientBar *gradient() const { return m_gradient; }
    QString useText() const;
    void countUseNow(); // The card counts painted art a few drawings at a time

    void setType(Swatch::Type type);
    void setColour(const QColor &colour); // Of the swatch or of the chosen stop
    void setAngle(double degrees);
    void setProtectedColour(bool on);
    void setName(const QString &name);
    void remove();

signals:
    void replaceRequested(wp::ColorId id);
    void gone(); // The colour was deleted
    void resized();

private:
    const Swatch *swatch() const;
    QColor editedColour(const Swatch &s) const;
    void load();
    void countUse();
    void showUse();
    void store(const Swatch &s, bool finished);

    Document *m_doc;
    Uid m_palette;
    ColorId m_id;
    bool m_loading = false;
    int m_serial = 0;

    QLineEdit *m_name = nullptr;
    kit::PillRow *m_type = nullptr;
    GradientBar *m_gradient = nullptr;
    kit::SliderBar *m_angle = nullptr;
    ColourWheel *m_wheel = nullptr;
    ColourSliders *m_sliders = nullptr;
    kit::Toggle *m_protect = nullptr;
    QLabel *m_use = nullptr;
    QTimer m_useTimer;
    QVector<std::pair<Uid, QString>> m_useTodo;
    int m_useNext = 0;
    int m_objects = 0, m_objectDrawings = 0, m_paintedDrawings = 0;
};

} // namespace wp
