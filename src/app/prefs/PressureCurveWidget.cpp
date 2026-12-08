#include "app/prefs/PressureCurveWidget.h"

#include "app/Theme.h"

#include <QCoreApplication>
#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTabletEvent>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {
double bez(double p1, double p2, double t)
{
    const double u = 1 - t;
    return 3 * u * u * t * p1 + 3 * u * t * t * p2 + t * t * t;
}
} // namespace

double PressureCurve::map(double raw) const
{
    raw = std::clamp(raw, 0.0, 1.0);
    const double x1 = std::clamp(c1.x(), 0.0, 1.0), x2 = std::clamp(c2.x(), 0.0, 1.0);
    double lo = 0, hi = 1, t = raw;
    for (int i = 0; i < 40; ++i) {
        const double x = bez(x1, x2, t);
        if (std::abs(x - raw) < 1e-7)
            break;
        (x < raw ? lo : hi) = t;
        t = (lo + hi) / 2;
    }
    return std::clamp(bez(c1.y(), c2.y(), t), 0.0, 1.0);
}

PressureCurve PressureCurve::preset(int index)
{
    switch (index) {
    case 0: // Soft: light pressure already gives a thick line
        return { { 0.15, 0.45 }, { 0.5, 0.9 } };
    case 2: // Firm: needs more pressure
        return { { 0.5, 0.1 }, { 0.85, 0.55 } };
    default:
        return { { 0.33, 0.33 }, { 0.66, 0.66 } };
    }
}

QStringList PressureCurve::presetNames()
{
    return { QCoreApplication::translate("wp::PressureCurve", "Soft"),
        QCoreApplication::translate("wp::PressureCurve", "Linear"),
        QCoreApplication::translate("wp::PressureCurve", "Firm") };
}

// ---------------------------------------------------------------------------

PressureCurveWidget::PressureCurveWidget(QWidget *parent)
    : QWidget(parent)
{
    setMinimumSize(140, 140);
    setMouseTracking(true);
}

void PressureCurveWidget::setCurve(const PressureCurve &curve)
{
    m_curve = curve;
    update();
}

QRectF PressureCurveWidget::plotRect() const
{
    const double side = std::max(20.0, std::min(width(), height()) - 24.0);
    return QRectF((width() - side) / 2, 4, side, side);
}

QPointF PressureCurveWidget::toWidget(const QPointF &p) const
{
    const QRectF r = plotRect();
    return { r.left() + p.x() * r.width(), r.bottom() - p.y() * r.height() };
}

QPointF PressureCurveWidget::fromWidget(const QPointF &p) const
{
    const QRectF r = plotRect();
    return { std::clamp((p.x() - r.left()) / r.width(), 0.0, 1.0),
        std::clamp((r.bottom() - p.y()) / r.height(), 0.0, 1.0) };
}

void PressureCurveWidget::paintEvent(QPaintEvent *)
{
    const ThemeColors &c = Theme::colors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = plotRect();
    p.fillRect(r, c.base);
    p.setPen(QPen(c.border, 1));
    for (int i = 1; i < 4; ++i) {
        p.drawLine(QPointF(r.left() + r.width() * i / 4, r.top()),
            QPointF(r.left() + r.width() * i / 4, r.bottom()));
        p.drawLine(QPointF(r.left(), r.top() + r.height() * i / 4),
            QPointF(r.right(), r.top() + r.height() * i / 4));
    }
    p.setBrush(Qt::NoBrush);
    p.drawRect(r);
    p.setPen(QPen(c.textDim, 1, Qt::DashLine));
    p.drawLine(toWidget({ 0, 0 }), toWidget({ 1, 1 }));

    p.setPen(QPen(c.textDim, 1));
    p.drawLine(toWidget({ 0, 0 }), toWidget(m_curve.c1));
    p.drawLine(toWidget({ 1, 1 }), toWidget(m_curve.c2));

    QPainterPath path;
    path.moveTo(toWidget({ 0, 0 }));
    path.cubicTo(toWidget(m_curve.c1), toWidget(m_curve.c2), toWidget({ 1, 1 }));
    p.setPen(QPen(c.accent, 2.2, Qt::SolidLine, Qt::RoundCap));
    p.drawPath(path);

    p.setPen(QPen(c.accent, 1.5));
    p.setBrush(c.panel);
    p.drawEllipse(toWidget(m_curve.c1), 5.0, 5.0);
    p.drawEllipse(toWidget(m_curve.c2), 5.0, 5.0);

    p.setPen(c.textDim);
    QFont f = font();
    f.setPointSizeF(f.pointSizeF() * 0.85);
    p.setFont(f);
    p.drawText(QRectF(0, r.bottom() + 2, width(), 16), Qt::AlignCenter,
        tr("Pressure in → width out"));
}

void PressureCurveWidget::mousePressEvent(QMouseEvent *e)
{
    const QPointF pos = e->position();
    const double d1 = QLineF(pos, toWidget(m_curve.c1)).length();
    const double d2 = QLineF(pos, toWidget(m_curve.c2)).length();
    m_drag = (std::min(d1, d2) < 18) ? (d1 <= d2 ? 0 : 1) : -1;
    if (m_drag >= 0)
        mouseMoveEvent(e);
}

void PressureCurveWidget::mouseMoveEvent(QMouseEvent *e)
{
    if (m_drag < 0) {
        const QPointF pos = e->position();
        const bool near = QLineF(pos, toWidget(m_curve.c1)).length() < 18
            || QLineF(pos, toWidget(m_curve.c2)).length() < 18;
        setCursor(near ? Qt::PointingHandCursor : Qt::ArrowCursor);
        return;
    }
    (m_drag == 0 ? m_curve.c1 : m_curve.c2) = fromWidget(e->position());
    update();
    emit curveChanged(m_curve);
}

void PressureCurveWidget::mouseReleaseEvent(QMouseEvent *)
{
    m_drag = -1;
}

// ---------------------------------------------------------------------------

PressureTestArea::PressureTestArea(QWidget *parent)
    : QWidget(parent)
{
    setMinimumHeight(90);
    setToolTip(tr("Draw here with your pen to try the curve. Double-click to clear."));
}

void PressureTestArea::clear()
{
    m_strokes.clear();
    update();
}

void PressureTestArea::addPoint(const QPointF &p, double rawPressure, bool newStroke)
{
    if (newStroke || m_strokes.isEmpty())
        m_strokes.push_back({});
    m_strokes.back().push_back({ p, rawPressure });
    update();
}

void PressureTestArea::mousePressEvent(QMouseEvent *e)
{
    addPoint(e->position(), 1.0, true);
}

void PressureTestArea::mouseMoveEvent(QMouseEvent *e)
{
    if (e->buttons() & Qt::LeftButton)
        addPoint(e->position(), 1.0, false);
}

void PressureTestArea::tabletEvent(QTabletEvent *e)
{
    if (e->type() == QEvent::TabletPress)
        addPoint(e->position(), e->pressure(), true);
    else if (e->type() == QEvent::TabletMove && e->pressure() > 0)
        addPoint(e->position(), e->pressure(), false);
    e->accept();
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
        p.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap, tr("Test area: draw with your pen"));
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
