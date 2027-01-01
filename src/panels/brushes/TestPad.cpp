#include "panels/brushes/TestPad.h"

#include "app/Preferences.h"
#include "app/Theme.h"
#include "render/brush/RasterBrushStroke.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTabletEvent>

#include <algorithm>

namespace wp {

TestPad::TestPad(QWidget *parent)
    : QWidget(parent)
{
    setAttribute(Qt::WA_OpaquePaintEvent, false);
    setCursor(Qt::CrossCursor);
    m_clock.start();
    m_preset = BrushPreset::defaultPen();
}

TestPad::~TestPad() = default;

void TestPad::setPreset(const BrushPreset &preset)
{
    const bool other = (preset.blend != m_preset.blend);
    m_preset = preset;
    if (other)
        clear();
}

void TestPad::setDark(bool dark)
{
    m_dark = dark;
    clear();
}

void TestPad::clear()
{
    m_stroke.reset();
    m_canvas = BitmapCanvas();
    fit();
    update();
}

void TestPad::fit()
{
    const qreal dpr = devicePixelRatioF();
    const QSize px(std::max(1, int(width() * dpr)), std::max(1, int(height() * dpr)));
    if (m_canvas.image.width() >= px.width() && m_canvas.image.height() >= px.height())
        return;
    const bool fresh = m_canvas.image.isNull();
    QImage grown(px.expandedTo(m_canvas.image.size()), QImage::Format_ARGB32_Premultiplied);
    grown.fill(Qt::transparent);
    if (!fresh) {
        QPainter p(&grown);
        p.drawImage(0, 0, m_canvas.image);
    }
    m_canvas.image = grown;
    m_canvas.origin = QPointF(0, 0);
    m_canvas.scale = 1.0 / dpr;
    if (fresh)
        fillBackdrop();
}

void TestPad::fillBackdrop()
{
    const BrushBlend b = m_preset.blend;
    if (b != BrushBlend::Smudge && b != BrushBlend::Blur && b != BrushBlend::Erase
        && m_preset.mixing <= 0)
        return;
    QPainter p(&m_canvas.image);
    const int w = m_canvas.image.width(), h = m_canvas.image.height();
    const QColor bars[] = { QColor(214, 92, 78), QColor(82, 140, 204), QColor(232, 186, 70) };
    for (int i = 0; i < 3; ++i)
        p.fillRect(QRect(w * (2 * i + 1) / 7, 0, w / 7, h), bars[i]);
}

PenSample TestPad::sample(const QPointF &pos, double pressure) const
{
    PenSample s;
    s.pos = pos;
    s.pressure = std::clamp(pressure, 0.0, 1.0);
    s.timeMs = m_clock.elapsed();
    return s;
}

void TestPad::press(const PenSample &s)
{
    fit();
    const QColor ink = m_dark ? QColor(236, 236, 240) : QColor(28, 28, 32);
    m_stroke = std::make_unique<RasterBrushStroke>(m_preset, ink, 1.0);
    m_stroke->begin(m_canvas, s);
    changed();
}

void TestPad::move(const PenSample &s)
{
    if (!m_stroke)
        return;
    m_stroke->add(s);
    changed();
}

void TestPad::release()
{
    if (!m_stroke)
        return;
    m_stroke->end();
    m_stroke.reset();
    update();
}

void TestPad::changed()
{
    const QRectF r = m_stroke->takeChangedRect();
    // The canvas may have grown past the widget: drawing units stay logical pixels.
    if (!r.isEmpty())
        update(r.toAlignedRect().adjusted(-1, -1, 1, 1));
}

void TestPad::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath ground;
    ground.addRoundedRect(rect(), 8, 8);
    p.setClipPath(ground);
    p.fillRect(rect(), m_dark ? QColor(34, 35, 40) : QColor(250, 249, 245));
    if (!m_canvas.image.isNull())
        p.drawImage(m_canvas.bounds(), m_canvas.image);
}

void TestPad::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (!m_stroke)
        fit();
}

void TestPad::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && !m_tablet)
        press(sample(event->position(), 1.0));
}

void TestPad::mouseMoveEvent(QMouseEvent *event)
{
    if (!m_tablet)
        move(sample(event->position(), 1.0));
}

void TestPad::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && !m_tablet)
        release();
}

void TestPad::tabletEvent(QTabletEvent *event)
{
    PenSample s = sample(event->position(),
        Preferences::instance()->pressureCurve().map(event->pressure()));
    s.tiltX = event->xTilt();
    s.tiltY = event->yTilt();
    s.rotation = event->rotation();
    if (event->type() == QEvent::TabletPress) {
        m_tablet = true;
        press(s);
    } else if (event->type() == QEvent::TabletMove) {
        move(s);
    } else if (event->type() == QEvent::TabletRelease) {
        release();
        m_tablet = false;
    }
    event->accept();
}

} // namespace wp
