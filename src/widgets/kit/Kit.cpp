#include "widgets/kit/Kit.h"

#include "app/Preferences.h"
#include "app/Theme.h"
#include "widgets/kit/InlineEdit.h"

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QPainterPath>
#include <QTimerEvent>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace wp::kit {

namespace {

    constexpr int kSlideMs = 130;

    QColor over(const QColor &base, const QColor &top, double amount)
    {
        auto mix = [&](int a, int b) { return int(std::lround(a + (b - a) * amount)); };
        return QColor(mix(base.red(), top.red()), mix(base.green(), top.green()),
            mix(base.blue(), top.blue()));
    }

    void pill(QPainter &p, const QRectF &r, const QColor &fill, const QColor &line = {})
    {
        const double radius = std::min(r.height() / 2.0, double(px(13)));
        p.setPen(line.isValid() ? QPen(line, 1) : QPen(Qt::NoPen));
        p.setBrush(fill);
        p.drawRoundedRect(line.isValid() ? r.adjusted(0.5, 0.5, -0.5, -0.5) : r, radius, radius);
    }

    void ring(QPainter &p, const QRectF &r)
    {
        p.setPen(QPen(Theme::colors().accent, 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(1, 1, -1, -1), px(10), px(10));
    }

    void paintIcon(QPainter &p, const QIcon &icon, const QRectF &r, bool enabled, bool on = false)
    {
        icon.paint(&p, r.toAlignedRect(), Qt::AlignCenter,
            enabled ? QIcon::Normal : QIcon::Disabled, on ? QIcon::On : QIcon::Off);
    }

} // namespace

// ---- Sizes and colours ---------------------------------------------------------

bool touch()
{
    return Preferences::instance()->value("interface/touch", false).toBool();
}

void setTouch(bool on)
{
    if (touch() != on)
        Preferences::instance()->setValue("interface/touch", on);
}

bool animated()
{
    return Preferences::instance()->value("interface/animations", true).toBool();
}

void setAnimated(bool on)
{
    Preferences::instance()->setValue("interface/animations", on);
}

double scale()
{
    return Preferences::instance()->uiScale() * (touch() ? 1.35 : 1.0);
}

int px(double size)
{
    return int(std::lround(size * scale()));
}

int rowHeight()
{
    return px(26);
}

int iconSize()
{
    return px(16);
}

QColor track()
{
    const ThemeColors &c = Theme::colors();
    return over(card(), c.dark ? QColor(Qt::white) : QColor(Qt::black), c.dark ? 0.035 : 0.045);
}

QColor filled()
{
    const ThemeColors &c = Theme::colors();
    return c.dark ? over(card(), Qt::black, 0.55) : QColor(Qt::white);
}

QColor selected()
{
    const ThemeColors &c = Theme::colors();
    return over(card(), c.accent, c.dark ? 0.38 : 0.32);
}

QColor hover()
{
    const ThemeColors &c = Theme::colors();
    return over(card(), c.dark ? QColor(Qt::white) : QColor(Qt::black), c.dark ? 0.08 : 0.07);
}

QColor card()
{
    return Theme::colors().panel;
}

void drawLabel(
    QPainter &p, const QRectF &rect, const QString &text, const QColor &color, int flags)
{
    p.setPen(color);
    const QFontMetricsF fm(p.font());
    p.drawText(rect, flags | Qt::TextSingleLine, fm.elidedText(text, Qt::ElideRight, rect.width()));
}

KitNotifier *KitNotifier::instance()
{
    static KitNotifier *notifier = [] {
        auto *n = new KitNotifier;
        connect(Preferences::instance(), &Preferences::changed, n, [n](const QString &key) {
            if (key == QLatin1String("interface/touch") || key == QLatin1String("appearance/uiScale"))
                emit n->metricsChanged();
        });
        return n;
    }();
    return notifier;
}

// ---- SliderBar -----------------------------------------------------------------

SliderBar::SliderBar(const QString &label, double min, double max, double value, int decimals,
    QWidget *parent)
    : QWidget(parent)
    , m_label(label)
    , m_min(min)
    , m_max(std::max(min, max))
    , m_value(std::clamp(value, m_min, m_max))
    , m_default(m_value)
    , m_decimals(decimals)
{
    setFocusPolicy(Qt::TabFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setCursor(Qt::SizeHorCursor);
    connect(KitNotifier::instance(), &KitNotifier::metricsChanged, this, &QWidget::updateGeometry);
}

void SliderBar::setValue(double value)
{
    value = std::clamp(value, m_min, m_max);
    if (value == m_value)
        return;
    m_value = value;
    update();
}

void SliderBar::setSuffix(const QString &suffix)
{
    m_suffix = suffix;
    update();
}

void SliderBar::setLabel(const QString &label)
{
    m_label = label;
    updateGeometry();
    update();
}

void SliderBar::setIcon(const QIcon &icon)
{
    m_icon = icon;
    updateGeometry();
    update();
}

void SliderBar::setCurve(double gamma)
{
    m_gamma = std::max(0.1, gamma);
    update();
}

void SliderBar::setTrailing(QWidget *widget)
{
    if (m_trailing)
        m_trailing->deleteLater();
    m_trailing = widget;
    if (widget) {
        widget->setParent(this);
        widget->show();
    }
    updateGeometry();
    resizeEvent(nullptr);
}

QString SliderBar::valueText() const
{
    QString text = QLocale::c().toString(m_value, 'f', m_decimals);
    // 40.0 reads better as 40, but 0.50 stays: it says how fine the value is.
    if (m_decimals == 1 && text.endsWith(QLatin1String(".0")))
        text.chop(2);
    return text + m_suffix;
}

QRectF SliderBar::bar() const
{
    QRectF r = QRectF(rect()).adjusted(0, 1, 0, -1);
    if (m_trailing)
        r.setRight(m_trailing->x() - px(2));
    return r;
}

double SliderBar::position(double value) const
{
    if (m_max <= m_min)
        return 0;
    return std::pow(std::clamp((value - m_min) / (m_max - m_min), 0.0, 1.0), 1.0 / m_gamma);
}

double SliderBar::valueAt(double position) const
{
    const double v
        = m_min + (m_max - m_min) * std::pow(std::clamp(position, 0.0, 1.0), m_gamma);
    const double steps = std::pow(10.0, m_decimals);
    return std::clamp(std::round(v * steps) / steps, m_min, m_max);
}

void SliderBar::change(double value)
{
    const double steps = std::pow(10.0, m_decimals);
    value = std::clamp(std::round(value * steps) / steps, m_min, m_max);
    if (value == m_value)
        return;
    m_value = value;
    update();
    emit valueChanged(value);
}

QSize SliderBar::sizeHint() const
{
    const QFontMetrics fm(font());
    int w = px(16) + fm.horizontalAdvance(m_label + QStringLiteral(": 0000") + m_suffix);
    if (!m_icon.isNull())
        w += iconSize() + px(6);
    if (m_trailing)
        w += m_trailing->sizeHint().width() + px(2);
    return QSize(std::max(w, px(120)), rowHeight());
}

QSize SliderBar::minimumSizeHint() const
{
    return QSize(px(60), rowHeight());
}

void SliderBar::resizeEvent(QResizeEvent *)
{
    if (m_trailing) {
        const QSize s = m_trailing->sizeHint();
        m_trailing->setGeometry(width() - s.width(), (height() - s.height()) / 2, s.width(),
            s.height());
    }
    if (m_editor)
        m_editor->setGeometry(bar().toRect());
}

void SliderBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const ThemeColors &c = Theme::colors();
    const QRectF r = bar();
    pill(p, r, m_hover && isEnabled() ? hover() : track());

    // The filled part ends straight, so the value can be read off its edge.
    const double t = position(m_value);
    if (t > 0 && isEnabled()) {
        QPainterPath shape;
        shape.addRoundedRect(r, std::min(r.height() / 2.0, double(px(13))),
            std::min(r.height() / 2.0, double(px(13))));
        p.save();
        p.setClipPath(shape);
        p.fillRect(QRectF(r.left(), r.top(), r.width() * t, r.height()), filled());
        p.fillRect(QRectF(r.left(), r.bottom() - 2, r.width() * t, 2),
            m_dragging || m_hover ? c.accent : over(card(), c.accent, 0.75));
        p.restore();
    }
    if (hasFocus())
        ring(p, r);

    double x = r.left() + px(8);
    if (!m_icon.isNull()) {
        const double s = iconSize();
        paintIcon(p, m_icon, QRectF(x - px(2), r.center().y() - s / 2, s, s), isEnabled());
        x += s + px(4);
    }
    const QString name = m_label.isEmpty() ? QString() : m_label + QStringLiteral(": ");
    const QFontMetricsF fm(font());
    const QString value = valueText();
    const double valueWidth = fm.horizontalAdvance(value);
    const double room = r.right() - px(8) - x;
    const double nameWidth = std::min(fm.horizontalAdvance(name), std::max(0.0, room - valueWidth));
    if (nameWidth > 0)
        drawLabel(p, QRectF(x, r.top(), nameWidth + 1, r.height()), name,
            isEnabled() ? c.text : c.textDim);
    drawLabel(p, QRectF(x + nameWidth, r.top(), room - nameWidth + 1, r.height()), value,
        isEnabled() ? over(c.text, c.accent, 0.65) : c.textDim);
}

void SliderBar::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || !bar().contains(event->position())) {
        event->ignore();
        return;
    }
    if (event->modifiers() & Qt::AltModifier) {
        change(m_default);
        emit editingFinished();
        return;
    }
    m_pressed = true;
    m_dragging = false;
    m_pressPos = event->position();
    m_dragPosition = position(m_value);
}

void SliderBar::mouseMoveEvent(QMouseEvent *event)
{
    if (!m_pressed)
        return;
    const double dx = event->position().x() - m_pressPos.x();
    if (!m_dragging) {
        if (std::abs(dx) < 3)
            return;
        m_dragging = true;
    }
    m_pressPos = event->position();
    // Finer with Shift, and for a pen the further it is drawn off the row.
    const double y = event->position().y();
    const double off = std::max({ 0.0, -y, y - height() });
    const double fine = (event->modifiers() & Qt::ShiftModifier ? 0.1 : 1.0)
        / (1.0 + std::max(0.0, off - kit::px(12)) / kit::px(30));
    m_dragPosition
        = std::clamp(m_dragPosition + dx * fine / std::max(1.0, bar().width()), 0.0, 1.0);
    change(valueAt(m_dragPosition));
}

void SliderBar::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || !m_pressed)
        return;
    m_pressed = false;
    if (m_dragging) {
        m_dragging = false;
        update();
        emit editingFinished();
    } else {
        edit();
    }
}

void SliderBar::keyPressEvent(QKeyEvent *event)
{
    // Shift takes ten steps at once.
    const double step = std::max((m_max - m_min) / 100.0, std::pow(10.0, -m_decimals))
        * (event->modifiers() & Qt::ShiftModifier ? 10.0 : 1.0);
    switch (event->key()) {
    case Qt::Key_Left:
    case Qt::Key_Down:
        change(m_value - step);
        break;
    case Qt::Key_Right:
    case Qt::Key_Up:
        change(m_value + step);
        break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        edit();
        break;
    default:
        QWidget::keyPressEvent(event);
    }
}

void SliderBar::wheelEvent(QWheelEvent *event)
{
    // The panel scrolls. With Ctrl the value changes.
    if (!(event->modifiers() & Qt::ControlModifier)) {
        event->ignore();
        return;
    }
    const double step = std::max(0.01, std::pow(10.0, -m_decimals) / std::max(1e-9, m_max - m_min));
    change(valueAt(position(m_value) + step * event->angleDelta().y() / 120.0));
    event->accept();
}

void SliderBar::enterEvent(QEnterEvent *)
{
    m_hover = true;
    update();
}

void SliderBar::leaveEvent(QEvent *)
{
    m_hover = false;
    update();
}

void SliderBar::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::EnabledChange) {
        setCursor(isEnabled() ? Qt::SizeHorCursor : Qt::ArrowCursor);
        update();
    }
    QWidget::changeEvent(event);
}

void SliderBar::edit()
{
    if ((m_editor && !m_editor->isHidden()) || !isEnabled())
        return; // One that is hidden is only waiting to be deleted
    m_editor = InlineEdit::open(this, bar().toRect(), QLocale::c().toString(m_value, 'f', m_decimals),
        [this](const QString &text) {
            bool ok = false;
            const double v = parseNumber(text, &ok, m_suffix);
            if (!ok)
                return;
            change(v);
            emit editingFinished();
        });
}

// ---- PillRow -------------------------------------------------------------------

namespace {

    // Widths in proportion to the contents, so long names get more room.
    QVector<QRectF> spread(const QRectF &r, const QVector<double> &wanted)
    {
        double total = 0;
        for (double w : wanted)
            total += w;
        const double extra = wanted.isEmpty() ? 0 : (r.width() - total) / double(wanted.size());
        QVector<QRectF> out;
        double x = r.left();
        for (double w : wanted) {
            const double width = extra >= 0 ? w + extra : w * r.width() / std::max(1.0, total);
            out << QRectF(x, r.top(), width, r.height());
            x += width;
        }
        return out;
    }

    void paintPills(QPainter &p, const QVector<QRectF> &cells, const QRectF &mark,
        const QStringList &texts, const QVector<QIcon> &icons, const QVector<bool> &enabled,
        int current, int hovered, bool iconsOnly, bool rowEnabled)
    {
        const ThemeColors &c = Theme::colors();
        if (hovered >= 0 && hovered < cells.size() && hovered != current && rowEnabled)
            pill(p, cells[hovered].adjusted(1, 1, -1, -1), hover());
        if (!mark.isNull())
            pill(p, mark.adjusted(1, 1, -1, -1), rowEnabled ? selected() : hover());
        const QFontMetricsF fm(p.font());
        for (int i = 0; i < cells.size(); ++i) {
            const bool on = rowEnabled && enabled.value(i, true);
            const QIcon icon = icons.value(i);
            const QRectF &r = cells[i];
            const double s = icon.isNull() ? 0 : iconSize();
            const double gap = s > 0 && !iconsOnly ? px(5) : 0;
            const double textWidth = iconsOnly
                ? 0
                : std::min(fm.horizontalAdvance(texts[i]), r.width() - s - gap - px(8));
            double x = r.center().x() - (s + gap + textWidth) / 2;
            if (s > 0) {
                paintIcon(p, icon, QRectF(x, r.center().y() - s / 2, s, s), on);
                x += s + gap;
            }
            if (!iconsOnly)
                drawLabel(p, QRectF(x, r.top(), textWidth + 1, r.height()), texts[i],
                    on ? c.text : c.textDim);
        }
    }

} // namespace

PillRow::PillRow(QWidget *parent)
    : QWidget(parent)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMouseTracking(true);
    setFocusPolicy(Qt::TabFocus);
    m_slide.setDuration(kSlideMs);
    m_slide.setEasingCurve(QEasingCurve::OutCubic);
    connect(&m_slide, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_mark = v.toRectF();
        update();
    });
    connect(KitNotifier::instance(), &KitNotifier::metricsChanged, this, &QWidget::updateGeometry);
}

PillRow::PillRow(const QStringList &texts, int current, QWidget *parent)
    : PillRow(parent)
{
    setItems(texts);
    setCurrent(current);
}

void PillRow::setItems(const QStringList &texts, const QVector<QIcon> &icons)
{
    m_texts = texts;
    m_icons = icons;
    m_enabled = QVector<bool>(texts.size(), true);
    m_hover = -1;
    if (m_current >= texts.size())
        m_current = -1;
    slideTo(m_current);
    updateGeometry();
}

void PillRow::setIconsOnly(bool on)
{
    m_iconsOnly = on;
    updateGeometry();
    update();
}

void PillRow::setItemEnabled(int index, bool on)
{
    if (index >= 0 && index < m_enabled.size()) {
        m_enabled[index] = on;
        update();
    }
}

void PillRow::setCurrent(int index)
{
    if (index == m_current)
        return;
    m_current = index >= 0 && index < m_texts.size() ? index : -1;
    slideTo(m_current);
}

void PillRow::slideTo(int index)
{
    m_slide.stop();
    const QRectF target = index < 0 ? QRectF() : cells().value(index);
    if (animated() && isVisible() && !m_mark.isNull() && !target.isNull()) {
        m_slide.setStartValue(m_mark);
        m_slide.setEndValue(target);
        m_slide.start();
    } else {
        m_mark = target;
        update();
    }
}

QVector<QRectF> PillRow::cells() const
{
    const QFontMetricsF fm(font());
    QVector<double> wanted;
    for (int i = 0; i < m_texts.size(); ++i) {
        const bool icon = !m_icons.value(i).isNull();
        const double text = m_iconsOnly ? 0 : fm.horizontalAdvance(m_texts[i]);
        wanted << px(12) + text + (icon ? iconSize() + (m_iconsOnly ? 0 : px(5)) : 0);
    }
    return spread(QRectF(rect()).adjusted(0, 1, 0, -1), wanted);
}

int PillRow::at(const QPointF &pos) const
{
    const auto all = cells();
    for (int i = 0; i < all.size(); ++i)
        if (all[i].contains(pos))
            return i;
    return -1;
}

QSize PillRow::sizeHint() const
{
    const QFontMetricsF fm(font());
    double w = 0;
    for (int i = 0; i < m_texts.size(); ++i)
        w += px(12) + (m_iconsOnly ? 0 : fm.horizontalAdvance(m_texts[i]))
            + (m_icons.value(i).isNull() ? 0 : iconSize() + px(5));
    return QSize(int(std::ceil(w)), rowHeight());
}

QSize PillRow::minimumSizeHint() const
{
    return QSize(int(m_texts.size()) * px(22), rowHeight());
}

void PillRow::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(0, 1, 0, -1);
    pill(p, r, track());
    paintPills(p, cells(), m_mark, m_texts, m_icons, m_enabled, m_current, m_hover, m_iconsOnly,
        isEnabled());
    if (hasFocus())
        ring(p, r);
}

void PillRow::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    const int i = at(event->position());
    if (i < 0 || !m_enabled.value(i))
        return;
    setCurrent(i);
    emit picked(i); // Also when it was chosen already: some rows act on it
}

void PillRow::mouseMoveEvent(QMouseEvent *event)
{
    const int i = at(event->position());
    if (i != m_hover) {
        m_hover = i;
        update();
    }
}

void PillRow::leaveEvent(QEvent *)
{
    m_hover = -1;
    update();
}

void PillRow::resizeEvent(QResizeEvent *)
{
    m_slide.stop();
    m_mark = cells().value(m_current);
}

void PillRow::keyPressEvent(QKeyEvent *event)
{
    const int step = event->key() == Qt::Key_Right ? 1 : event->key() == Qt::Key_Left ? -1 : 0;
    if (!step) {
        QWidget::keyPressEvent(event);
        return;
    }
    for (int i = m_current + step; i >= 0 && i < count(); i += step)
        if (m_enabled[i]) {
            setCurrent(i);
            emit picked(i);
            return;
        }
}

bool PillRow::event(QEvent *event)
{
    if (event->type() == QEvent::ToolTip && m_iconsOnly) {
        auto *help = static_cast<QHelpEvent *>(event);
        const int i = at(help->pos());
        if (i >= 0)
            QToolTip::showText(help->globalPos(), m_texts[i], this);
        else
            QToolTip::hideText();
        return true;
    }
    return QWidget::event(event);
}

// ---- Toggle --------------------------------------------------------------------

Toggle::Toggle(const QString &text, QWidget *parent)
    : QCheckBox(text, parent)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAttribute(Qt::WA_Hover);
    connect(KitNotifier::instance(), &KitNotifier::metricsChanged, this, &QWidget::updateGeometry);
}

QSize Toggle::sizeHint() const
{
    const QFontMetrics fm(font());
    return QSize(fm.horizontalAdvance(text()) + px(44) + (icon().isNull() ? 0 : kit::iconSize() + px(6)),
        rowHeight());
}

QSize Toggle::minimumSizeHint() const
{
    return QSize(px(60), rowHeight());
}

void Toggle::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const ThemeColors &c = Theme::colors();
    const QRectF r = QRectF(rect()).adjusted(0, 1, 0, -1);
    if (underMouse() && isEnabled())
        pill(p, r, hover());
    if (hasFocus() && focusPolicy() != Qt::NoFocus)
        ring(p, r);

    double x = r.left() + px(8);
    if (!icon().isNull()) {
        const double s = kit::iconSize();
        paintIcon(p, icon(), QRectF(x - px(2), r.center().y() - s / 2, s, s), isEnabled());
        x += s + px(4);
    }
    const double d = px(18);
    const QRectF mark(r.right() - px(5) - d, r.center().y() - d / 2, d, d);
    drawLabel(p, QRectF(x, r.top(), mark.left() - px(4) - x, r.height()), text(),
        isEnabled() ? (isChecked() ? c.text : over(c.textDim, c.text, 0.35)) : c.textDim);

    const QColor line = isEnabled() ? c.accent : c.textDim;
    const QRectF o = mark.adjusted(1, 1, -1, -1);
    if (checkState() == Qt::Unchecked) {
        p.setPen(QPen(over(card(), c.textDim, isEnabled() ? 0.8 : 0.4), 1.6));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(o);
        return;
    }
    p.setPen(QPen(line, 1.8));
    p.setBrush(over(card(), line, isEnabled() ? 0.22 : 0.1));
    p.drawEllipse(o);
    p.setPen(QPen(line, 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    auto pt = [&](double fx, double fy) {
        return QPointF(o.left() + o.width() * fx, o.top() + o.height() * fy);
    };
    if (checkState() == Qt::PartiallyChecked)
        p.drawLine(pt(0.3, 0.5), pt(0.7, 0.5));
    else
        p.drawPolyline(QPolygonF { pt(0.29, 0.52), pt(0.44, 0.67), pt(0.72, 0.36) });
}

// ---- Choice --------------------------------------------------------------------

Choice::Choice(const QString &label, QWidget *parent)
    : QComboBox(parent)
    , m_label(label)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMouseTracking(true);
    setAttribute(Qt::WA_Hover);
    setFocusPolicy(Qt::TabFocus);
    connect(KitNotifier::instance(), &KitNotifier::metricsChanged, this, &QWidget::updateGeometry);
}

void Choice::setLabel(const QString &label)
{
    m_label = label;
    updateGeometry();
    update();
}

int Choice::labelWidth() const
{
    return m_label.isEmpty() ? 0 : QFontMetrics(font()).horizontalAdvance(m_label) + px(16);
}

int Choice::pillsWidth() const
{
    const QFontMetrics fm(font());
    int w = 0;
    for (int i = 0; i < count(); ++i)
        w += fm.horizontalAdvance(itemText(i)) + px(14)
            + (itemIcon(i).isNull() ? 0 : kit::iconSize() + px(5));
    return w;
}

bool Choice::showsPills() const
{
    return !isEditable() && count() >= 2 && count() <= 5
        && labelWidth() + pillsWidth() <= width();
}

QVector<QRectF> Choice::cells() const
{
    const QFontMetricsF fm(font());
    QVector<double> wanted;
    for (int i = 0; i < count(); ++i)
        wanted << fm.horizontalAdvance(itemText(i)) + px(14)
                + (itemIcon(i).isNull() ? 0 : kit::iconSize() + px(5));
    return spread(QRectF(rect()).adjusted(labelWidth(), 1, 0, -1), wanted);
}

int Choice::at(const QPointF &pos) const
{
    const auto all = cells();
    for (int i = 0; i < all.size(); ++i)
        if (all[i].contains(pos))
            return i;
    return -1;
}

QSize Choice::sizeHint() const
{
    const QFontMetrics fm(font());
    int longest = 0;
    for (int i = 0; i < count(); ++i)
        longest = std::max(longest, fm.horizontalAdvance(itemText(i)));
    return QSize(labelWidth() + std::min(longest, px(160)) + px(34), rowHeight());
}

QSize Choice::minimumSizeHint() const
{
    return QSize(px(60), rowHeight());
}

void Choice::paintEvent(QPaintEvent *event)
{
    if (isEditable()) {
        QComboBox::paintEvent(event);
        return;
    }
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const ThemeColors &c = Theme::colors();
    const QRectF r = QRectF(rect()).adjusted(0, 1, 0, -1);
    const QColor ink = isEnabled() ? c.text : c.textDim;
    const int left = labelWidth();
    if (left > 0)
        drawLabel(p, QRectF(r.left() + px(8), r.top(), left - px(8), r.height()), m_label, ink);
    if (showsPills()) {
        const QRectF row = r.adjusted(left, 0, 0, 0);
        pill(p, row, track());
        QStringList texts;
        QVector<QIcon> icons;
        QVector<bool> enabled;
        for (int i = 0; i < count(); ++i) {
            texts << itemText(i);
            icons << itemIcon(i);
            enabled << bool(model()->flags(model()->index(i, modelColumn())) & Qt::ItemIsEnabled);
        }
        const auto all = cells();
        paintPills(p, all, all.value(currentIndex()), texts, icons, enabled, currentIndex(), m_hover,
            false, isEnabled());
        if (hasFocus())
            ring(p, row);
        return;
    }
    pill(p, left > 0 ? r.adjusted(left, 0, 0, 0) : r, underMouse() && isEnabled() ? hover() : track());
    if (hasFocus())
        ring(p, r);
    const double arrow = px(18);
    double x = r.left() + (left > 0 ? left : 0) + px(8);
    if (!itemIcon(currentIndex()).isNull()) {
        const double s = kit::iconSize();
        paintIcon(p, itemIcon(currentIndex()), QRectF(x, r.center().y() - s / 2, s, s), isEnabled());
        x += s + px(5);
    }
    drawLabel(p, QRectF(x, r.top(), r.right() - arrow - x, r.height()),
        currentIndex() < 0 ? placeholderText() : currentText(),
        isEnabled() ? over(c.text, c.accent, left > 0 ? 0.65 : 0.0) : c.textDim);
    p.setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    const QPointF m(r.right() - px(12), r.center().y());
    p.drawPolyline(QPolygonF {
        m + QPointF(-px(3.5), -px(1.5)), m + QPointF(0, px(2)), m + QPointF(px(3.5), -px(1.5)) });
}

void Choice::mousePressEvent(QMouseEvent *event)
{
    if (!showsPills()) {
        QComboBox::mousePressEvent(event);
        return;
    }
    if (event->button() != Qt::LeftButton)
        return;
    const int i = at(event->position());
    if (i < 0 || !(model()->flags(model()->index(i, modelColumn())) & Qt::ItemIsEnabled))
        return;
    setCurrentIndex(i);
    emit activated(i);
}

void Choice::mouseReleaseEvent(QMouseEvent *event)
{
    if (!showsPills())
        QComboBox::mouseReleaseEvent(event);
}

void Choice::mouseMoveEvent(QMouseEvent *event)
{
    const int i = showsPills() ? at(event->position()) : -1;
    if (i != m_hover) {
        m_hover = i;
        update();
    }
}

void Choice::leaveEvent(QEvent *event)
{
    m_hover = -1;
    QComboBox::leaveEvent(event);
    update();
}

void Choice::wheelEvent(QWheelEvent *event)
{
    event->ignore(); // Scrolling a panel must not change settings on the way
}

// ---- Section -------------------------------------------------------------------

Section::Section(const QString &title, QWidget *parent)
    : QWidget(parent)
    , m_title(title)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setCursor(Qt::PointingHandCursor);
    connect(KitNotifier::instance(), &KitNotifier::metricsChanged, this, &QWidget::updateGeometry);
}

void Section::setBody(QWidget *body)
{
    m_body = body;
    if (body)
        body->setVisible(!m_folded);
}

void Section::setFolded(bool folded)
{
    if (folded == m_folded)
        return;
    m_folded = folded;
    if (m_body)
        m_body->setVisible(!folded);
    update();
    emit foldedChanged(folded);
}

QSize Section::sizeHint() const
{
    return QSize(QFontMetrics(font()).horizontalAdvance(m_title) + px(50), rowHeight());
}

void Section::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const ThemeColors &c = Theme::colors();
    const QRectF r = QRectF(rect()).adjusted(0, 1, 0, -1);
    if (m_hover)
        pill(p, r, hover());
    p.setPen(QPen(c.text, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const QPointF m(r.left() + px(11), r.center().y());
    const double a = px(3.5), b = px(1.75);
    if (m_folded)
        p.drawPolyline(QPolygonF { m + QPointF(-b, -a), m + QPointF(b, 0), m + QPointF(-b, a) });
    else
        p.drawPolyline(QPolygonF { m + QPointF(-a, -b), m + QPointF(0, b), m + QPointF(a, -b) });
    QFont f = font();
    f.setWeight(QFont::DemiBold);
    p.setFont(f);
    const double x = r.left() + px(22);
    const double w = QFontMetricsF(f).horizontalAdvance(m_title);
    drawLabel(p, QRectF(x, r.top(), std::min(w + 2, r.right() - x), r.height()), m_title, c.text);
    p.setPen(QPen(c.border, 1));
    if (x + w + px(10) < r.right() - px(6))
        p.drawLine(QPointF(x + w + px(10), r.center().y()), QPointF(r.right() - px(6), r.center().y()));
}

void Section::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()))
        setFolded(!m_folded);
}

void Section::enterEvent(QEnterEvent *)
{
    m_hover = true;
    update();
}

void Section::leaveEvent(QEvent *)
{
    m_hover = false;
    update();
}

// ---- IconButton ----------------------------------------------------------------

IconButton::IconButton(const QString &iconName, const QString &tip, QWidget *parent)
    : QToolButton(parent)
{
    setToolTip(tip);
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_Hover);
    setIconName(iconName);
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this]() {
        if (!m_iconName.isEmpty())
            setIconName(m_iconName);
    });
    connect(KitNotifier::instance(), &KitNotifier::metricsChanged, this, &QWidget::updateGeometry);
}

IconButton::IconButton(QAction *action, QWidget *parent)
    : IconButton(QString(), QString(), parent)
{
    setDefaultAction(action);
}

void IconButton::setIconName(const QString &name)
{
    m_iconName = name;
    if (!name.isEmpty())
        setIcon(wp::icon(name));
}

void IconButton::setShape(Shape shape)
{
    m_shape = shape;
    update();
}

void IconButton::setHasMore(bool on)
{
    m_more = on;
    update();
}

void IconButton::setExtent(int size)
{
    m_extent = size;
    updateGeometry();
}

QSize IconButton::sizeHint() const
{
    return QSize(px(m_extent), px(m_extent));
}

void IconButton::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const ThemeColors &c = Theme::colors();
    const double side = std::min(width(), height());
    const QRectF r(QRectF(rect()).center() - QPointF(side / 2, side / 2), QSizeF(side, side));
    const double radius = m_shape == Shape::Round ? side / 2 : px(8);
    const bool on = isCheckable() && isChecked();
    QColor back;
    if (on)
        back = m_shape == Shape::Round ? c.accent : selected();
    else if (isEnabled() && (isDown() || underMouse()))
        back = hover();
    if (back.isValid()) {
        p.setPen(Qt::NoPen);
        p.setBrush(back);
        p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
    }
    const double s = std::round(side * (m_shape == Shape::Round ? 0.6 : 0.62));
    const QRect where(QPoint(int(r.center().x() - s / 2), int(r.center().y() - s / 2)),
        QSize(int(s), int(s)));
    if (on && m_shape == Shape::Round) {
        // The icon in the colour that reads on the accent.
        QPixmap pm = icon().pixmap(where.size(), devicePixelRatioF());
        QPainter ip(&pm);
        ip.setCompositionMode(QPainter::CompositionMode_SourceIn);
        ip.fillRect(pm.rect(), c.accentText);
        ip.end();
        p.drawPixmap(where, pm);
    } else {
        icon().paint(&p, where, Qt::AlignCenter, isEnabled() ? QIcon::Normal : QIcon::Disabled,
            on ? QIcon::On : QIcon::Off);
    }
    if (m_more) {
        const QPointF corner = r.bottomRight() - QPointF(px(4), px(4));
        p.setPen(Qt::NoPen);
        p.setBrush(on && m_shape == Shape::Round ? c.accentText : c.textDim);
        p.drawPolygon(QPolygonF { corner, corner - QPointF(px(5), 0), corner - QPointF(0, px(5)) });
    }
}

void IconButton::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && (m_more || m_holdable) && isEnabled())
        m_holdTimer = startTimer(350);
    QToolButton::mousePressEvent(event);
}

void IconButton::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_holdTimer) {
        killTimer(m_holdTimer);
        m_holdTimer = 0;
    }
    QToolButton::mouseReleaseEvent(event);
}

void IconButton::contextMenuEvent(QContextMenuEvent *event)
{
    if (!m_more) {
        QToolButton::contextMenuEvent(event);
        return;
    }
    event->accept();
    emit held();
}

void IconButton::timerEvent(QTimerEvent *event)
{
    if (event->timerId() != m_holdTimer) {
        QToolButton::timerEvent(event);
        return;
    }
    killTimer(m_holdTimer);
    m_holdTimer = 0;
    setDown(false);
    emit held();
}

// ---- Card ----------------------------------------------------------------------

Card::Card(QWidget *window)
    : QWidget(window->window())
{
    setAttribute(Qt::WA_NoMousePropagation);
    setFocusPolicy(Qt::ClickFocus);
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(kShadow + 4, kShadow + 4, kShadow + 4, kShadow + 4);
    v->setSpacing(0);
    hide();
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this,
        qOverload<>(&QWidget::update));
}

void Card::setContent(QWidget *content)
{
    if (m_content)
        m_content->deleteLater();
    m_content = content;
    if (!content)
        return;
    layout()->addWidget(content);
    content->installEventFilter(this);
    content->show();
    if (isVisible())
        adjust();
}

void Card::openAt(QWidget *anchor, Qt::Edge side)
{
    m_anchor = anchor;
    openAt(QRect(anchor->mapTo(parentWidget(), QPoint(0, 0)), anchor->size()), side);
}

void Card::openAt(const QRect &anchorInWindow, Qt::Edge side)
{
    m_anchorRect = anchorInWindow;
    m_side = side;
    place();
    show();
    raise();
    qApp->installEventFilter(this);
}

void Card::adjust()
{
    if (isVisible())
        place();
}

void Card::place()
{
    layout()->activate();
    QWidget *host = parentWidget();
    QRect room = host->rect().adjusted(4, 4, -4, -4);
    // The shadow may lie outside the room, the card itself not.
    const QSize outer = sizeHint();
    QSize inner = outer - QSize(2 * kShadow, 2 * kShadow);
    QRect a = m_anchorRect;
    // A window too small for the card, such as a floating panel: the card
    // becomes a window of its own, so that nothing of it is cut off.
    const bool own = inner.width() > room.width() || inner.height() > room.height();
    if (own != isWindow()) {
        const bool shown = isVisible();
        setParent(host, own ? Qt::Tool | Qt::FramelessWindowHint : Qt::Widget);
        setAttribute(Qt::WA_TranslucentBackground, own);
        if (shown)
            show();
    }
    if (own) {
        room = host->screen()->availableGeometry().adjusted(4, 4, -4, -4);
        a.translate(host->mapToGlobal(QPoint(0, 0)));
    }
    inner = inner.boundedTo(room.size());
    const int gap = px(6);
    Qt::Edge side = m_side;
    if (side == Qt::RightEdge && a.right() + gap + inner.width() > room.right()
        && a.left() - gap - inner.width() >= room.left())
        side = Qt::LeftEdge;
    else if (side == Qt::LeftEdge && a.left() - gap - inner.width() < room.left())
        side = Qt::RightEdge;
    else if (side == Qt::BottomEdge && a.bottom() + gap + inner.height() > room.bottom()
        && a.top() - gap - inner.height() >= room.top())
        side = Qt::TopEdge;
    else if (side == Qt::TopEdge && a.top() - gap - inner.height() < room.top())
        side = Qt::BottomEdge;
    QPoint pos;
    switch (side) {
    case Qt::LeftEdge:
        pos = QPoint(a.left() - gap - inner.width(), a.center().y() - inner.height() / 2);
        break;
    case Qt::TopEdge:
        pos = QPoint(a.center().x() - inner.width() / 2, a.top() - gap - inner.height());
        break;
    case Qt::BottomEdge:
        pos = QPoint(a.center().x() - inner.width() / 2, a.bottom() + gap);
        break;
    default:
        pos = QPoint(a.right() + gap, a.center().y() - inner.height() / 2);
    }
    pos.setX(std::clamp(pos.x(), room.left(), std::max(room.left(), room.right() - inner.width() + 1)));
    pos.setY(std::clamp(pos.y(), room.top(), std::max(room.top(), room.bottom() - inner.height() + 1)));
    setGeometry(QRect(pos, inner).adjusted(-kShadow, -kShadow, kShadow, kShadow));
}

void Card::dismiss()
{
    if (isHidden())
        return;
    qApp->removeEventFilter(this);
    hide();
    emit closed();
}

void Card::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const ThemeColors &c = Theme::colors();
    const QRectF r = QRectF(rect()).adjusted(kShadow, kShadow, -kShadow, -kShadow);
    const double radius = px(12);
    p.setPen(Qt::NoPen);
    for (int i = kShadow; i > 0; i -= 2) {
        const double t = 1.0 - double(i) / kShadow;
        p.setBrush(QColor(0, 0, 0, int(4 + (c.dark ? 26 : 13) * t * t)));
        p.drawRoundedRect(r.adjusted(-i, -i + 3, i, i + 3), radius + i, radius + i);
    }
    p.setPen(QPen(over(card(), c.dark ? QColor(Qt::white) : QColor(Qt::black), 0.12), 1));
    p.setBrush(card());
    p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
}

bool Card::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_content && event->type() == QEvent::LayoutRequest) {
        QMetaObject::invokeMethod(this, [this]() { adjust(); }, Qt::QueuedConnection);
        return false;
    }
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::TabletPress:
    case QEvent::TouchBegin: {
        auto *w = qobject_cast<QWidget *>(watched);
        if (!w || !isVisible() || m_pinned)
            break;
        // Menus and lists that belong to a control in the card are windows of their own.
        if (w == this || isAncestorOf(w) || w->window() != parentWidget()->window())
            break;
        // The button that opened the card closes it itself.
        if (m_anchor && (w == m_anchor || m_anchor->isAncestorOf(w)))
            break;
        dismiss();
        break;
    }
    case QEvent::ShortcutOverride:
        // In a text field Escape only leaves the field.
        if (isVisible() && !m_pinned && !qobject_cast<InlineEdit *>(watched)
            && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
            event->accept(); // Escape closes the card, not the current gesture
            return true;
        }
        break;
    case QEvent::KeyPress: {
        // Taken here, or the key would still reach what has the focus below.
        auto *w = qobject_cast<QWidget *>(watched);
        if (w && w->window() == window() && isVisible() && !m_pinned
            && !qobject_cast<InlineEdit *>(watched)
            && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
            dismiss();
            return true;
        }
        break;
    }
    case QEvent::Resize:
        if (watched == parentWidget() && isVisible())
            QMetaObject::invokeMethod(this, [this]() { adjust(); }, Qt::QueuedConnection);
        break;
    default:
        break;
    }
    return QWidget::eventFilter(watched, event);
}

void Card::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape)
        dismiss();
    else
        QWidget::keyPressEvent(event);
}

} // namespace wp::kit
