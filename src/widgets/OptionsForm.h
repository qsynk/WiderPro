#pragma once

#include <QColor>
#include <QStringList>
#include <QWidget>

#include <functional>

class QFormLayout;
class QVBoxLayout;
class QSlider;
class QDoubleSpinBox;
class QCheckBox;
class QComboBox;
class QLabel;

namespace wp {

class SliderSpin;

// Compact form for tool options and property panels, so every panel looks
// the same. Each add* call wires the control to a callback.
class OptionsForm : public QWidget {
    Q_OBJECT

public:
    explicit OptionsForm(QWidget *parent = nullptr);

    void addSection(const QString &title);
    SliderSpin *addSlider(const QString &label, double min, double max, double value, int decimals,
        const std::function<void(double)> &onChange, const QString &suffix = {});
    QCheckBox *addCheck(const QString &label, bool value, const std::function<void(bool)> &onChange,
        const QString &tooltip = {});
    QComboBox *addCombo(const QString &label, const QStringList &items, int index,
        const std::function<void(int)> &onChange);
    // A row of exclusive icon/text buttons (e.g. modes). Returns nothing; use refresh callbacks.
    void addButtonRow(const QString &label, const QStringList &texts, int checked,
        const std::function<void(int)> &onChange, const QStringList &icons = {});
    QWidget *addColor(const QString &label, const QColor &value,
        const std::function<void(const QColor &)> &onChange);
    void addWidget(const QString &label, QWidget *widget);
    void addFullWidthWidget(QWidget *widget);
    QLabel *addNote(const QString &text);
    void addStretch();

private:
    QVBoxLayout *m_root;
    QFormLayout *m_form;
};

// Horizontal slider with a linked spin box.
class SliderSpin : public QWidget {
    Q_OBJECT

public:
    SliderSpin(double min, double max, double value, int decimals, QWidget *parent = nullptr);
    double value() const { return m_value; }
    void setValue(double value); // No signal
    void setSuffix(const QString &suffix);

signals:
    void valueChanged(double value);

private:
    QSlider *m_slider;
    QDoubleSpinBox *m_spin;
    double m_min, m_max, m_value;
    int m_decimals;
};

} // namespace wp
