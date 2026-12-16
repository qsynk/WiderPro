#pragma once

#include <QPointer>
#include <QVector>
#include <QWidget>

class QLabel;

namespace wp {

class Tool;
class ToolManager;

namespace cspui {

    // Logarithmic brush size scale shared by the slider and the tests. The
    // slider position is 0 (smallest) .. 1 (largest).
    constexpr double kMinBrushSize = 0.5;
    double sizeToPosition(double size, double maxSize);
    double positionToSize(double position, double maxSize);
    // Brush Size palette of Clip Studio: 1, 2, 3, 5, 8, 12, 20, 30, 50, 80, 120, 200 px.
    const QVector<double> &presetSizes();
    // Size shown in the label ("12", "0.8").
    QString formatSize(double size);

    // A slim vertical slider drawn to match the dark theme. value() is 0..1,
    // 1 at the top. valueChanged() is emitted for user changes only.
    class VerticalSlider : public QWidget {
        Q_OBJECT

    public:
        explicit VerticalSlider(QWidget *parent = nullptr);

        double value() const { return m_value; }
        void setValue(double v); // Quiet: no signal
        QSize sizeHint() const override { return { 28, 160 }; }
        QSize minimumSizeHint() const override { return { 28, 60 }; }

    signals:
        void valueChanged(double value);

    protected:
        void paintEvent(QPaintEvent *event) override;
        void mousePressEvent(QMouseEvent *event) override;
        void mouseMoveEvent(QMouseEvent *event) override;
        void wheelEvent(QWheelEvent *event) override;

    private:
        QRectF track() const;
        void setFromY(double y);

        double m_value = 0;
    };

} // namespace cspui

// Slim column between the tool rail and the canvas with a brush size and an
// opacity slider bound to the current tool (Tool brush API).
class ToolSliders : public QWidget {
    Q_OBJECT

public:
    explicit ToolSliders(ToolManager *tools = nullptr, QWidget *parent = nullptr);

    void setToolManager(ToolManager *tools);
    // Binds the sliders to one tool directly (tests, or tools not in a manager).
    void bindTool(Tool *tool);
    Tool *tool() const { return m_tool; }

    cspui::VerticalSlider *sizeSlider() const { return m_size; }
    cspui::VerticalSlider *opacitySlider() const { return m_opacity; }
    QString sizeText() const;
    QString opacityText() const;
    void showPresets(); // Opens the quick size list below the size label

    QSize sizeHint() const override { return { 44, 400 }; }

private:
    void refresh();
    void onSizeSlider(double position);
    void onOpacitySlider(double position);

    QPointer<ToolManager> m_manager;
    QPointer<Tool> m_tool;
    QLabel *m_sizeLabel = nullptr;
    QLabel *m_opacityLabel = nullptr;
    cspui::VerticalSlider *m_size = nullptr;
    cspui::VerticalSlider *m_opacity = nullptr;
    QWidget *m_sizeButton = nullptr;
    bool m_updating = false;
};

} // namespace wp
