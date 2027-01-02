#include "panels/space/SunBall.h"

#include "app/Theme.h"
#include "app/space/SpaceDoc.h"
#include "widgets/kit/Kit.h"

#include <QMouseEvent>
#include <QPainter>
#include <QRadialGradient>

#include <algorithm>
#include <cmath>

namespace wp::space {

namespace {

    constexpr double kPi = 3.14159265358979323846;

    struct Basis {
        Vec right, up, back;
    };

    Basis basis(double azimuth, double elevation)
    {
        const double a = azimuth * kPi / 180, e = elevation * kPi / 180;
        const Vec back { std::sin(a) * std::cos(e), std::sin(e), std::cos(a) * std::cos(e) };
        const Vec right { std::cos(a), 0, -std::sin(a) };
        return { right, cross(back, right), back };
    }

} // namespace

SunBall::SunBall(QWidget *parent)
    : QWidget(parent)
{
    setToolTip(tr("Drag to where the sun stands. Outside the ball is behind."));
    setCursor(Qt::CrossCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void SunBall::set(double azimuth, double elevation, double cameraAzimuth, double cameraElevation)
{
    m_azimuth = azimuth;
    m_elevation = elevation;
    m_camera = cameraAzimuth;
    m_tilt = cameraElevation;
    update();
}

QSize SunBall::sizeHint() const { return { kit::px(140), kit::px(116) }; }

QRectF SunBall::ball() const
{
    const double side = std::min(width(), height()) - kit::px(26);
    return QRectF((width() - side) / 2, (height() - side) / 2, side, side);
}

void SunBall::take(const QPointF &at)
{
    const QRectF b = ball();
    const double r = b.width() / 2;
    double x = (at.x() - b.center().x()) / r, y = (b.center().y() - at.y()) / r;
    const double far = std::hypot(x, y);
    double z = 0;
    if (far <= 1)
        z = std::sqrt(1 - far * far);
    else {
        // Past the rim the light goes round behind.
        const double inner = std::max(0.0, 2 - far);
        x *= inner / far;
        y *= inner / far;
        z = -std::sqrt(std::max(0.0, 1 - inner * inner));
    }
    const Basis m = basis(m_camera, m_tilt);
    const Vec d = m.right * x + m.up * y + m.back * z;
    m_azimuth = std::atan2(d[0], d[2]) * 180 / kPi;
    m_elevation = std::asin(std::clamp(d[1], -1.0, 1.0)) * 180 / kPi;
    update();
    emit moved(m_azimuth, m_elevation);
}

void SunBall::mousePressEvent(QMouseEvent *event) { take(event->position()); }

void SunBall::mouseMoveEvent(QMouseEvent *event)
{
    if (event->buttons() & Qt::LeftButton)
        take(event->position());
}

void SunBall::mouseReleaseEvent(QMouseEvent *) { emit released(); }

void SunBall::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto &c = Theme::colors();
    const QRectF b = ball();
    const double a = m_azimuth * kPi / 180, e = m_elevation * kPi / 180;
    const Vec sun { std::sin(a) * std::cos(e), std::sin(e), std::cos(a) * std::cos(e) };
    const Basis m = basis(m_camera, m_tilt);
    const double x = dot(sun, m.right), y = dot(sun, m.up), z = dot(sun, m.back);
    const QPointF spot = b.center() + QPointF(x, -y) * (b.width() / 2);
    QRadialGradient light(spot, b.width() * (z >= 0 ? 0.85 : 0.55));
    light.setColorAt(0, z >= 0 ? QColor(248, 242, 226) : QColor(150, 146, 140));
    light.setColorAt(1, QColor(82, 84, 100));
    p.setPen(QPen(c.border, 1));
    p.setBrush(light);
    p.drawEllipse(b);
    p.setPen(QPen(QColor(60, 50, 20), 1.2));
    p.setBrush(z >= 0 ? QColor(255, 204, 72) : QColor(255, 204, 72, 110));
    p.drawEllipse(spot, kit::px(7), kit::px(7));
}

} // namespace wp::space
