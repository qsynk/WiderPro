#pragma once

// Where a brush is tried out: draws with it at once, with the pen's pressure
// and tilt, on a light or a dark ground.

#include "core/BrushPreset.h"
#include "core/Drawing.h"

#include <QElapsedTimer>
#include <QWidget>

#include <memory>

namespace wp {

class RasterBrushStroke;

class TestPad : public QWidget {
    Q_OBJECT

public:
    explicit TestPad(QWidget *parent = nullptr);
    ~TestPad() override;

    void setPreset(const BrushPreset &preset);
    void setDark(bool dark); // Also clears
    bool isDark() const { return m_dark; }
    void clear();
    // What has been drawn, without the ground.
    const QImage &drawing() const { return m_canvas.image(); }

    QSize sizeHint() const override { return { 360, 360 }; }
    QSize minimumSizeHint() const override { return { 220, 180 }; }

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void tabletEvent(QTabletEvent *event) override;

private:
    void press(const PenSample &s);
    void move(const PenSample &s);
    void release();
    void fit(); // The drawing follows the size of the widget
    void fillBackdrop(); // Something to smudge, blur or erase
    PenSample sample(const QPointF &pos, double pressure) const;
    void changed();

    BrushPreset m_preset;
    BitmapCanvas m_canvas;
    std::unique_ptr<RasterBrushStroke> m_stroke;
    QElapsedTimer m_clock;
    bool m_dark = false;
    bool m_tablet = false; // The stroke comes from a pen: mouse events it makes are left out
};

} // namespace wp
