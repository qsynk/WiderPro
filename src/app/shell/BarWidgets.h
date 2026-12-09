#pragma once

#include <QFrame>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <functional>

class QComboBox;
class QDoubleSpinBox;

class QSlider;
class QToolButton;

namespace wp {

// Small building blocks for single-row option bars (tool options bar, top
// bar). Every control is 26 px high, see DESIGN-v2 section 2.

// Label + slider + number box in one compact widget. `gamma` > 1 gives the
// low end of the range more slider travel (useful for brush sizes).
class BarSlider : public QWidget {
    Q_OBJECT

public:
    BarSlider(const QString &label, double min, double max, double value, int decimals,
        const QString &suffix = {}, double gamma = 1.0, QWidget *parent = nullptr);

    double value() const { return m_value; }
    void setValue(double value); // Does not emit valueChanged
    void setSliderWidth(int px);

signals:
    void valueChanged(double value);

private:
    void fromSlider(int pos);
    int toSlider(double value) const;
    void setSpinValue(double value);

    QSlider *m_slider;
    QDoubleSpinBox *m_spin;
    double m_min, m_max, m_value, m_gamma;
};

// A 26 px checkable (or plain) icon button for bars.
QToolButton *makeBarButton(
    const QString &iconName, const QString &tooltip, bool checkable, QWidget *parent);
// Vertical hairline between groups of controls.
QFrame *makeBarSeparator(QWidget *parent);
// Compact combo box with a leading label.
QWidget *makeBarCombo(const QString &label, const QStringList &items, int index,
    const std::function<void(int)> &onChange, QComboBox **comboOut, QWidget *parent);

} // namespace wp
