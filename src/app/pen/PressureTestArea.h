#pragma once

#include "core/BrushPreset.h"

#include <QElapsedTimer>
#include <QString>
#include <QPointF>
#include <QVector>
#include <QWidget>

namespace wp {

// What the pen says right now, for the readout beside the test area.
struct PenReading {
    double pressure = 0, tiltX = 0, tiltY = 0, rotation = 0;
    double speed = 0; // Pixels per second
    Qt::MouseButtons buttons; // The tip (left) and the side buttons
    bool eraserEnd = false;
    QString device;
};

// Draw with the pen to try the pressure curve: the stroke width follows the
// mapped pressure. Reports the raw pressures of finished tablet strokes (for
// "Adjust by drawing") and the live pen pressure (hover and drawing).
class PressureTestArea : public QWidget {
    Q_OBJECT

public:
    explicit PressureTestArea(QWidget *parent = nullptr);
    void setCurve(const ResponseCurve &curve);
    void clear();
    int strokeCount() const { return int(m_strokes.size()); }
    QSize sizeHint() const override { return { 260, 140 }; }

signals:
    // Raw pressures of one finished stroke (tablet only, untrimmed).
    void strokeFinished(const QVector<double> &rawPressures);
    // Raw pressure while the pen is over the area (0 hovering); -1 when it left.
    void livePressure(double raw);
    void reading(const wp::PenReading &now);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void tabletEvent(QTabletEvent *e) override;
    void leaveEvent(QEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *) override { clear(); }

private:
    struct Dab {
        QPointF pos;
        double pressure;
    };
    void addPoint(const QPointF &p, double rawPressure, bool newStroke);
    void endStroke();
    ResponseCurve m_curve;
    QVector<QVector<Dab>> m_strokes;
    bool m_drawing = false;
    bool m_tablet = false;
    QElapsedTimer m_pressClock; // Since the last tablet press (double-click detection)
    QPointF m_lastPress;
    QPointF m_lastAt; // Where and when the last reading was, for the speed
    quint64 m_lastMs = 0;
    double m_speed = 0;
};

} // namespace wp
