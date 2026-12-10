#pragma once

#include "app/shell/BarWidgets.h"

#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>
#include <QWidget>

#include <functional>

namespace wp::bar {

// Empty single-row container for a tool's options bar (10 px between groups).
inline QWidget *row(QWidget *parent, QHBoxLayout **layoutOut)
{
    auto *w = new QWidget(parent);
    auto *h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(10);
    *layoutOut = h;
    return w;
}

// Checkable icon button wired to a callback.
inline QToolButton *toggle(QWidget *parent, const QString &icon, const QString &tip, bool on,
    const std::function<void(bool)> &cb)
{
    QToolButton *b = makeBarButton(icon, tip, true, parent);
    b->setChecked(on);
    QObject::connect(b, &QToolButton::toggled, parent, [cb](bool v) { cb(v); });
    return b;
}

// Compact "X [ 12.0 px ]" number box, 26 px high.
inline QWidget *spin(QWidget *parent, const QString &label, double min, double max, double value,
    int decimals, const QString &suffix, int boxWidth, const std::function<void(double)> &cb,
    QDoubleSpinBox **spinOut = nullptr)
{
    auto *w = new QWidget(parent);
    auto *h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(4);
    auto *l = new QLabel(label, w);
    l->setProperty("dim", true);
    h->addWidget(l);
    auto *s = new QDoubleSpinBox(w);
    s->setRange(min, max);
    s->setDecimals(decimals);
    s->setSuffix(suffix);
    s->setValue(value);
    s->setButtonSymbols(QAbstractSpinBox::NoButtons);
    s->setKeyboardTracking(false);
    s->setFixedSize(boxWidth, 26);
    s->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    QObject::connect(s, &QDoubleSpinBox::valueChanged, w, [cb](double v) { cb(v); });
    h->addWidget(s);
    if (spinOut)
        *spinOut = s;
    return w;
}

} // namespace wp::bar
