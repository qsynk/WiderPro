#pragma once

#include <QAbstractButton>

class QMenu;

namespace wp::agent {
// The button in the top bar: a red dot, and while recording the running time.
// A click starts or stops, the small arrow opens the menu.
class RecordButton : public QAbstractButton {
    Q_OBJECT
public:
    enum class State { Idle, Recording, Paused };
    explicit RecordButton(QWidget *parent = nullptr);
    void setState(State state, qint64 seconds);
    State state() const { return m_state; }
    QMenu *menu() const { return m_menu; }
    QString text() const;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    QRect arrow() const;
    void openMenu();
    State m_state = State::Idle;
    qint64 m_seconds = 0;
    QMenu *m_menu;
    bool m_arrowPressed = false;
};
}
