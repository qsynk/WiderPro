#include "panels/colour/ShadesGrid.h"

#include "app/Theme.h"
#include "widgets/kit/Kit.h"

#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>

#include <algorithm>
#include <cmath>

namespace wp {

ShadesGrid::ShadesGrid(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QColor ShadesGrid::variant(const QColor &base, int row, int column)
{
    const QColor hsv = base.toHsv();
    const float h = std::max(0.0f, hsv.hsvHueF());
    const float s = hsv.hsvSaturationF();
    const float v = hsv.valueF();
    const float a = base.alphaF();
    const float t = float(column) / kColumns;
    switch (row) {
    case 0: // Lighter: towards white
        return QColor::fromRgbF(base.redF() + (1 - base.redF()) * t, base.greenF() + (1 - base.greenF()) * t,
            base.blueF() + (1 - base.blueF()) * t, a);
    case 1: // Darker
        return QColor::fromRgbF(base.redF() * (1 - t), base.greenF() * (1 - t), base.blueF() * (1 - t), a);
    case 2: // Greyer
        return QColor::fromHsvF(h, s * (1 - float(column) / (kColumns - 1)), v, a);
    default: { // Hue turned, the colour itself in the middle
        const float turn = float(column - kColumns / 2) * 12.0f / 360.0f;
        return QColor::fromHsvF(std::fmod(h + turn + 1.0f, 1.0f), s, v, a);
    }
    }
}

void ShadesGrid::follow(const QColor &colour)
{
    if (!colour.isValid())
        return;
    bool ours = false;
    for (int r = 0; r < kRows && !ours; ++r)
        for (int c = 0; c < kColumns && !ours; ++c)
            ours = variant(m_base, r, c).rgba() == colour.rgba();
    if (!ours)
        m_base = colour;
    m_shown = colour;
    update();
}

QSize ShadesGrid::sizeHint() const
{
    return QSize(kit::px(200), kRows * kit::px(20) + (kRows - 1) * kit::px(2));
}

QSize ShadesGrid::minimumSizeHint() const
{
    return QSize(kit::px(100), sizeHint().height());
}

QRect ShadesGrid::cellRect(int row, int column) const
{
    const int gap = kit::px(2), cell = kit::px(20);
    const double w = double(width() - gap * (kColumns - 1)) / kColumns;
    const int left = int(std::lround(column * (w + gap)));
    const int right = int(std::lround(column * (w + gap) + w));
    return QRect(left, row * (cell + gap), right - left, cell);
}

int ShadesGrid::at(const QPoint &pos) const
{
    for (int r = 0; r < kRows; ++r)
        for (int c = 0; c < kColumns; ++c)
            if (cellRect(r, c).contains(pos))
                return r * kColumns + c;
    return -1;
}

void ShadesGrid::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const ThemeColors &t = Theme::colors();
    // Several rows start with the base colour: one ring is enough.
    bool ringed = false;
    for (int r = 0; r < kRows; ++r)
        for (int c = 0; c < kColumns; ++c) {
            const QColor colour = variant(m_base, r, c);
            const QRectF box(cellRect(r, c));
            p.setPen(QPen(t.border, 1));
            p.setBrush(colour);
            p.drawRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), kit::px(4), kit::px(4));
            const bool hover = m_hover == r * kColumns + c;
            const bool current = !ringed && colour.rgba() == m_shown.rgba();
            ringed = ringed || current;
            if (hover || current) {
                p.setPen(QPen(hover ? t.text : t.accent, 2));
                p.setBrush(Qt::NoBrush);
                p.drawRoundedRect(box.adjusted(1, 1, -1, -1), kit::px(4), kit::px(4));
            }
        }
}

void ShadesGrid::mousePressEvent(QMouseEvent *event)
{
    const int i = at(event->position().toPoint());
    if (i >= 0 && event->button() == Qt::LeftButton)
        emit picked(variant(m_base, i / kColumns, i % kColumns));
}

void ShadesGrid::mouseMoveEvent(QMouseEvent *event)
{
    const int i = at(event->position().toPoint());
    if (i != m_hover) {
        m_hover = i;
        update();
    }
}

void ShadesGrid::leaveEvent(QEvent *)
{
    m_hover = -1;
    update();
}

bool ShadesGrid::event(QEvent *event)
{
    if (event->type() == QEvent::ToolTip) {
        auto *help = static_cast<QHelpEvent *>(event);
        const int i = at(help->pos());
        if (i >= 0) {
            const QString names[kRows] = { tr("Lighter"), tr("Darker"), tr("Greyer"), tr("Hue turned") };
            QToolTip::showText(help->globalPos(),
                names[i / kColumns] + QStringLiteral("  ")
                    + variant(m_base, i / kColumns, i % kColumns).name().toUpper(),
                this);
        }
        return true;
    }
    return QWidget::event(event);
}

} // namespace wp
