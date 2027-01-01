#pragma once

// Menus opened with a pen or finger show beside the writing hand, not under it:
// a right-handed artist gets them to the left of the tip, a left-handed one to
// the right. Menus opened with a mouse are left where Qt puts them.

#include <QElapsedTimer>
#include <QObject>
#include <QPoint>
#include <QRect>

namespace wp {

class HandSide : public QObject {
    Q_OBJECT

public:
    explicit HandSide(QObject *parent = nullptr)
        : QObject(parent)
    {
    }
    static bool leftHanded();
    static void setLeftHanded(bool left);
    // Where a menu of `size` opened at `at` goes: away from the hand if it fits
    // on that side of `screen`, else on the other.
    static QPoint beside(const QPoint &at, const QSize &size, const QRect &screen, bool leftHanded);

    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QElapsedTimer m_touched; // Since a pen or finger was last put down
    QPoint m_at; // ... and where (global)
};

} // namespace wp
