#include "widgets/ResponseCurveEditor.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {
    constexpr double kHandle = 6.0; // Handle radius, pixels
    constexpr double kMinGap = 0.01; // Minimum x distance between points
} // namespace

ResponseCurveEditor::ResponseCurveEditor(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);
    setToolTip(tr("Drag points to shape the curve. Click to add a point; double-click a "
                  "point to remove it."));
}

void ResponseCurveEditor::setCurve(const ResponseCurve &curve)
{
    m_curve = curve;
    m_dragging = -1; // Indices into the old curve mean nothing now
    update();
}

void ResponseCurveEditor::setMarker(double x)
{
    m_marker = x;
    update();
}

void ResponseCurveEditor::setHistogram(const QVector<double> &bins)
{
    m_histogram = bins;
    update();
}

QRectF ResponseCurveEditor::plotRect() const
{
    return QRectF(rect()).adjusted(10, 10, -10, -10);
}

QPointF ResponseCurveEditor::toWidget(const QPointF &p) const
{
    const QRectF r = plotRect();
    return QPointF(r.left() + p.x() * r.width(), r.bottom() - p.y() * r.height());
}

QPointF ResponseCurveEditor::toCurve(const QPointF &w) const
{
    const QRectF r = plotRect();
    return QPointF(std::clamp((w.x() - r.left()) / std::max(1.0, r.width()), 0.0, 1.0),
        std::clamp((r.bottom() - w.y()) / std::max(1.0, r.height()), 0.0, 1.0));
}

int ResponseCurveEditor::pointAt(const QPointF &w) const
{
    const QVector<QPointF> &pts = m_curve.points();
    int best = -1;
    double bestDist = kHandle * 1.8;
    for (int i = 0; i < pts.size(); ++i) {
        const double d = QLineF(toWidget(pts[i]), w).length();
        if (d < bestDist) {
            best = i;
            bestDist = d;
        }
    }
    return best;
}

void ResponseCurveEditor::removePoint(int index)
{
    QVector<QPointF> pts = m_curve.points();
    if (index <= 0 || index >= pts.size() - 1)
        return; // End points stay
    pts.removeAt(index);
    m_curve = ResponseCurve(pts);
    update();
    emit curveChanged(m_curve);
    emit editingFinished(m_curve);
}

void ResponseCurveEditor::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF r = plotRect();
    const QPalette &pal = palette();
    p.fillRect(r, pal.color(QPalette::Base));

    // Histogram of recent inputs (calibration).
    if (!m_histogram.isEmpty()) {
        const double peak = *std::max_element(m_histogram.begin(), m_histogram.end());
        if (peak > 0) {
            QColor bar = pal.color(QPalette::Highlight);
            bar.setAlpha(45);
            const double w = r.width() / m_histogram.size();
            for (int i = 0; i < m_histogram.size(); ++i) {
                const double h = r.height() * m_histogram[i] / peak;
                p.fillRect(QRectF(r.left() + i * w, r.bottom() - h, w, h), bar);
            }
        }
    }

    // Grid and the linear diagonal.
    QColor grid = pal.color(QPalette::Mid);
    grid.setAlpha(110);
    p.setPen(QPen(grid, 1));
    for (int i = 1; i < 4; ++i) {
        const double x = r.left() + r.width() * i / 4.0;
        const double y = r.top() + r.height() * i / 4.0;
        p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
        p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
    }
    p.setPen(QPen(grid, 1, Qt::DashLine));
    p.drawLine(r.bottomLeft(), r.topRight());
    p.setPen(QPen(grid, 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(r);

    // The curve.
    QPainterPath path;
    const int steps = std::max(32, int(r.width()));
    for (int i = 0; i <= steps; ++i) {
        const double x = double(i) / steps;
        const QPointF w = toWidget(QPointF(x, m_curve.map(x)));
        if (i == 0)
            path.moveTo(w);
        else
            path.lineTo(w);
    }
    const QColor accent = pal.color(QPalette::Highlight);
    p.setPen(QPen(accent, 2));
    p.drawPath(path);

    // Live marker.
    if (m_marker >= 0) {
        const QPointF w = toWidget(QPointF(m_marker, m_curve.map(m_marker)));
        QColor m = pal.color(QPalette::Text);
        m.setAlpha(140);
        p.setPen(QPen(m, 1, Qt::DotLine));
        p.drawLine(QPointF(w.x(), r.bottom()), w);
        p.drawLine(w, QPointF(r.left(), w.y()));
        p.setPen(Qt::NoPen);
        p.setBrush(m);
        p.drawEllipse(w, 3, 3);
    }

    // Handles.
    for (const QPointF &pt : m_curve.points()) {
        p.setPen(QPen(accent, 1.5));
        p.setBrush(pal.color(QPalette::Base));
        p.drawEllipse(toWidget(pt), kHandle - 1.5, kHandle - 1.5);
    }
}

void ResponseCurveEditor::mousePressEvent(QMouseEvent *event)
{
    const QPointF w = event->position();
    int index = pointAt(w);
    if (event->button() == Qt::RightButton) {
        if (index >= 0)
            removePoint(index);
        return;
    }
    if (event->button() != Qt::LeftButton)
        return;
    if (index < 0) {
        // Add a point on the click, between its neighbours.
        QVector<QPointF> pts = m_curve.points();
        const QPointF c = toCurve(w);
        for (const QPointF &pt : pts)
            if (std::abs(pt.x() - c.x()) < kMinGap)
                return;
        pts.push_back(c);
        m_curve = ResponseCurve(pts);
        index = pointAt(toWidget(c));
        emit curveChanged(m_curve);
        update();
    }
    m_dragging = index;
}

void ResponseCurveEditor::mouseMoveEvent(QMouseEvent *event)
{
    if (m_dragging < 0) {
        setCursor(pointAt(event->position()) >= 0 ? Qt::SizeAllCursor : Qt::CrossCursor);
        return;
    }
    QVector<QPointF> pts = m_curve.points();
    if (m_dragging >= pts.size())
        return;
    QPointF c = toCurve(event->position());
    const int last = int(pts.size()) - 1;
    if (m_dragging == 0 || m_dragging == last) {
        c.setX(pts[m_dragging].x()); // End points move vertically only
    } else {
        // Neighbours closer than 2 * kMinGap (calibration blends, .wpbrush
        // files) leave no room: keep the point centred between them.
        const double lo = pts[m_dragging - 1].x() + kMinGap;
        const double hi = pts[m_dragging + 1].x() - kMinGap;
        c.setX(lo <= hi ? std::clamp(c.x(), lo, hi)
                        : (pts[m_dragging - 1].x() + pts[m_dragging + 1].x()) / 2.0);
    }
    pts[m_dragging] = c;
    m_curve = ResponseCurve(pts);
    update();
    emit curveChanged(m_curve);
}

void ResponseCurveEditor::mouseReleaseEvent(QMouseEvent *)
{
    if (m_dragging >= 0) {
        m_dragging = -1;
        emit editingFinished(m_curve);
    }
}

void ResponseCurveEditor::mouseDoubleClickEvent(QMouseEvent *event)
{
    const int index = pointAt(event->position());
    if (index >= 0)
        removePoint(index);
}

} // namespace wp
