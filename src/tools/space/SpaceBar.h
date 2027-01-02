#pragma once

// The slim bar of the 3D tool on the canvas: what dragging does, the view, and
// adding things. Everything else is in the 3D panel, one click away.

#include <QWidget>

class QHBoxLayout;

namespace wp {
class CanvasView;
namespace kit {
    class IconButton;
}
}

namespace wp::space {

class SpaceTool;

class SpaceBar : public QWidget {
    Q_OBJECT

public:
    explicit SpaceBar(SpaceTool &tool);
    // Sits over the top of the canvas and follows its size.
    void attach(CanvasView *canvas);
    void sync();

protected:
    void paintEvent(QPaintEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    kit::IconButton *button(const QString &icon, const QString &tip);
    void place();

    SpaceTool &m_tool;
    CanvasView *m_canvas = nullptr;
    QHBoxLayout *m_row;
    kit::IconButton *m_modes[5] {};
    kit::IconButton *m_elements[3] {};
    kit::IconButton *m_box = nullptr;
    QWidget *m_parts = nullptr;
    kit::IconButton *m_grid = nullptr, *m_free = nullptr;
};

} // namespace wp::space
