#include "app/shell/BarWidgets.h"

#include "app/Theme.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QSlider>
#include <QToolButton>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {
    constexpr int kSliderSteps = 1000;
}

BarSlider::BarSlider(const QString &label, double min, double max, double value, int decimals,
    const QString &suffix, double gamma, QWidget *parent)
    : QWidget(parent)
    , m_slider(new QSlider(Qt::Horizontal, this))
    , m_spin(new QDoubleSpinBox(this))
    , m_min(min)
    , m_max(max)
    , m_value(value)
    , m_gamma(std::max(0.1, gamma))
{
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(6);
    if (!label.isEmpty()) {
        auto *l = new QLabel(label, this);
        l->setProperty("dim", true);
        h->addWidget(l);
    }
    m_slider->setRange(0, kSliderSteps);
    m_slider->setFixedWidth(88);
    m_slider->setFixedHeight(26);
    h->addWidget(m_slider);

    m_spin->setRange(min, max);
    m_spin->setDecimals(decimals);
    m_spin->setSuffix(suffix);
    m_spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_spin->setKeyboardTracking(false);
    m_spin->setFixedHeight(26);
    m_spin->setFixedWidth(decimals > 0 ? 70 : 60);
    m_spin->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    h->addWidget(m_spin);

    setValue(value);
    connect(m_slider, &QSlider::valueChanged, this, [this](int pos) { fromSlider(pos); });
    connect(m_spin, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        m_value = v;
        QSignalBlocker b(m_slider);
        m_slider->setValue(toSlider(v));
        emit valueChanged(v);
    });
}

int BarSlider::toSlider(double value) const
{
    const double t = std::clamp((value - m_min) / std::max(1e-9, m_max - m_min), 0.0, 1.0);
    return int(std::lround(std::pow(t, 1.0 / m_gamma) * kSliderSteps));
}

void BarSlider::fromSlider(int pos)
{
    const double t = std::pow(double(pos) / kSliderSteps, m_gamma);
    setSpinValue(m_min + t * (m_max - m_min));
    emit valueChanged(m_value);
}

void BarSlider::setSpinValue(double value)
{
    QSignalBlocker b(m_spin);
    m_spin->setValue(value);
    m_value = m_spin->value(); // Rounded to the shown precision
}

void BarSlider::setValue(double value)
{
    value = std::clamp(value, m_min, m_max);
    QSignalBlocker b(m_slider);
    m_slider->setValue(toSlider(value));
    setSpinValue(value);
}

void BarSlider::setSliderWidth(int px)
{
    m_slider->setFixedWidth(px);
}

QToolButton *makeBarButton(
    const QString &iconName, const QString &tooltip, bool checkable, QWidget *parent)
{
    auto *b = new QToolButton(parent);
    b->setIcon(icon(iconName));
    b->setIconSize(QSize(20, 20));
    b->setFixedSize(26, 26);
    b->setCheckable(checkable);
    b->setAutoRaise(true);
    b->setToolTip(tooltip);
    b->setFocusPolicy(Qt::NoFocus);
    QObject::connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, b,
        [b, iconName]() { b->setIcon(icon(iconName)); });
    return b;
}

QFrame *makeBarSeparator(QWidget *parent)
{
    auto *f = new QFrame(parent);
    f->setObjectName(QStringLiteral("barSeparator"));
    f->setFixedSize(1, 18);
    return f;
}

QWidget *makeBarCombo(const QString &label, const QStringList &items, int index,
    const std::function<void(int)> &onChange, QComboBox **comboOut, QWidget *parent)
{
    auto *w = new QWidget(parent);
    auto *h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(6);
    if (!label.isEmpty()) {
        auto *l = new QLabel(label, w);
        l->setProperty("dim", true);
        h->addWidget(l);
    }
    auto *c = new QComboBox(w);
    c->addItems(items);
    c->setCurrentIndex(index);
    c->setFixedHeight(26);
    c->setFocusPolicy(Qt::NoFocus);
    QObject::connect(c, &QComboBox::activated, w, [onChange](int i) { onChange(i); });
    h->addWidget(c);
    if (comboOut)
        *comboOut = c;
    return w;
}

} // namespace wp
