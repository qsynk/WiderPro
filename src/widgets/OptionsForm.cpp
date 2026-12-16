#include "widgets/OptionsForm.h"

#include "app/Theme.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>

#include <cmath>

namespace wp {

OptionsForm::OptionsForm(QWidget *parent)
    : QWidget(parent)
    , m_root(new QVBoxLayout(this))
    , m_form(new QFormLayout)
{
    m_root->setContentsMargins(10, 8, 10, 8);
    m_root->setSpacing(6);
    m_form->setContentsMargins(0, 0, 0, 0);
    m_form->setHorizontalSpacing(10);
    m_form->setVerticalSpacing(6);
    m_form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_root->addLayout(m_form);
}

void OptionsForm::addSection(const QString &title)
{
    auto *l = new QLabel(title.toUpper(), this);
    l->setProperty("dim", true);
    QFont f = l->font();
    f.setPointSizeF(f.pointSizeF() * 0.85);
    f.setBold(true);
    f.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);
    l->setFont(f);
    l->setContentsMargins(0, m_form->rowCount() ? 8 : 0, 0, 0);
    m_form->addRow(l);
}

SliderSpin *OptionsForm::addSlider(const QString &label, double min, double max, double value,
    int decimals, const std::function<void(double)> &onChange, const QString &suffix)
{
    auto *s = new SliderSpin(min, max, value, decimals, this);
    if (!suffix.isEmpty())
        s->setSuffix(suffix);
    connect(s, &SliderSpin::valueChanged, this, [onChange](double v) { onChange(v); });
    m_form->addRow(label, s);
    return s;
}

QCheckBox *OptionsForm::addCheck(const QString &label, bool value,
    const std::function<void(bool)> &onChange, const QString &tooltip)
{
    auto *c = new QCheckBox(label, this);
    c->setChecked(value);
    if (!tooltip.isEmpty())
        c->setToolTip(tooltip);
    connect(c, &QCheckBox::toggled, this, [onChange](bool v) { onChange(v); });
    m_form->addRow(c);
    return c;
}

QComboBox *OptionsForm::addCombo(const QString &label, const QStringList &items, int index,
    const std::function<void(int)> &onChange)
{
    auto *c = new QComboBox(this);
    c->addItems(items);
    c->setCurrentIndex(index);
    connect(c, &QComboBox::currentIndexChanged, this, [onChange](int i) { onChange(i); });
    m_form->addRow(label, c);
    return c;
}

void OptionsForm::addButtonRow(const QString &label, const QStringList &texts, int checked,
    const std::function<void(int)> &onChange, const QStringList &icons)
{
    auto *row = new QWidget(this);
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(2);
    auto *group = new QButtonGroup(row);
    group->setExclusive(true);
    for (int i = 0; i < texts.size(); ++i) {
        auto *b = new QToolButton(row);
        b->setCheckable(true);
        b->setChecked(i == checked);
        if (i < icons.size() && !icons[i].isEmpty()) {
            b->setIcon(icon(icons[i]));
            b->setToolTip(texts[i]);
        } else {
            b->setText(texts[i]);
        }
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        group->addButton(b, i);
        h->addWidget(b);
    }
    connect(group, &QButtonGroup::idClicked, row, [onChange](int id) { onChange(id); });
    m_form->addRow(label, row);
}

QWidget *OptionsForm::addColor(
    const QString &label, const QColor &value, const std::function<void(const QColor &)> &onChange)
{
    auto *b = new QToolButton(this);
    b->setFixedSize(40, 22);
    auto paint = [b](const QColor &c) {
        b->setStyleSheet(QStringLiteral(
            "QToolButton { background: %1; border: 1px solid %2; border-radius: 4px; }")
                             .arg(c.name(QColor::HexArgb), Theme::colors().border.name()));
        b->setProperty("color", c);
    };
    paint(value);
    // The border colour comes from the theme: repaint it on a theme switch.
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, b,
        [b, paint]() { paint(b->property("color").value<QColor>()); });
    connect(b, &QToolButton::clicked, this, [b, paint, onChange]() {
        const QColor c = QColorDialog::getColor(
            b->property("color").value<QColor>(), b, QString(), QColorDialog::ShowAlphaChannel);
        if (c.isValid()) {
            paint(c);
            onChange(c);
        }
    });
    m_form->addRow(label, b);
    return b;
}

void OptionsForm::addWidget(const QString &label, QWidget *widget)
{
    widget->setParent(this);
    m_form->addRow(label, widget);
}

void OptionsForm::addFullWidthWidget(QWidget *widget)
{
    widget->setParent(this);
    m_form->addRow(widget);
}

QLabel *OptionsForm::addNote(const QString &text)
{
    auto *l = new QLabel(text, this);
    l->setWordWrap(true);
    l->setProperty("dim", true);
    m_form->addRow(l);
    return l;
}

void OptionsForm::addStretch()
{
    m_root->addStretch(1);
}

// ---------------------------------------------------------------------------

SliderSpin::SliderSpin(double min, double max, double value, int decimals, QWidget *parent)
    : QWidget(parent)
    , m_slider(new QSlider(Qt::Horizontal, this))
    , m_spin(new QDoubleSpinBox(this))
    , m_min(min)
    , m_max(max)
    , m_value(value)
    , m_decimals(decimals)
{
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(6);
    m_slider->setRange(0, 1000);
    m_spin->setRange(min, max);
    m_spin->setDecimals(decimals);
    m_spin->setSingleStep(decimals > 0 ? std::pow(10.0, -decimals) * 10 : 1);
    m_spin->setFixedWidth(66);
    m_spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_spin->setKeyboardTracking(false);
    h->addWidget(m_slider, 1);
    h->addWidget(m_spin);
    setValue(value);
    connect(m_slider, &QSlider::valueChanged, this, [this](int v) {
        const double val = m_min + (m_max - m_min) * v / 1000.0;
        const double rounded
            = std::round(val * std::pow(10, m_decimals)) / std::pow(10, m_decimals);
        if (std::abs(rounded - m_value) < 1e-9)
            return;
        m_value = rounded;
        QSignalBlocker b(m_spin);
        m_spin->setValue(rounded);
        emit valueChanged(rounded);
    });
    connect(m_spin, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (std::abs(v - m_value) < 1e-9)
            return;
        m_value = v;
        QSignalBlocker b(m_slider);
        m_slider->setValue(int(std::lround((v - m_min) / (m_max - m_min) * 1000.0)));
        emit valueChanged(v);
    });
}

void SliderSpin::setValue(double value)
{
    m_value = std::clamp(value, m_min, m_max);
    QSignalBlocker b1(m_slider), b2(m_spin);
    m_spin->setValue(m_value);
    m_slider->setValue(
        m_max > m_min ? int(std::lround((m_value - m_min) / (m_max - m_min) * 1000.0)) : 0);
}

void SliderSpin::setSuffix(const QString &suffix)
{
    m_spin->setSuffix(suffix);
}

} // namespace wp
