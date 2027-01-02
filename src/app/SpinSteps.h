#pragma once

#include <QAbstractSpinBox>
#include <QKeyEvent>
#include <QObject>

namespace wp {

// Shift with the arrow keys takes ten steps in every number box.
class SpinSteps : public QObject {
public:
    using QObject::QObject;

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() != QEvent::KeyPress)
            return false;
        auto *box = qobject_cast<QAbstractSpinBox *>(watched);
        const auto *key = static_cast<QKeyEvent *>(event);
        if (!box || box->isReadOnly() || !(key->modifiers() & Qt::ShiftModifier)
            || (key->key() != Qt::Key_Up && key->key() != Qt::Key_Down))
            return false;
        box->interpretText();
        box->stepBy(key->key() == Qt::Key_Up ? 10 : -10);
        return true;
    }
};

} // namespace wp
