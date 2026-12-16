#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QTimer>

class QSettings;

#include <optional>

namespace wp {

class CanvasView;
class QuickOverlay;
class RadialMenu;
class Tool;
class ToolManager;

// Pure helpers of the drag gestures (tested without a canvas).
namespace quickresize {
    constexpr double kMinSize = 0.5;
    constexpr double kMaxSize = 300.0;
    // New brush size after dragging `dx` view pixels horizontally (exponential,
    // so small brushes stay controllable).
    double dragSize(double startSize, double dx);
    // New opacity (0.01..1) after dragging `dx` pixels; 200 px cover the range.
    double dragOpacity(double startOpacity, double dx);
    // Current size / opacity of a tool through its brush API (Tool::hasBrushSize,
    // hasBrushOpacity); nullopt when the tool has none.
    std::optional<double> sizeOf(Tool *tool);
    std::optional<double> opacityOf(Tool *tool);
    // Sets them (clamped by the tool).
    void setSize(Tool *tool, double size);
    void setOpacity(Tool *tool, double opacity);
} // namespace quickresize

// Canvas gestures implemented as an event filter on the CanvasView:
//   Tab (hold) or pen/right button (hold > 250 ms)  radial tool menu
//   Ctrl+Alt + drag                                  brush size
//   Ctrl+Alt+Shift + drag                            brush opacity
//   R (hold) + drag                                  rotate the view
class CanvasInteraction : public QObject {
    Q_OBJECT

public:
    CanvasInteraction(CanvasView *canvas, ToolManager *tools, QSettings *settings,
        QObject *parent = nullptr);

    RadialMenu *radialMenu() const { return m_radial; }
    // Shows the radial menu centred on the pointer (as Tab does).
    void openRadial();
    void assignCurrentToolToSlot(int slot);
    void resetRadialSlots();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum class Drag {
        None,
        Size,
        Opacity,
        Rotate,
    };

    bool handlePointer(QEvent *event, const QPointF &pos, Qt::MouseButton button,
        Qt::MouseButtons buttons, Qt::KeyboardModifiers mods, bool press, bool release);
    void beginDrag(Drag kind, const QPointF &pos);
    void updateDrag(const QPointF &pos, Qt::KeyboardModifiers mods);
    void endDrag();
    void closeRadial(bool choose);
    void saveSlots();

    QPointer<CanvasView> m_canvas;
    QPointer<ToolManager> m_tools;
    QSettings *m_settings;
    RadialMenu *m_radial = nullptr;
    QuickOverlay *m_overlay = nullptr;

    Drag m_drag = Drag::None;
    QPointF m_dragStart;
    double m_dragValue = 0; // Size, opacity or rotation at the start
    double m_dragAngle = 0;
    QPointer<Tool> m_dragTool;
    bool m_rotateKey = false;
    bool m_tabHeld = false;
    QTimer m_holdTimer; // Pen button / right button long press
    bool m_holdPending = false;
};

} // namespace wp
