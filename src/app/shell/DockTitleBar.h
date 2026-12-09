#pragma once

#include <QWidget>

class QDockWidget;
class QLabel;
class QToolButton;

namespace wp {

// Minimal 28 px dock title: the panel name and float / close buttons.
// Installed with QDockWidget::setTitleBarWidget(). Mouse events are left to
// the dock so dragging the title still moves the panel.
class DockTitleBar : public QWidget {
    Q_OBJECT

public:
    explicit DockTitleBar(QDockWidget *dock);

    QSize sizeHint() const override { return QSize(100, 28); }
    QSize minimumSizeHint() const override { return QSize(40, 28); }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void refresh();

    QDockWidget *m_dock;
    QLabel *m_title;
    QToolButton *m_float;
    QToolButton *m_close;
};

} // namespace wp
