#pragma once

// The sun as a dot on a ball seen from the camera: drag it to where the light
// should come from. Beyond the rim it goes round behind.

#include <QWidget>

namespace wp::space {

class SunBall : public QWidget {
    Q_OBJECT

public:
    explicit SunBall(QWidget *parent = nullptr);
    // Degrees about the upright axis and above the floor, and the side the
    // camera looks from.
    void set(double azimuth, double elevation, double cameraAzimuth, double cameraElevation);
    double azimuth() const { return m_azimuth; }
    double elevation() const { return m_elevation; }
    QSize sizeHint() const override;

signals:
    void moved(double azimuth, double elevation);
    void released();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    QRectF ball() const;
    void take(const QPointF &at);

    double m_azimuth = 35, m_elevation = 45, m_camera = 0, m_tilt = 0;
};

} // namespace wp::space
