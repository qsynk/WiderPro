#pragma once

#include "core/Drawing.h"

#include <QObject>
#include <QPointF>
#include <QString>
#include <QTimer>
#include <QVector>

namespace wp {

// "Hold to shape": the pen stays still at the end of a stroke and the stroke
// becomes a clean shape. While the pen is still down, moving it scales and turns
// the shape.
namespace holdshape {

enum class Kind { None, Line, Arc, Curve, Corners, Ellipse, Rectangle, Polygon };

struct Fit {
    Kind kind = Kind::None;
    QVector<QPointF> points; // Outline, densely sampled, stage units
    bool closed = false;
    bool isValid() const { return kind != Kind::None; }
};

// The clean shape that fits the drawn points best; None when nothing does.
// `pixel` is the size of one screen pixel in stage units.
Fit fit(const QVector<QPointF> &points, double pixel = 1.0);

QString kindName(Kind k);

int holdTimeMs(); // How long the pen has to stay still (all drawing tools)
void setHoldTimeMs(int ms);

} // namespace holdshape

// Watches one stroke: notices the pause, holds the fitted shape and applies the
// scale and turn of the pointer to it.
class HoldShape : public QObject {
    Q_OBJECT

public:
    explicit HoldShape(QObject *parent = nullptr);

    // A new stroke starts at `pos`. Nothing happens while `enabled` is false.
    void begin(const QPointF &pos, double pixel, bool enabled);
    // The pen moved. True: the shape is held and took the movement (the tool
    // adds no more points; `changed` has been emitted).
    bool move(const QPointF &pos);
    void end();

    // Call from the slot of `paused` with the stroke so far. True when the
    // stroke became a shape.
    bool snap(const QVector<StrokePoint> &stroke);
    bool isHeld() const { return m_held; }
    holdshape::Kind kind() const { return m_fit.kind; }
    // The held shape, scaled and turned: pressure and tilt are those of the
    // pen's stroke (their median, so that the line is even).
    QVector<StrokePoint> points() const;
    bool isClosed() const { return m_fit.closed; }

signals:
    void paused();
    void changed();

private:
    QTimer m_timer;
    QVector<QPointF> m_path; // As the pen moved: smoothing would cut the corners
    holdshape::Fit m_fit;
    StrokePoint m_pen;
    QPointF m_last;
    QPointF m_pivot;
    QPointF m_grab; // Where the shape is held
    QPointF m_rest; // Pointer position when the shape appeared
    double m_pixel = 1.0;
    double m_scale = 1.0;
    double m_angle = 0.0;
    bool m_armed = false;
    bool m_held = false;
};

} // namespace wp
