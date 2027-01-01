#include "app/pen/PressureTestArea.h"

#include "app/Theme.h"

#include <QApplication>
#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QPointingDevice>
#include <QTabletEvent>

#include <algorithm>
#include <cmath>

namespace wp {

PressureTestArea::PressureTestArea(QWidget *parent)
    : QWidget(parent)
{
    setMinimumHeight(110);
    setMouseTracking(true);
    setToolTip(tr("Draw here with your pen to try the curve. Double-click to clear."));
}

void PressureTestArea::setCurve(const ResponseCurve &curve)
{
    m_curve = curve;
    update();
}

void PressureTestArea::clear()
{
    m_strokes.clear();
    m_drawing = false;
    update();
}

void PressureTestArea::addPoint(const QPointF &p, double rawPressure, bool newStroke)
{
    if (newStroke || m_strokes.isEmpty())
        m_strokes.push_back({});
    m_strokes.back().push_back({ p, rawPressure });
    update();
}

void PressureTestArea::endStroke()
{
    if (!m_drawing)
        return;
    m_drawing = false;
    if (!m_tablet || m_strokes.isEmpty())
        return;
    QVector<double> pressures;
    for (const Dab &d : m_strokes.back())
        pressures.push_back(d.pressure);
    emit strokeFinished(pressures);
}

void PressureTestArea::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return;
    m_tablet = false;
    m_drawing = true;
    addPoint(e->position(), 1.0, true);
}

void PressureTestArea::mouseMoveEvent(QMouseEvent *e)
{
    if (m_drawing && (e->buttons() & Qt::LeftButton) && !m_tablet)
        addPoint(e->position(), 1.0, false);
}

void PressureTestArea::mouseReleaseEvent(QMouseEvent *)
{
    if (!m_tablet)
        endStroke();
}

void PressureTestArea::leaveEvent(QEvent *)
{
    emit livePressure(-1.0);
}

void PressureTestArea::tabletEvent(QTabletEvent *e)
{
    e->accept();
    const double pressure = std::clamp(e->pressure(), 0.0, 1.0);
    if (e->timestamp() > m_lastMs) {
        const double now = QLineF(m_lastAt, e->position()).length() * 1000.0 / double(e->timestamp() - m_lastMs);
        m_speed = e->timestamp() - m_lastMs < 100 ? 0.7 * m_speed + 0.3 * now : 0;
        m_lastAt = e->position();
        m_lastMs = e->timestamp();
    }
    emit reading({ pressure, e->xTilt(), e->yTilt(), e->rotation(), m_speed, e->buttons(),
        e->pointerType() == QPointingDevice::PointerType::Eraser,
        e->pointingDevice() ? e->pointingDevice()->name() : QString() });
    switch (e->type()) {
    case QEvent::TabletPress:
        // An accepted tablet event never becomes a mouse event, so the
        // double-click that clears the area is recognised here.
        if (m_pressClock.isValid() && m_pressClock.elapsed() <= QApplication::doubleClickInterval()
            && QLineF(m_lastPress, e->position()).length() <= QApplication::startDragDistance()) {
            m_pressClock.invalidate();
            clear();
            emit livePressure(pressure);
            break;
        }
        m_pressClock.start();
        m_lastPress = e->position();
        m_tablet = true;
        m_drawing = true;
        addPoint(e->position(), pressure, true);
        emit livePressure(pressure);
        break;
    case QEvent::TabletMove:
        if (m_drawing && m_tablet && pressure > 0)
            addPoint(e->position(), pressure, false);
        emit livePressure(m_drawing ? pressure : 0.0); // Hovering: 0
        break;
    case QEvent::TabletRelease:
        if (m_tablet)
            endStroke();
        emit livePressure(0.0);
        break;
    default: break;
    }
}

void PressureTestArea::paintEvent(QPaintEvent *)
{
    const ThemeColors &c = Theme::colors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), c.base);
    p.setPen(c.border);
    p.drawRect(rect().adjusted(0, 0, -1, -1));
    if (m_strokes.isEmpty()) {
        p.setPen(c.textDim);
        p.drawText(rect().adjusted(8, 8, -8, -8), Qt::AlignCenter | Qt::TextWordWrap,
            tr("Test area: draw with your pen"));
    }
    p.setPen(Qt::NoPen);
    p.setBrush(c.text);
    constexpr double kMaxWidth = 14.0;
    auto widthFor = [&](double pressure) { return 1.0 + (kMaxWidth - 1.0) * m_curve.map(pressure); };
    for (const auto &stroke : m_strokes) {
        for (int i = 0; i < stroke.size(); ++i) {
            const double w = widthFor(stroke[i].pressure);
            if (i > 0) {
                const QPointF a = stroke[i - 1].pos, b = stroke[i].pos;
                const double wa = widthFor(stroke[i - 1].pressure);
                const int steps = std::max(1, int(QLineF(a, b).length() / 2));
                for (int s = 1; s < steps; ++s) {
                    const double t = double(s) / steps;
                    const double rad = (wa + (w - wa) * t) / 2;
                    p.drawEllipse(a + (b - a) * t, rad, rad);
                }
            }
            p.drawEllipse(stroke[i].pos, w / 2, w / 2);
        }
    }
}

} // namespace wp
