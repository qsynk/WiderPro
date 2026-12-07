#pragma once

#include "app/Theme.h"

#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QSignalBlocker>
#include <QToolButton>
#include <QWidget>

#include <cmath>

namespace wp {

// A spin box with a small keyframe toggle button next to it. The key button is
// "on" (checked, keyframe coloured) when a key exists at the current frame, and
// dimmed when the channel is animated but has no key here.
class KeyedSpin : public QWidget {
    Q_OBJECT

public:
    KeyedSpin(double min, double max, int decimals, const QString &suffix,
        QWidget *parent = nullptr, bool withKey = true)
        : QWidget(parent)
        , m_spin(new QDoubleSpinBox(this))
    {
        auto *h = new QHBoxLayout(this);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(4);
        m_spin->setRange(min, max);
        m_spin->setDecimals(decimals);
        m_spin->setSingleStep(decimals > 0 ? std::pow(10.0, -decimals) * 10 : 1);
        m_spin->setKeyboardTracking(false);
        m_spin->setSuffix(suffix);
        m_spin->setAccelerated(true);
        h->addWidget(m_spin, 1);
        if (withKey) {
            m_key = new QToolButton(this);
            m_key->setCheckable(true);
            m_key->setAutoRaise(true);
            m_key->setFixedSize(22, 22);
            m_key->setIcon(icon(QStringLiteral("actions/keyframe")));
            if (m_key->icon().isNull())
                m_key->setText(QStringLiteral("◆"));
            m_key->setToolTip(tr("Add or remove a keyframe at the current frame"));
            h->addWidget(m_key);
            connect(m_key, &QToolButton::clicked, this, [this]() {
                // The visual state is driven by the document; restore it until it answers.
                const bool was = !m_key->isChecked();
                QSignalBlocker b(m_key);
                m_key->setChecked(was);
                emit keyToggled();
            });
        }
        connect(m_spin, &QDoubleSpinBox::valueChanged, this, [this](double v) {
            if (!m_quiet)
                emit valueEdited(v);
        });
    }

    QDoubleSpinBox *spin() const { return m_spin; }
    QToolButton *keyButton() const { return m_key; }
    double value() const { return m_spin->value(); }

    // Updates the display without emitting valueEdited().
    void setDisplay(double value, bool keyed, bool animated)
    {
        m_quiet = true;
        m_spin->setValue(value);
        m_quiet = false;
        if (m_key) {
            QSignalBlocker b(m_key);
            m_key->setChecked(keyed);
            m_key->setToolTip(keyed ? tr("Remove the keyframe at this frame")
                                    : tr("Add a keyframe at this frame"));
            QString style;
            if (keyed)
                style = QStringLiteral("QToolButton:checked { color: %1; background: transparent; }")
                            .arg(Theme::colors().keyframe.name());
            else if (animated)
                style = QStringLiteral("QToolButton { color: %1; }")
                            .arg(Theme::colors().textDim.name());
            m_key->setStyleSheet(style);
        }
    }

signals:
    void valueEdited(double value);
    void keyToggled();

private:
    QDoubleSpinBox *m_spin;
    QToolButton *m_key = nullptr;
    bool m_quiet = false;
};

// Sets the look of a colour button created by OptionsForm::addColor().
inline void setColorButton(QWidget *button, const QColor &c)
{
    if (!button)
        return;
    button->setStyleSheet(
        QStringLiteral("QToolButton { background: %1; border: 1px solid %2; border-radius: 4px; }")
            .arg(c.name(QColor::HexArgb), Theme::colors().border.name()));
    button->setProperty("color", c);
}

} // namespace wp
