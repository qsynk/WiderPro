#include "widgets/colour/EditorWheel.h"

#include "widgets/colour/ColourWidgets.h"

#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QLineF>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include "app/Preferences.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace wp {
namespace {
    double normalized(double h)
    {
        return h - 360 * std::floor(h / 360);
    }
    double hueAt(QPointF v)
    {
        return normalized(std::atan2(v.x(), -v.y()) * 180 / std::numbers::pi);
    }
    QPointF onRing(double h, double radius)
    {
        const double a = h * std::numbers::pi / 180;
        return { radius * std::sin(a), -radius * std::cos(a) };
    }
    constexpr int historyLimit = 20;
}

EditorWheel::EditorWheel(QWidget *parent)
    : QWidget(parent)
{
    setMinimumSize(115, 115);
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(tr("Colour wheel"));
    setToolTip(tr("Drag the ring to change hue or click a harmony marker. Drag inside the square "
                  "to choose saturation and value or lightness."));
}

void EditorWheel::setColor(QColor c)
{
    if (!c.isValid())
        return;
    const double h = m_hsl ? c.hslHueF() : c.hsvHueF();
    if (h >= 0)
        m_h = normalized(h * 360);
    m_s = m_hsl ? c.hslSaturationF() : c.hsvSaturationF();
    m_v = m_hsl ? c.lightnessF() : c.valueF();
    m_alpha = c.alphaF();
    update();
}
void EditorWheel::setHsl(bool on)
{
    if (m_hsl == on)
        return;
    const auto before = color();
    m_hsl = on;
    m_cache = { };
    setColor(before);
}
void EditorWheel::setMask(Mask mask)
{
    m_mask = mask;
    m_cache = { };
    update();
}
void EditorWheel::setHarmony(Harmony harmony)
{
    m_harmony = harmony;
    update();
}
QColor EditorWheel::at(double h, double s, double v) const
{
    return m_hsl ? QColor::fromHslF(normalized(h) / 360, s, v)
                 : QColor::fromHsvF(normalized(h) / 360, s, v);
}
QColor EditorWheel::color() const
{
    auto result = at(m_h, m_s, m_v);
    result.setAlphaF(m_alpha);
    return result;
}
QVector<double> EditorWheel::hues() const
{
    QVector<double> offsets { 0 };
    switch (m_harmony) {
    case Harmony::Single:
        break;
    case Harmony::Complementary:
        offsets.append(180);
        break;
    case Harmony::Analogous:
        offsets << -30 << 30;
        break;
    case Harmony::Split:
        offsets << 150 << 210;
        break;
    case Harmony::Triad:
        offsets << 120 << 240;
        break;
    case Harmony::Tetrad:
        offsets << 90 << 180 << 270;
        break;
    }
    for (auto &h : offsets)
        h = normalized(m_h + h);
    return offsets;
}
bool EditorWheel::permitted(double h, double s, double v) const
{
    const auto angle = normalized(h);
    switch (m_mask) {
    case Mask::Warm:
        return angle >= 300 || angle <= 90;
    case Mask::Cool:
        return angle >= 90 && angle <= 300;
    case Mask::Muted:
        return s <= .45;
    case Mask::Pastel:
        return s <= .55 && v >= .72;
    default:
        return true;
    }
}
void EditorWheel::applyMask()
{
    m_h = normalized(m_h);
    if (m_mask == Mask::Muted)
        m_s = std::min(.45, m_s);
    if (m_mask == Mask::Pastel) {
        m_s = std::min(.55, m_s);
        m_v = std::max(.72, m_v);
    }
    if (!permitted(m_h, m_s, m_v)) {
        const auto distance = [&](double h) { return std::abs(normalized(m_h - h + 180) - 180); };
        m_h = distance(90) < distance(300) ? 90 : 300;
    }
}
double EditorWheel::radius() const
{
    return std::max(1., std::min(width(), height()) * .5 - 4);
}
QRectF EditorWheel::square() const
{
    const double half = radius() * .52;
    return { width() * .5 - half, height() * .5 - half, half * 2, half * 2 };
}
void EditorWheel::paintEvent(QPaintEvent *)
{
    const QPointF centre(width() * .5, height() * .5);
    const auto box = square();
    const auto r = radius();
    if (m_cache.size() != size() || m_cachedHue != m_h) {
        m_cache = QImage(size(), QImage::Format_ARGB32_Premultiplied);
        m_cache.fill(Qt::transparent);
        if (m_cache.isNull())
            return;
        for (int y = 0; y < height(); ++y) {
            auto *row = reinterpret_cast<QRgb *>(m_cache.scanLine(y));
            for (int x = 0; x < width(); ++x) {
                const QPointF pt(x + .5, y + .5), d = pt - centre;
                QColor c;
                bool enabled;
                if (box.contains(pt)) {
                    const double s = (pt.x() - box.left()) / box.width(),
                                 v = (box.bottom() - pt.y()) / box.height();
                    c = at(m_h, s, v);
                    enabled = permitted(m_h, s, v);
                } else {
                    const double radius2 = QPointF::dotProduct(d, d);
                    if (radius2 > r * r || radius2 < r * r * .78 * .78)
                        continue;
                    const double hue = hueAt(d);
                    c = QColor::fromHsvF(hue / 360, 1, 1);
                    enabled = permitted(hue, 0, 1);
                }
                if (!enabled)
                    c.setAlpha(52);
                row[x] = qPremultiply(c.rgba());
            }
        }
        m_cachedHue = m_h;
    }
    QPainter p(this);
    p.drawImage(0, 0, m_cache);
    p.setRenderHint(QPainter::Antialiasing);
    auto marker = [&](QPointF point, double size) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Qt::black, 3));
        p.drawEllipse(point, size, size);
        p.setPen(QPen(Qt::white, 1.4));
        p.drawEllipse(point, size, size);
    };
    const auto markers = hues();
    for (int i = 0; i < markers.size(); ++i)
        marker(centre + onRing(markers[i], r * .89), i == 0 ? 6 : 3.5);
    marker({ box.left() + box.width() * m_s, box.bottom() - box.height() * m_v }, 4);
}
void EditorWheel::choose(QPointF pos, bool finished)
{
    if (m_drag == Drag::Idle)
        return;
    const auto box = square();
    if (m_drag == Drag::Hue)
        m_h = hueAt(pos - QPointF(width() * .5, height() * .5));
    else {
        m_s = std::clamp((pos.x() - box.left()) / box.width(), 0., 1.);
        m_v = std::clamp((box.bottom() - pos.y()) / box.height(), 0., 1.);
    }
    applyMask();
    if (finished)
        m_drag = Drag::Idle;
    update();
    emit picked(color(), finished);
}
void EditorWheel::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const auto pos = e->position();
    const double distance = QLineF(pos, { width() * .5, height() * .5 }).length();
    if (square().contains(pos))
        m_drag = Drag::Square;
    else if (distance >= radius() * .76 && distance <= radius() + 2)
        m_drag = Drag::Hue;
    choose(pos, false);
}
void EditorWheel::mouseMoveEvent(QMouseEvent *e)
{
    choose(e->position(), false);
}
void EditorWheel::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton)
        choose(e->position(), true);
}
void EditorWheel::keyPressEvent(QKeyEvent *e)
{
    const int step = e->modifiers().testFlag(Qt::ShiftModifier) ? 10 : 1;
    switch (e->key()) {
    case Qt::Key_Left:
        m_h -= step;
        break;
    case Qt::Key_Right:
        m_h += step;
        break;
    case Qt::Key_Up:
        m_v = std::min(1., m_v + step * .01);
        break;
    case Qt::Key_Down:
        m_v = std::max(0., m_v - step * .01);
        break;
    default:
        QWidget::keyPressEvent(e);
        return;
    }
    applyMask();
    update();
    emit picked(color(), true);
}

ColourHistory::ColourHistory(QWidget *parent)
    : QWidget(parent)
{
    setFixedHeight(23);
    setMinimumWidth(120);
    setAccessibleName(tr("Colour history"));
    setToolTip(tr("Recent colours. Click to reuse a colour or right-click to clear."));
    auto reload = [this] {
        m_colours.clear();
        const auto values = Preferences::instance()->value("colour/history").toStringList();
        for (const auto &v : values) {
            const QColor c(v);
            if (c.isValid() && !m_colours.contains(c))
                m_colours.append(c);
            if (m_colours.size() == historyLimit)
                break;
        }
        update();
    };
    connect(Preferences::instance(), &Preferences::changed, this, [reload](const QString &key) {
        if (key == QLatin1String("colour/history"))
            reload();
    });
    reload();
}
void ColourHistory::remember(QColor color)
{
    if (!color.isValid())
        return;
    color = QColor::fromRgba(color.rgba());
    if (!m_colours.isEmpty() && m_colours.first() == color)
        return;
    m_colours.removeAll(color);
    m_colours.prepend(color);
    if (m_colours.size() > historyLimit)
        m_colours.removeLast();
    persist();
}
void ColourHistory::persist()
{
    QStringList values;
    for (const auto &c : std::as_const(m_colours))
        values << c.name(QColor::HexArgb);
    // The compact row only displays the first 20 entries of the dock's history.
    if (!values.isEmpty()) {
        const auto previous = Preferences::instance()->value("colour/history").toStringList();
        for (const auto &entry : previous)
            if (values.size() < 64 && !values.contains(entry))
                values.append(entry);
    }
    Preferences::instance()->setValue("colour/history", values);
    update();
}
void ColourHistory::clear()
{
    m_colours.clear();
    persist();
}
int ColourHistory::columns() const
{
    return std::clamp(width() / 19, 1, historyLimit);
}
void ColourHistory::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    if (m_colours.isEmpty()) {
        p.setPen(palette().color(QPalette::Disabled, QPalette::Text));
        p.drawText(rect(), Qt::AlignCenter, tr("Recent colours"));
        return;
    }
    const int count = columns();
    for (int i = 0; i < count && i < m_colours.size(); ++i) {
        QRect box(i * width() / count, 2, (i + 1) * width() / count - i * width() / count - 2,
            height() - 4);
        paintChecker(&p, box, 4);
        p.fillRect(box, m_colours.at(i));
    }
}
void ColourHistory::mousePressEvent(QMouseEvent *e)
{
    const int i = int(e->position().x() * columns() / std::max(1, width()));
    if (e->button() == Qt::LeftButton && i >= 0 && i < m_colours.size())
        emit chosen(m_colours.at(i));
}
void ColourHistory::contextMenuEvent(QContextMenuEvent *e)
{
    QMenu menu(this);
    for (const auto &c : std::as_const(m_colours)) {
        QPixmap chip(16, 16);
        chip.fill(c);
        menu.addAction(QIcon(chip), c.name(QColor::HexArgb), this, [this, c] { emit chosen(c); });
    }
    menu.addSeparator();
    menu.addAction(tr("Clear Colour History"), this, &ColourHistory::clear);
    menu.exec(e->globalPos());
}
} // namespace wp
