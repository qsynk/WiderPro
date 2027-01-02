#include "panels/colour/ColourSliders.h"

#include "app/Theme.h"
#include "panels/colour/PrintPreview.h"
#include "widerpro_rs.h"
#include "widgets/kit/InlineEdit.h"
#include "widgets/kit/Kit.h"

#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace wp {

namespace {

    constexpr double kRadians = std::numbers::pi / 180;

    double linear(double v)
    {
        return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
    }
    double encoded(double v)
    {
        v = std::clamp(v, 0.0, 1.0);
        return v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1 / 2.4) - 0.055;
    }

    // Lightness 0..1, chroma, hue in degrees.
    std::array<double, 3> toOklch(const QColor &c)
    {
        const double r = linear(c.redF()), g = linear(c.greenF()), b = linear(c.blueF());
        const double l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
        const double m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
        const double s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
        const double okL = 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s;
        const double okA = 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s;
        const double okB = 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s;
        double hue = std::atan2(okB, okA) / kRadians;
        if (hue < 0)
            hue += 360;
        return { okL, std::hypot(okA, okB), hue };
    }

    // False when the screen cannot show it.
    bool oklchToRgb(double okL, double chroma, double hue, double *rgb)
    {
        const double a = chroma * std::cos(hue * kRadians), b = chroma * std::sin(hue * kRadians);
        const double l = std::pow(okL + 0.3963377774 * a + 0.2158037573 * b, 3);
        const double m = std::pow(okL - 0.1055613458 * a - 0.0638541728 * b, 3);
        const double s = std::pow(okL - 0.0894841775 * a - 1.2914855480 * b, 3);
        rgb[0] = 4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s;
        rgb[1] = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s;
        rgb[2] = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s;
        return std::all_of(rgb, rgb + 3, [](double v) { return v >= -1e-4 && v <= 1.0001; });
    }

    QColor fromOklch(double okL, double chroma, double hue)
    {
        double rgb[3];
        if (!oklchToRgb(okL, chroma, hue, rgb)) {
            // Too strong for the screen: the strongest colour of this lightness
            // and hue that can be shown, so the hue stays what was asked for.
            double lo = 0, hi = chroma;
            for (int i = 0; i < 18; ++i) {
                const double mid = (lo + hi) / 2;
                (oklchToRgb(okL, mid, hue, rgb) ? lo : hi) = mid;
            }
            oklchToRgb(okL, lo, hue, rgb);
        }
        return QColor::fromRgbF(float(encoded(rgb[0])), float(encoded(rgb[1])), float(encoded(rgb[2])));
    }

    constexpr double kMaxChroma = 0.33; // The strongest screen colours are near this

    struct ChannelInfo {
        const char *name;
        double max;
        const char *suffix;
        double min = 0;
    };
    const QVector<ChannelInfo> &channelsOf(ColourSliders::Model model)
    {
        static const QVector<ChannelInfo> all[] = {
            { { "R", 255, "" }, { "G", 255, "" }, { "B", 255, "" } },
            { { "H", 360, "\u00b0" }, { "S", 100, "%" }, { "V", 100, "%" } },
            { { "H", 360, "\u00b0" }, { "S", 100, "%" }, { "L", 100, "%" } },
            { { "C", 100, "%" }, { "M", 100, "%" }, { "Y", 100, "%" }, { "K", 100, "%" } },
            { { "L", 100, "%" }, { "C", 100, "%" }, { "H", 360, "\u00b0" } },
            { { "K", 100, "%" } },
            { { "L", 100, "" }, { "a", 127, "", -128 }, { "b", 127, "", -128 } },
            { { "L", 100, "" }, { "C", 150, "" }, { "h", 360, "°" } },
        };
        return all[int(model)];
    }

} // namespace

// ---- ChannelSlider -------------------------------------------------------------------

ChannelSlider::ChannelSlider(QWidget *parent)
    : QWidget(parent)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setCursor(Qt::PointingHandCursor);
}

QSize ChannelSlider::sizeHint() const
{
    return QSize(kit::px(220), kit::px(kit::touch() ? 24 : 20));
}

QSize ChannelSlider::minimumSizeHint() const
{
    return QSize(kit::px(120), sizeHint().height());
}

void ChannelSlider::setChannel(const QString &name, double max, const QString &suffix, double min)
{
    m_min = min;
    m_name = name;
    m_max = max;
    m_suffix = suffix;
    update();
}

void ChannelSlider::setValue(double value)
{
    value = std::clamp(value, m_min, m_max);
    if (m_value == value)
        return;
    m_value = value;
    update();
}

void ChannelSlider::setColours(const QVector<QColor> &colours)
{
    m_colours = colours;
    update();
}

QRectF ChannelSlider::bar() const
{
    const double h = kit::px(10);
    return QRectF(kit::px(16), (height() - h) / 2.0, width() - kit::px(16 + 38), h);
}

void ChannelSlider::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const ThemeColors &c = Theme::colors();
    const QRectF b = bar();
    QLinearGradient g(b.topLeft(), b.topRight());
    for (int i = 0; i < m_colours.size(); ++i)
        g.setColorAt(double(i) / std::max<qsizetype>(1, m_colours.size() - 1), m_colours[i]);
    p.setPen(QPen(c.border, 1));
    p.setBrush(g);
    p.drawRoundedRect(b, b.height() / 2, b.height() / 2);
    const double r = b.height() / 2 + kit::px(2);
    const double x = b.left() + b.height() / 2
        + (b.width() - b.height()) * ((m_value - m_min) / (m_max - m_min));
    p.setPen(QPen(QColor(0, 0, 0, 130), 3));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(QPointF(x, b.center().y()), r - 1, r - 1);
    p.setPen(QPen(Qt::white, 2));
    p.drawEllipse(QPointF(x, b.center().y()), r - 1, r - 1);
    kit::drawLabel(p, QRectF(0, 0, kit::px(14), height()), m_name, c.textDim, Qt::AlignCenter);
    kit::drawLabel(p, QRectF(width() - kit::px(34), 0, kit::px(34), height()),
        QString::number(std::lround(m_value)) + m_suffix, c.text, Qt::AlignRight | Qt::AlignVCenter);
}

void ChannelSlider::dragTo(double x)
{
    const QRectF b = bar();
    const double t = (x - b.left() - b.height() / 2) / std::max(1.0, b.width() - b.height());
    const double v = m_min + std::clamp(t, 0.0, 1.0) * (m_max - m_min);
    if (v == m_value)
        return;
    m_value = v;
    update();
    emit valueChanged(v);
}

void ChannelSlider::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    if (event->position().x() > bar().right() + kit::px(5)) {
        editNumber();
        return;
    }
    m_dragging = true;
    dragTo(event->position().x());
}

void ChannelSlider::mouseMoveEvent(QMouseEvent *event)
{
    if (m_dragging)
        dragTo(event->position().x());
}

void ChannelSlider::mouseReleaseEvent(QMouseEvent *)
{
    if (!m_dragging)
        return;
    m_dragging = false;
    emit released();
}

void ChannelSlider::wheelEvent(QWheelEvent *event)
{
    event->ignore(); // Scrolls the panel; a colour must not change by accident
}

void ChannelSlider::editNumber()
{
    kit::InlineEdit::open(this, QRect(width() - kit::px(44), 0, kit::px(44), height()),
        QString::number(std::lround(m_value)), [this](const QString &text) {
            bool ok = false;
            const double v = kit::parseNumber(text, &ok, m_suffix);
            // Leaving the field as it was must not round the value.
            if (!ok || std::lround(v) == std::lround(m_value))
                return;
            m_value = std::clamp(v, m_min, m_max);
            update();
            emit valueChanged(m_value);
            emit released();
        });
}

// ---- ColourSliders -------------------------------------------------------------------

ColourSliders::ColourSliders(QWidget *parent)
    : QWidget(parent)
    , m_models(new kit::Choice(tr("Model"), this))
    , m_print(new QPushButton(tr("Outside print range – use nearest"), this))
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(kit::px(2));
    m_models->addItems(modelNames());
    m_models->setCurrentIndex(int(m_model));
    v->addWidget(m_models);
    v->addWidget(m_print);
    m_print->setToolTip(tr("Estimated without a printer profile."));
    connect(m_print, &QPushButton::clicked, this, [this] {
        setColour(QColor::fromRgba(print::nearest(colour().rgba())));
        emit colourChanged(colour());
        emit released();
    });
    for (int i = 0; i < 4; ++i) {
        auto *s = new ChannelSlider(this);
        m_sliders << s;
        v->addWidget(s);
        connect(s, &ChannelSlider::valueChanged, this, [this, i](double value) {
            m_channels[size_t(i)] = value;
            refresh();
            emit colourChanged(colour());
        });
        connect(s, &ChannelSlider::released, this, &ColourSliders::released);
    }
    connect(m_models, &QComboBox::currentIndexChanged, this, [this](int i) {
        setModel(Model(i));
        emit modelChanged(i);
    });
    refresh();
}

QStringList ColourSliders::modelNames()
{
    return { QStringLiteral("RGB"), QStringLiteral("HSV"), QStringLiteral("HSL"),
        QStringLiteral("CMYK"), QStringLiteral("OKLCh"), tr("Grey"), QStringLiteral("Lab"),
        QStringLiteral("LCh") };
}

int ColourSliders::channelCount(Model model)
{
    return int(channelsOf(model).size());
}

ColourSliders::Channels ColourSliders::toChannels(Model model, const QColor &colour)
{
    const QColor c = colour.toRgb();
    switch (model) {
    case Model::Rgb:
        return { double(c.red()), double(c.green()), double(c.blue()), 0 };
    case Model::Hsv:
        return { std::max(0.0f, c.hsvHueF()) * 360.0, c.hsvSaturationF() * 100.0, c.valueF() * 100.0, 0 };
    case Model::Hsl:
        return { std::max(0.0f, c.hslHueF()) * 360.0, c.hslSaturationF() * 100.0, c.lightnessF() * 100.0,
            0 };
    case Model::Cmyk: {
        const QColor k = c.toCmyk();
        return { k.cyanF() * 100.0, k.magentaF() * 100.0, k.yellowF() * 100.0, k.blackF() * 100.0 };
    }
    case Model::Oklch: {
        const auto lch = toOklch(c);
        return { lch[0] * 100, std::min(100.0, lch[1] / kMaxChroma * 100), lch[2], 0 };
    }
    case Model::Lab:
    case Model::Lch: {
        Channels v { c.redF(), c.greenF(), c.blueF(), 0 };
        wp_colour_convert(0, model == Model::Lab ? 2 : 3, v.data());
        return v;
    }
    case Model::Grey:
        return { 100 - toOklch(c)[0] * 100, 0, 0, 0 };
    }
    return {};
}

QColor ColourSliders::fromChannels(Model model, const Channels &v, int alpha)
{
    auto part = [&v](size_t i, double max) { return float(std::clamp(v[i] / max, 0.0, 1.0)); };
    // 360 degrees is 0 again, but as the end of the slider it must stay allowed.
    auto hue = [&v](size_t i) { return float(std::fmod(std::clamp(v[i], 0.0, 360.0), 360.0) / 360.0); };
    QColor c;
    switch (model) {
    case Model::Rgb:
        c = QColor::fromRgbF(part(0, 255), part(1, 255), part(2, 255));
        break;
    case Model::Hsv:
        c = QColor::fromHsvF(hue(0), part(1, 100), part(2, 100)).toRgb();
        break;
    case Model::Hsl:
        c = QColor::fromHslF(hue(0), part(1, 100), part(2, 100)).toRgb();
        break;
    case Model::Cmyk:
        c = QColor::fromCmykF(part(0, 100), part(1, 100), part(2, 100), part(3, 100)).toRgb();
        break;
    case Model::Oklch:
        c = fromOklch(part(0, 100), part(1, 100) * kMaxChroma, v[2]);
        break;
    case Model::Lab:
    case Model::Lch: {
        Channels rgb = v;
        wp_colour_convert(model == Model::Lab ? 2 : 3, 0, rgb.data());
        c = QColor::fromRgbF(float(std::clamp(rgb[0], 0., 1.)), float(std::clamp(rgb[1], 0., 1.)),
            float(std::clamp(rgb[2], 0., 1.)));
        break;
    }
    case Model::Grey:
        c = fromOklch(1 - part(0, 100), 0, 0);
        break;
    }
    c.setAlpha(alpha);
    return c;
}

void ColourSliders::setModel(Model model)
{
    if (model == m_model)
        return;
    const QColor c = colour();
    m_model = model;
    m_channels = toChannels(model, c);
    const QSignalBlocker block(m_models);
    m_models->setCurrentIndex(int(model));
    refresh();
}

QColor ColourSliders::colour() const
{
    return fromChannels(m_model, m_channels, m_alpha);
}

void ColourSliders::setColour(const QColor &colour)
{
    if (colour.rgba() == this->colour().rgba())
        return;
    m_alpha = colour.alpha();
    const Channels old = m_channels;
    m_channels = toChannels(m_model, colour);
    const bool grey = colour.hsvSaturation() == 0;
    if (grey && (m_model == Model::Hsv || m_model == Model::Hsl))
        m_channels[0] = old[0];
    if (grey && m_model == Model::Oklch)
        m_channels[2] = old[2];
    refresh();
}

void ColourSliders::refresh()
{
    m_print->setVisible(print::nearest(colour().rgba()) != colour().rgba());
    const auto &info = channelsOf(m_model);
    for (int i = 0; i < m_sliders.size(); ++i) {
        ChannelSlider *s = m_sliders[i];
        s->setVisible(i < info.size());
        if (i >= info.size())
            continue;
        const ChannelInfo &ch = info[i];
        s->setChannel(QString::fromUtf8(ch.name), ch.max, QString::fromUtf8(ch.suffix), ch.min);
        s->setValue(m_channels[size_t(i)]);
        QVector<QColor> stops;
        const int count = ch.max == 360 ? 19 : 9;
        for (int k = 0; k < count; ++k) {
            Channels at = m_channels;
            at[size_t(i)] = ch.min + (ch.max - ch.min) * k / (count - 1);
            stops << fromChannels(m_model, at);
        }
        s->setColours(stops);
    }
}

} // namespace wp
