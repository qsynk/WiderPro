#pragma once

#include <QPointF>
#include <QStringList>
#include <QVector>
#include <QWidget>

namespace wp {

// Pressure mapping helpers shared by the editor and the tests.
struct PressureCurve {
    QPointF c1 { 0.33, 0.33 };
    QPointF c2 { 0.66, 0.66 };
    double map(double raw) const; // Bezier (0,0) c1 c2 (1,1), solved for x = raw
    static PressureCurve preset(int index); // 0 Soft, 1 Linear, 2 Firm
    static QStringList presetNames();
};

// Square graph with the curve and two draggable control points.
class PressureCurveWidget : public QWidget {
    Q_OBJECT

public:
    explicit PressureCurveWidget(QWidget *parent = nullptr);
    PressureCurve curve() const { return m_curve; }
    void setCurve(const PressureCurve &curve); // No signal
    QSize sizeHint() const override { return { 220, 220 }; }
    QSize minimumSizeHint() const override { return { 140, 140 }; }

signals:
    void curveChanged(const wp::PressureCurve &curve);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;

private:
    QRectF plotRect() const;
    QPointF toWidget(const QPointF &p) const;
    QPointF fromWidget(const QPointF &p) const;
    PressureCurve m_curve;
    int m_drag = -1;
};

// Draw with the pen to try the curve: the stroke width follows the mapped pressure.
class PressureTestArea : public QWidget {
    Q_OBJECT

public:
    explicit PressureTestArea(QWidget *parent = nullptr);
    void setCurve(const PressureCurve &curve) { m_curve = curve; update(); }
    void clear();
    QSize sizeHint() const override { return { 220, 120 }; }

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void tabletEvent(QTabletEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *) override { clear(); }

private:
    struct Dab {
        QPointF pos;
        double pressure;
    };
    void addPoint(const QPointF &p, double rawPressure, bool newStroke);
    PressureCurve m_curve;
    QVector<QVector<Dab>> m_strokes;
};

} // namespace wp
