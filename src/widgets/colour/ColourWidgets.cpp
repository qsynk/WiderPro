#include "widgets/colour/ColourWidgets.h"

#include "app/Theme.h"

#include <QEvent>
#include <QKeyEvent>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace wp {

void paintChecker(QPainter *p, const QRect &r, int cell)
{
    p->save();
    p->setClipRect(r);
    p->fillRect(r, QColor(0xf2, 0xf2, 0xf2));
    const QColor dark(0xc4, 0xc4, 0xc4);
    for (int y = r.top(), row = 0; y <= r.bottom(); y += cell, ++row)
        for (int x = r.left() + ((row & 1) ? cell : 0); x <= r.right(); x += cell * 2)
            p->fillRect(QRect(x, y, cell, cell), dark);
    p->restore();
}

static void paintHandle(QPainter *p, const QPointF &c, const QColor &fill)
{
    p->setBrush(fill);
    p->setPen(QPen(Qt::white, 2));
    p->drawEllipse(c, 6, 6);
    p->setPen(QPen(QColor(0, 0, 0, 120), 1));
    p->setBrush(Qt::NoBrush);
    p->drawEllipse(c, 7.5, 7.5);
}

static bool stopLess(const QGradientStop &a, const QGradientStop &b)
{
    return a.first < b.first;
}

// ---------------------------------------------------------------------------
HsvPicker::HsvPicker(QWidget *parent)
    : QWidget(parent)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setCursor(Qt::CrossCursor);
}

void HsvPicker::setHsv(double h, double s, double v)
{
    m_h = std::clamp(h, 0.0, 359.999);
    m_s = std::clamp(s, 0.0, 1.0);
    m_v = std::clamp(v, 0.0, 1.0);
    update();
}

QRect HsvPicker::hueRect() const
{
    return QRect(width() - 18, 0, 18, height());
}

QRect HsvPicker::squareRect() const
{
    return QRect(0, 0, std::max(10, width() - 18 - 10), height());
}

void HsvPicker::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRect sq = squareRect();
    const int hueKey = int(m_h);
    if (m_cacheHue != hueKey || m_cacheSize != sq.size()) {
        m_cacheHue = hueKey;
        m_cacheSize = sq.size();
        QImage img(sq.size(), QImage::Format_RGB32);
        const int w = std::max(1, sq.width() - 1), h = std::max(1, sq.height() - 1);
        for (int y = 0; y < sq.height(); ++y) {
            QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
            const double v = 1.0 - double(y) / h;
            for (int x = 0; x < sq.width(); ++x)
                line[x] = QColor::fromHsvF(hueKey / 360.0, double(x) / w, v).rgb();
        }
        m_squareCache = img;
    }
    QPainterPath clip;
    clip.addRoundedRect(sq, 5, 5);
    p.save();
    p.setClipPath(clip);
    p.drawImage(sq.topLeft(), m_squareCache);
    p.restore();
    p.setPen(QPen(Theme::colors().border, 1));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(QRectF(sq).adjusted(0.5, 0.5, -0.5, -0.5), 5, 5);

    // Hue strip
    const QRect hr = hueRect();
    QLinearGradient g(hr.topLeft(), hr.bottomLeft());
    for (int i = 0; i <= 6; ++i)
        g.setColorAt(i / 6.0, QColor::fromHsvF(std::min(0.9999, i / 6.0), 1, 1));
    p.setPen(Qt::NoPen);
    p.setBrush(g);
    p.drawRoundedRect(hr, 5, 5);

    const QColor cur = QColor::fromHsvF(m_h / 360.0, m_s, m_v);
    paintHandle(&p,
        QPointF(sq.left() + m_s * (sq.width() - 1), sq.top() + (1 - m_v) * (sq.height() - 1)), cur);
    paintHandle(&p, QPointF(hr.center().x() + 0.5, hr.top() + 3 + (m_h / 360.0) * (hr.height() - 6)),
        QColor::fromHsvF(m_h / 360.0, 1, 1));
}

void HsvPicker::pick(const QPoint &pos)
{
    if (m_drag == Drag::Square) {
        const QRect sq = squareRect();
        m_s = std::clamp(double(pos.x() - sq.left()) / std::max(1, sq.width() - 1), 0.0, 1.0);
        m_v = 1.0 - std::clamp(double(pos.y() - sq.top()) / std::max(1, sq.height() - 1), 0.0, 1.0);
    } else if (m_drag == Drag::Hue) {
        const QRect hr = hueRect();
        m_h = std::clamp(double(pos.y() - hr.top() - 3) / std::max(1, hr.height() - 6), 0.0, 0.99999)
            * 360.0;
    } else {
        return;
    }
    update();
    emit hsvChanged(m_h, m_s, m_v);
}

void HsvPicker::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return;
    m_drag = e->position().x() >= squareRect().right() + 1 ? Drag::Hue : Drag::Square;
    pick(e->position().toPoint());
}

void HsvPicker::mouseMoveEvent(QMouseEvent *e)
{
    pick(e->position().toPoint());
}

void HsvPicker::mouseReleaseEvent(QMouseEvent *)
{
    m_drag = Drag::None;
    emit released();
}

// ---------------------------------------------------------------------------
AlphaSlider::AlphaSlider(QWidget *parent)
    : QWidget(parent)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setFixedHeight(16);
}

void AlphaSlider::setColor(const QColor &c)
{
    m_color = c;
    m_color.setAlpha(255);
    update();
}

void AlphaSlider::setAlpha(double a)
{
    m_a = std::clamp(a, 0.0, 1.0);
    update();
}

void AlphaSlider::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRect r = rect().adjusted(0, 2, 0, -2);
    QPainterPath clip;
    clip.addRoundedRect(r, 4, 4);
    p.save();
    p.setClipPath(clip);
    paintChecker(&p, r, 5);
    QLinearGradient g(r.topLeft(), r.topRight());
    QColor c0 = m_color;
    c0.setAlpha(0);
    g.setColorAt(0, c0);
    g.setColorAt(1, m_color);
    p.fillRect(r, g);
    p.restore();
    p.setPen(Theme::colors().border);
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
    paintHandle(&p, QPointF(7 + m_a * (width() - 14), height() / 2.0), Qt::transparent);
}

void AlphaSlider::pick(int x)
{
    m_a = std::clamp(double(x - 7) / std::max(1, width() - 14), 0.0, 1.0);
    update();
    emit alphaChanged(m_a);
}

void AlphaSlider::mousePressEvent(QMouseEvent *e)
{
    pick(int(e->position().x()));
}

void AlphaSlider::mouseMoveEvent(QMouseEvent *e)
{
    pick(int(e->position().x()));
}

void AlphaSlider::mouseReleaseEvent(QMouseEvent *)
{
    emit released();
}

// ---------------------------------------------------------------------------
GradientBar::GradientBar(QWidget *parent)
    : QWidget(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setFixedHeight(34);
    setToolTip(tr("Click to add a stop, drag to move it, Delete to remove the selected stop"));
    m_stops = { { 0.0, Qt::black }, { 1.0, Qt::white } };
}

void GradientBar::setStops(const QGradientStops &stops)
{
    m_stops = stops;
    if (m_stops.size() < 2)
        m_stops = { { 0.0, Qt::black }, { 1.0, Qt::white } };
    m_selected = std::clamp(m_selected, 0, int(m_stops.size()) - 1);
    update();
}

void GradientBar::setSelected(int index)
{
    index = std::clamp(index, 0, int(m_stops.size()) - 1);
    m_selected = index;
    update();
    emit selectionChanged(index);
}

void GradientBar::setStopColor(int index, const QColor &c)
{
    if (index < 0 || index >= m_stops.size())
        return;
    m_stops[index].second = c;
    update();
    emit stopsChanged(false);
}

QRect GradientBar::barRect() const
{
    return QRect(8, 2, std::max(10, width() - 16), 16);
}

double GradientBar::posToValue(int x) const
{
    const QRect r = barRect();
    return std::clamp(double(x - r.left()) / std::max(1, r.width()), 0.0, 1.0);
}

int GradientBar::hit(const QPoint &p) const
{
    const QRect r = barRect();
    int best = -1;
    double bestD = 9.0;
    for (int i = 0; i < m_stops.size(); ++i) {
        const double x = r.left() + m_stops[i].first * r.width();
        const double d = std::abs(x - p.x());
        if (d <= bestD && p.y() >= r.top()) {
            bestD = d;
            best = i;
        }
    }
    return best;
}

QColor GradientBar::colorAt(double pos) const
{
    QGradientStops s = m_stops;
    std::stable_sort(s.begin(), s.end(), stopLess);
    if (pos <= s.first().first)
        return s.first().second;
    for (int i = 1; i < s.size(); ++i) {
        if (pos <= s[i].first) {
            const double span = s[i].first - s[i - 1].first;
            const double t = span > 1e-9 ? (pos - s[i - 1].first) / span : 0.0;
            const QColor a = s[i - 1].second, b = s[i].second;
            return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * t),
                float(a.greenF() + (b.greenF() - a.greenF()) * t),
                float(a.blueF() + (b.blueF() - a.blueF()) * t),
                float(a.alphaF() + (b.alphaF() - a.alphaF()) * t));
        }
    }
    return s.last().second;
}

int GradientBar::addStopAt(double pos)
{
    pos = std::clamp(pos, 0.0, 1.0);
    const QColor c = colorAt(pos);
    int idx = 0;
    while (idx < m_stops.size() && m_stops[idx].first <= pos)
        ++idx;
    m_stops.insert(idx, { pos, c });
    m_selected = idx;
    update();
    emit stopsChanged(true);
    emit selectionChanged(idx);
    return idx;
}

bool GradientBar::removeSelected()
{
    if (m_stops.size() <= 2 || m_selected < 0 || m_selected >= m_stops.size())
        return false;
    m_stops.remove(m_selected);
    m_selected = std::clamp(m_selected, 0, int(m_stops.size()) - 1);
    update();
    emit stopsChanged(true);
    emit selectionChanged(m_selected);
    return true;
}

void GradientBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRect r = barRect();
    QPainterPath clip;
    clip.addRoundedRect(r, 4, 4);
    p.save();
    p.setClipPath(clip);
    paintChecker(&p, r, 5);
    QLinearGradient g(r.topLeft(), r.topRight());
    g.setStops(m_stops);
    p.fillRect(r, g);
    p.restore();
    p.setPen(Theme::colors().border);
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);

    for (int i = 0; i < m_stops.size(); ++i) {
        const double x = r.left() + m_stops[i].first * r.width();
        const bool sel = i == m_selected;
        p.setPen(QPen(sel ? Theme::colors().accent : Theme::colors().textDim, sel ? 2 : 1));
        p.setBrush(QColor(m_stops[i].second.rgb()));
        QPolygonF tri;
        tri << QPointF(x, r.bottom() + 1) << QPointF(x - 4, r.bottom() + 6)
            << QPointF(x + 4, r.bottom() + 6);
        p.drawPolygon(tri);
        p.drawRoundedRect(QRectF(x - 5, r.bottom() + 6, 10, 10), 2, 2);
    }
    if (hasFocus()) {
        p.setPen(QPen(Theme::colors().accent, 1, Qt::DotLine));
        p.setBrush(Qt::NoBrush);
        p.drawRect(rect().adjusted(0, 0, -1, -1));
    }
}

void GradientBar::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return;
    setFocus();
    const QPoint pos = e->position().toPoint();
    const int h = hit(pos);
    if (h >= 0) {
        m_selected = h;
        m_dragging = true;
        update();
        emit selectionChanged(h);
    } else {
        addStopAt(posToValue(pos.x()));
    }
}

void GradientBar::mouseMoveEvent(QMouseEvent *e)
{
    if (!m_dragging || m_selected < 0 || m_selected >= m_stops.size())
        return;
    m_stops[m_selected].first = posToValue(int(e->position().x()));
    update();
    emit stopsChanged(false);
}

void GradientBar::mouseReleaseEvent(QMouseEvent *)
{
    if (!m_dragging)
        return;
    m_dragging = false;
    const QGradientStop sel = m_stops[m_selected];
    std::stable_sort(m_stops.begin(), m_stops.end(), stopLess);
    for (int i = 0; i < m_stops.size(); ++i)
        if (m_stops[i] == sel) {
            m_selected = i;
            break;
        }
    update();
    emit stopsChanged(true);
    emit selectionChanged(m_selected);
}

void GradientBar::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) {
        removeSelected();
        e->accept();
    } else if (e->key() == Qt::Key_Left || e->key() == Qt::Key_Right) {
        setSelected(m_selected + (e->key() == Qt::Key_Left ? -1 : 1));
        e->accept();
    } else {
        QWidget::keyPressEvent(e);
    }
}

bool GradientBar::event(QEvent *e)
{
    if (e->type() == QEvent::ShortcutOverride) {
        auto *k = static_cast<QKeyEvent *>(e);
        if (k->key() == Qt::Key_Delete || k->key() == Qt::Key_Backspace) {
            e->accept();
            return true;
        }
    }
    return QWidget::event(e);
}

} // namespace wp
