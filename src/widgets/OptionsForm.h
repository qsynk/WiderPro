#pragma once

#include "widgets/kit/Kit.h"

#include <QColor>
#include <QStringList>
#include <QWidget>

#include <functional>

class QVBoxLayout;
class QCheckBox;
class QComboBox;
class QLabel;

namespace wp {

// The slider row of kit::SliderBar without a name of its own.
class SliderSpin : public kit::SliderBar {
    Q_OBJECT

public:
    SliderSpin(double min, double max, double value, int decimals, QWidget *parent = nullptr)
        : kit::SliderBar(QString(), min, max, value, decimals, parent)
    {
    }
};

// The settings of a tool, layer or effect: one row each, made of the controls
// in widgets/kit, so every card and panel looks and works the same. Each add*
// call wires the control to a callback.
class OptionsForm : public QWidget {
    Q_OBJECT

public:
    explicit OptionsForm(QWidget *parent = nullptr);

    // Rows added after this belong to the section, which the user can fold.
    // What is folded is remembered by title.
    void addSection(const QString &title, bool folded = false);
    SliderSpin *addSlider(const QString &label, double min, double max, double value, int decimals,
        const std::function<void(double)> &onChange, const QString &suffix = {});
    QCheckBox *addCheck(const QString &label, bool value, const std::function<void(bool)> &onChange,
        const QString &tooltip = {});
    // Shows few short choices side by side and many in a list.
    QComboBox *addCombo(const QString &label, const QStringList &items, int index,
        const std::function<void(int)> &onChange);
    // A row of choices of which one is on, with icons if given.
    kit::PillRow *addButtonRow(const QString &label, const QStringList &texts, int checked,
        const std::function<void(int)> &onChange, const QStringList &icons = {});
    QWidget *addColor(const QString &label, const QColor &value,
        const std::function<void(const QColor &)> &onChange);
    void addWidget(const QString &label, QWidget *widget);
    void addFullWidthWidget(QWidget *widget);
    QLabel *addNote(const QString &text);
    void addStretch();

private:
    void addRow(QWidget *row);

    QVBoxLayout *m_root;
    QVBoxLayout *m_rows; // Of the current section
};

} // namespace wp
