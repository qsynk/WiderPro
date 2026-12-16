#pragma once

#include "core/BrushPreset.h"

#include <QWidget>

namespace wp {

// Edits a ResponseCurve: drag points, click empty space to add one,
// double-click (or right-click) a point to remove it (the end points stay).
// Optionally shows a live marker (e.g. the pen's current pressure) and the
// samples a calibration collected as a faint histogram.
class ResponseCurveEditor : public QWidget {
    Q_OBJECT

public:
    explicit ResponseCurveEditor(QWidget *parent = nullptr);

    ResponseCurve curve() const { return m_curve; }
    void setCurve(const ResponseCurve &curve); // No signal

    // Marker at input x (0..1); negative hides it.
    void setMarker(double x);
    // Distribution of recent raw inputs, shown under the curve (0..1 values).
    void setHistogram(const QVector<double> &bins);

    QSize sizeHint() const override { return { 220, 180 }; }
    QSize minimumSizeHint() const override { return { 120, 100 }; }

signals:
    void curveChanged(const ResponseCurve &curve); // While editing
    void editingFinished(const ResponseCurve &curve); // Mouse released

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
    QRectF plotRect() const;
    QPointF toWidget(const QPointF &p) const;
    QPointF toCurve(const QPointF &w) const;
    int pointAt(const QPointF &w) const;
    void removePoint(int index);

    ResponseCurve m_curve;
    QVector<double> m_histogram;
    double m_marker = -1.0;
    int m_dragging = -1;
};

} // namespace wp
