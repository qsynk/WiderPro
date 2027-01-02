#pragma once

#include <QTimer>
#include <QWidget>

namespace wp {

class ProjectTabs;

// The open projects side by side in the top bar. A click shows one, the cross
// or the middle button closes it, dragging changes the order. Layers dragged
// from the Layers panel onto a tab are copied into that project.
class TabStrip : public QWidget {
    Q_OBJECT

public:
    explicit TabStrip(QWidget *parent = nullptr);
    void setTabs(ProjectTabs *tabs);

    QRect tabRect(int index) const;
    QRect closeRect(int index) const;
    int tabAt(const QPoint &pos) const; // -1: none

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void newRequested();
    void infoRequested(); // About the project in front
    void layersDropped(int index, const QByteArray &uids);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    bool event(QEvent *event) override;

private:
    int tabWidth() const;
    int plusLeft() const;
    QRect plusRect() const;
    int firstShown() const;
    void hover(const QPoint &pos);
    void showAll(); // A list, for more projects than fit

    ProjectTabs *m_tabs = nullptr;
    int m_hover = -1; // count(): the plus
    bool m_hoverClose = false;
    int m_pressed = -1;
    bool m_pressedClose = false, m_dragging = false;
    QPoint m_pressPos;
    int m_dragX = 0;
    int m_over = -1; // Something is dragged over this one
    QTimer m_overTimer; // Resting there shows the project
};

} // namespace wp
