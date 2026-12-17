#include "widgets/colour/ColourEditor.h"

#include "app/Theme.h"
#include "widgets/colour/ColourWidgets.h"
#include "widgets/colour/EditorWheel.h"

#include <QSettings>
#include <QStackedWidget>

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpressionValidator>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

// "Current / New" comparison chip.
class CompareChip : public QWidget {
public:
    explicit CompareChip(QWidget *parent)
        : QWidget(parent)
    {
        setFixedSize(54, 24);
        setToolTip(QObject::tr("Left: original colour, right: new colour"));
    }
    void setColors(const QColor &oldC, const QColor &newC)
    {
        m_old = oldC;
        m_new = newC;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRect r = rect().adjusted(0, 0, -1, -1);
        QPainterPath clip;
        clip.addRoundedRect(r, 5, 5);
        p.setClipPath(clip);
        paintChecker(&p, r, 6);
        p.fillRect(QRect(r.left(), r.top(), r.width() / 2, r.height() + 1), m_old);
        p.fillRect(QRect(r.center().x(), r.top(), r.width() / 2 + 1, r.height() + 1), m_new);
        p.setClipping(false);
        p.setPen(Theme::colors().border);
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 5, 5);
    }

private:
    QColor m_old = Qt::black, m_new = Qt::black;
};

QSpinBox *makeSpin(int max, QWidget *parent)
{
    auto *s = new QSpinBox(parent);
    s->setRange(0, max);
    s->setButtonSymbols(QAbstractSpinBox::NoButtons);
    s->setAlignment(Qt::AlignRight);
    s->setKeyboardTracking(false);
    return s;
}

} // namespace

ColourEditor::ColourEditor(QWidget *parent)
    : QWidget(parent)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(6);

    // Type row
    auto *typeRow = new QHBoxLayout;
    typeRow->setSpacing(6);
    m_type = new QComboBox(this);
    m_type->addItems({ tr("Solid"), tr("Linear gradient"), tr("Radial gradient") });
    typeRow->addWidget(m_type, 1);
    m_angle = new QDoubleSpinBox(this);
    m_angle->setRange(-360, 360);
    m_angle->setDecimals(0);
    m_angle->setSuffix(QStringLiteral("°"));
    m_angle->setWrapping(true);
    m_angle->setKeyboardTracking(false);
    m_angle->setToolTip(tr("Gradient angle (0 = left to right)"));
    typeRow->addWidget(m_angle);
    root->addLayout(typeRow);

    // Gradient stops
    m_gradientBox = new QWidget(this);
    auto *gl = new QVBoxLayout(m_gradientBox);
    gl->setContentsMargins(0, 0, 0, 0);
    m_bar = new GradientBar(m_gradientBox);
    gl->addWidget(m_bar);
    root->addWidget(m_gradientBox);

    auto *pickerMode = new QComboBox(this);
    pickerMode->setObjectName(QStringLiteral("colourPickerMode"));
    pickerMode->addItems({tr("HSV square"), tr("HSV wheel"), tr("HSL wheel")});
    root->addWidget(pickerMode);
    auto *stack = new QStackedWidget(this);
    m_picker = new HsvPicker(stack);
    m_picker->setMinimumHeight(110);
    stack->addWidget(m_picker);
    m_wheel = new EditorWheel(stack);
    stack->addWidget(m_wheel);
    root->addWidget(stack, 1);
    auto *wheelOptions = new QWidget(this);
    auto *row = new QHBoxLayout(wheelOptions);
    row->setContentsMargins(0, 0, 0, 0);
    auto *harmony = new QComboBox(wheelOptions);
    harmony->setToolTip(tr("Colour harmony"));
    harmony->addItems({tr("Single"), tr("Complementary"), tr("Analogous"),
        tr("Split complementary"), tr("Triad"), tr("Tetrad")});
    auto *mask = new QComboBox(wheelOptions);
    mask->setToolTip(tr("Gamut mask"));
    mask->addItems({tr("Full gamut"), tr("Warm"), tr("Cool"), tr("Muted"), tr("Pastel")});
    for (auto *combo : {harmony, mask}) {
        combo->setMinimumWidth(45);
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        row->addWidget(combo, 1);
    }
    root->addWidget(wheelOptions);
    auto changeMode = [this, stack, wheelOptions](int index) {
        m_wheel->setHsl(index == 2);
        stack->setCurrentIndex(index ? 1 : 0);
        wheelOptions->setVisible(index != 0);
        QSettings().setValue("colour/picker", index);
    };
    QSettings settings;
    pickerMode->setCurrentIndex(std::clamp(settings.value("colour/picker").toInt(), 0, 2));
    changeMode(pickerMode->currentIndex());
    connect(pickerMode, &QComboBox::currentIndexChanged, this, changeMode);
    connect(harmony, &QComboBox::currentIndexChanged, this, [this](int i) {
        m_wheel->setHarmony(EditorWheel::Harmony(i));
        QSettings().setValue("colour/harmony", i);
    });
    connect(mask, &QComboBox::currentIndexChanged, this, [this](int i) {
        m_wheel->setMask(EditorWheel::Mask(i));
        QSettings().setValue("colour/gamut", i);
    });
    harmony->setCurrentIndex(std::clamp(settings.value("colour/harmony").toInt(), 0, 5));
    mask->setCurrentIndex(std::clamp(settings.value("colour/gamut").toInt(), 0, 4));
    connect(m_wheel, &EditorWheel::picked, this, &ColourEditor::editedColor);
    m_history = new ColourHistory(this);
    root->addWidget(m_history);
    connect(m_history, &ColourHistory::chosen, this, &ColourEditor::setColor);
    connect(this, &ColourEditor::interactionFinished, this, [this] { m_history->remember(color()); });
    m_alpha = new AlphaSlider(this);
    root->addWidget(m_alpha);

    // Numeric fields: two columns of label + spin.
    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(6);
    grid->setVerticalSpacing(4);
    m_r = makeSpin(255, this);
    m_g = makeSpin(255, this);
    m_b = makeSpin(255, this);
    m_aSpin = makeSpin(255, this);
    m_hSpin = makeSpin(359, this);
    m_sSpin = makeSpin(100, this);
    m_vSpin = makeSpin(100, this);
    m_sSpin->setSuffix(QStringLiteral("%"));
    m_vSpin->setSuffix(QStringLiteral("%"));
    m_hSpin->setSuffix(QStringLiteral("°"));
    auto addField = [&](int row, int col, const QString &label, QSpinBox *spin) {
        auto *l = new QLabel(label, this);
        l->setProperty("dim", true);
        grid->addWidget(l, row, col * 2);
        grid->addWidget(spin, row, col * 2 + 1);
    };
    addField(0, 0, tr("R"), m_r);
    addField(1, 0, tr("G"), m_g);
    addField(2, 0, tr("B"), m_b);
    addField(0, 1, tr("H"), m_hSpin);
    addField(1, 1, tr("S"), m_sSpin);
    addField(2, 1, tr("V"), m_vSpin);
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(3, 1);
    root->addLayout(grid);

    auto *bottom = new QHBoxLayout;
    bottom->setSpacing(6);
    auto *al = new QLabel(tr("A"), this);
    al->setProperty("dim", true);
    bottom->addWidget(al);
    bottom->addWidget(m_aSpin, 1);
    m_hex = new QLineEdit(this);
    m_hex->setMaxLength(7);
    m_hex->setPlaceholderText(QStringLiteral("#RRGGBB"));
    m_hex->setValidator(new QRegularExpressionValidator(
        QRegularExpression(QStringLiteral("#?[0-9A-Fa-f]{0,6}")), m_hex));
    m_hex->setToolTip(tr("Hex colour"));
    bottom->addWidget(m_hex, 2);
    root->addLayout(bottom);

    auto *last = new QHBoxLayout;
    last->setSpacing(6);
    auto *chip = new CompareChip(this);
    m_chip = chip;
    last->addWidget(chip);
    last->addStretch(1);
    m_dropper = new QToolButton(this);
    m_dropper->setIcon(icon(QStringLiteral("tools/dropper")));
    if (m_dropper->icon().isNull())
        m_dropper->setText(tr("Pick"));
    m_dropper->setToolTip(tr("Eyedropper: pick a colour from the canvas"));
    last->addWidget(m_dropper);
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, m_dropper, [this]() {
        const QIcon ic = icon(QStringLiteral("tools/dropper"));
        if (!ic.isNull())
            m_dropper->setIcon(ic);
    });
    root->addLayout(last);

    // Wiring
    connect(m_picker, &HsvPicker::hsvChanged, this, [this](double h, double s, double v) {
        m_h = h;
        m_s = s;
        m_v = v;
        editedColor(QColor::fromHsvF(h / 360.0, s, v, m_a), false);
    });
    connect(m_alpha, &AlphaSlider::alphaChanged, this, [this](double a) {
        m_a = a;
        editedColor(QColor::fromHsvF(m_h / 360.0, m_s, m_v, m_a), false);
    });
    connect(m_picker, &HsvPicker::released, this, &ColourEditor::interactionFinished);
    connect(m_alpha, &AlphaSlider::released, this, &ColourEditor::interactionFinished);
    for (QSpinBox *s : { m_r, m_g, m_b, m_aSpin })
        connect(s, &QSpinBox::valueChanged, this, [this]() { fromRgbFields(); });
    for (QSpinBox *s : { m_hSpin, m_sSpin, m_vSpin })
        connect(s, &QSpinBox::valueChanged, this, [this]() { fromHsvFields(); });
    connect(m_hex, &QLineEdit::editingFinished, this, [this]() {
        QString t = m_hex->text().trimmed();
        if (!t.startsWith(QLatin1Char('#')))
            t.prepend(QLatin1Char('#'));
        QColor c(t);
        if (!c.isValid()) {
            syncFields(color());
            return;
        }
        c.setAlpha(int(std::round(m_a * 255)));
        editedColor(c, true);
    });
    connect(m_dropper, &QToolButton::clicked, this, &ColourEditor::eyedropperRequested);
    connect(m_type, &QComboBox::activated, this, [this](int i) { setType(Swatch::Type(i)); });
    connect(m_angle, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (!m_updating)
            setAngle(v);
    });
    connect(m_bar, &GradientBar::stopsChanged, this, [this](bool finished) {
        m_sw.stops = m_bar->stops();
        emitEdited(finished);
    });
    connect(m_bar, &GradientBar::selectionChanged, this, [this](int) { syncFields(color()); });

    syncType();
    syncFields(color());
}

QColor ColourEditor::color() const
{
    if (m_sw.type != Swatch::Type::Solid && !m_sw.stops.isEmpty()) {
        const int i = std::clamp(m_bar->selected(), 0, int(m_sw.stops.size()) - 1);
        return m_sw.stops[i].second;
    }
    return m_sw.color;
}

void ColourEditor::setEditingEnabled(bool on)
{
    setEnabled(on);
}

void ColourEditor::setSwatch(const Swatch &swatch)
{
    const bool newId = swatch.id != m_loadedId;
    m_sw = swatch;
    if (m_sw.type != Swatch::Type::Solid && m_sw.stops.size() < 2)
        m_sw.stops = { { 0.0, m_sw.color }, { 1.0, m_sw.color.darker(200) } };
    m_loadedId = swatch.id;
    m_updating = true;
    m_bar->setStops(m_sw.stops);
    if (newId)
        m_bar->setSelected(0);
    m_updating = false;
    if (newId)
        m_original = color();
    syncType();
    // Keep the hue when the colour only lost its chroma (grey/black).
    syncFields(color());
}

void ColourEditor::syncType()
{
    m_updating = true;
    m_type->setCurrentIndex(int(m_sw.type));
    m_gradientBox->setVisible(m_sw.type != Swatch::Type::Solid);
    m_angle->setVisible(m_sw.type == Swatch::Type::LinearGradient);
    m_angle->setValue(m_sw.gradientAngle);
    m_updating = false;
}

void ColourEditor::syncFields(const QColor &c, QObject *source)
{
    m_updating = true;
    // Preserve hue/saturation when the incoming colour is the same RGB.
    const QColor held = QColor::fromHsvF(m_h / 360.0, m_s, m_v);
    if (held.rgb() != c.rgb()) {
        double h = c.hsvHueF() * 360.0, s = c.hsvSaturationF(), v = c.valueF();
        if (h < 0)
            h = m_h; // Achromatic: keep hue
        m_h = h;
        m_s = s;
        m_v = v;
    }
    m_a = c.alphaF();
    m_picker->setHsv(m_h, m_s, m_v);
    if (m_wheel->color().rgba64() != c.rgba64())
        m_wheel->setColor(c);
    m_alpha->setColor(c);
    m_alpha->setAlpha(m_a);
    auto set = [&](QSpinBox *s, int v) {
        if (s != source)
            s->setValue(v);
    };
    set(m_r, c.red());
    set(m_g, c.green());
    set(m_b, c.blue());
    set(m_aSpin, c.alpha());
    set(m_hSpin, int(std::floor(m_h)));
    set(m_sSpin, int(std::round(m_s * 100)));
    set(m_vSpin, int(std::round(m_v * 100)));
    if (source != m_hex)
        m_hex->setText(c.name(QColor::HexRgb).toUpper());
    static_cast<CompareChip *>(m_chip)->setColors(m_original, c);
    m_updating = false;
}

void ColourEditor::fromRgbFields()
{
    if (m_updating)
        return;
    const QColor c(m_r->value(), m_g->value(), m_b->value(), m_aSpin->value());
    editedColor(c, true);
}

void ColourEditor::fromHsvFields()
{
    if (m_updating)
        return;
    m_h = m_hSpin->value();
    m_s = m_sSpin->value() / 100.0;
    m_v = m_vSpin->value() / 100.0;
    editedColor(QColor::fromHsvF(m_h / 360.0, m_s, m_v, m_aSpin->value() / 255.0), true);
}

void ColourEditor::editedColor(const QColor &c, bool finished)
{
    if (m_sw.type != Swatch::Type::Solid && !m_sw.stops.isEmpty()) {
        const int i = std::clamp(m_bar->selected(), 0, int(m_sw.stops.size()) - 1);
        m_sw.stops[i].second = c;
        m_updating = true;
        m_bar->setStops(m_sw.stops);
        m_updating = false;
        m_sw.color = m_sw.stops.first().second;
    } else {
        m_sw.color = c;
    }
    syncFields(c, nullptr);
    emitEdited(finished);
}

void ColourEditor::setColor(const QColor &c)
{
    if (c.isValid())
        editedColor(c, true);
}

void ColourEditor::setType(Swatch::Type type)
{
    if (type == m_sw.type) {
        syncType();
        return;
    }
    if (type != Swatch::Type::Solid && m_sw.stops.size() < 2) {
        QColor end = m_sw.color;
        end = end.darker(200);
        m_sw.stops = { { 0.0, m_sw.color }, { 1.0, end } };
        m_bar->setStops(m_sw.stops);
        m_bar->setSelected(0);
    }
    m_sw.type = type;
    if (type != Swatch::Type::Solid && !m_sw.stops.isEmpty())
        m_sw.color = m_sw.stops.first().second;
    syncType();
    syncFields(color());
    emitEdited(true);
}

void ColourEditor::setAngle(double degrees)
{
    m_sw.gradientAngle = degrees;
    emitEdited(true);
}

void ColourEditor::emitEdited(bool finished)
{
    emit edited(m_sw, finished);
    if (finished)
        emit interactionFinished();
}

} // namespace wp
