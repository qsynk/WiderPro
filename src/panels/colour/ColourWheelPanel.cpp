#include "panels/colour/ColourWheelPanel.h"

#include "app/Theme.h"
#include "core/Document.h"
#include "panels/colour/ColourOps.h"
#include "widgets/OptionsForm.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QToolButton>
#include <QVBoxLayout>

#include <cmath>

namespace wp {

namespace {

    QPixmap colorChipPixmap(const QColor &c, int size)
    {
        QPixmap pm(size, size);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(Theme::colors().border, 1));
        p.setBrush(c);
        p.drawRoundedRect(QRectF(0.5, 0.5, size - 1, size - 1), 3, 3);
        return pm;
    }

} // namespace

ColourWheelPanel::ColourWheelPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outer->addWidget(scroll);

    auto *content = new QWidget;
    auto *v = new QVBoxLayout(content);
    v->setContentsMargins(10, 8, 10, 10);
    v->setSpacing(8);
    scroll->setWidget(content);

    // --- Model (HSV / HLS) and inner shape (Square / Triangle) toggles ---
    auto *topRow = new QHBoxLayout;
    topRow->setSpacing(4);

    auto makeToggle = [](const QString &text, const QString &tip) {
        auto *b = new QToolButton;
        b->setText(text);
        b->setToolTip(tip);
        b->setCheckable(true);
        b->setAutoRaise(true);
        return b;
    };

    m_hsvBtn = makeToggle(tr("HSV"), tr("Hue / Saturation / Value model"));
    m_hlsBtn = makeToggle(tr("HLS"), tr("Hue / Lightness / Saturation model"));
    m_hsvBtn->setChecked(true);
    m_squareBtn = makeToggle(tr("Square"), tr("Inscribed saturation/value square"));
    m_triBtn = makeToggle(tr("Triangle"), tr("Inscribed equilateral triangle"));
    m_squareBtn->setChecked(true);

    topRow->addWidget(m_hsvBtn);
    topRow->addWidget(m_hlsBtn);
    topRow->addStretch(1);
    topRow->addWidget(m_squareBtn);
    topRow->addWidget(m_triBtn);
    v->addLayout(topRow);

    // --- Colour Wheel ---
    m_wheel = new ColourWheel(content);
    m_wheel->setMinimumHeight(200);
    v->addWidget(m_wheel, 1);

    // --- Readout row ---
    auto *infoRow = new QHBoxLayout;
    infoRow->setSpacing(6);
    m_swatchChip = new QLabel;
    m_swatchChip->setFixedSize(22, 22);
    m_readout = new QLabel;
    auto *addSwatchBtn = new QPushButton(tr("+ Swatch"));
    addSwatchBtn->setToolTip(tr("Add wheel colour as a new swatch in the active palette"));
    infoRow->addWidget(m_swatchChip);
    infoRow->addWidget(m_readout, 1);
    infoRow->addWidget(addSwatchBtn);
    v->addLayout(infoRow);

    m_note = new QLabel;
    m_note->setWordWrap(true);
    m_note->setVisible(false);
    v->addWidget(m_note);

    // --- Colour Harmony (G167) ---
    auto *form = new QFormLayout;
    form->setContentsMargins(0, 4, 0, 0);
    form->setSpacing(6);

    m_harmonyCombo = new QComboBox;
    for (int i = 0; i <= int(ColourWheel::Harmony::Monochromatic); ++i) {
        const auto h = static_cast<ColourWheel::Harmony>(i);
        m_harmonyCombo->addItem(ColourWheel::harmonyName(h), i);
    }
    form->addRow(tr("Harmony"), m_harmonyCombo);

    m_harmonyStrip = new QWidget;
    m_harmonyLayout = new QHBoxLayout(m_harmonyStrip);
    m_harmonyLayout->setContentsMargins(0, 0, 0, 0);
    m_harmonyLayout->setSpacing(4);

    auto *harmRow = new QHBoxLayout;
    harmRow->setContentsMargins(0, 0, 0, 0);
    harmRow->setSpacing(4);
    harmRow->addWidget(m_harmonyStrip, 1);
    m_addHarmonyBtn = new QPushButton(tr("Add Set"));
    m_addHarmonyBtn->setToolTip(tr("Add all harmony colours to the active palette"));
    harmRow->addWidget(m_addHarmonyBtn);
    auto *harmHost = new QWidget;
    harmHost->setLayout(harmRow);
    form->addRow(tr("Swatches"), harmHost);

    // --- Gamut Mask (G167) ---
    m_gamutCombo = new QComboBox;
    for (int i = 0; i <= int(ColourWheel::GamutMask::Triad); ++i) {
        const auto gm = static_cast<ColourWheel::GamutMask>(i);
        m_gamutCombo->addItem(ColourWheel::gamutMaskName(gm), i);
    }
    form->addRow(tr("Gamut Mask"), m_gamutCombo);

    m_gamutRot = new SliderSpin(0.0, 360.0, 0.0, 0);
    m_gamutRot->setSuffix(QStringLiteral("\u00b0"));
    m_gamutRot->setEnabled(false);
    form->addRow(tr("Mask Angle"), m_gamutRot);

    m_gamutConstrain = new QCheckBox(tr("Constrain picks inside gamut"));
    m_gamutConstrain->setEnabled(false);
    form->addRow(QString(), m_gamutConstrain);

    v->addLayout(form);

    // --- Connections ---
    connect(m_hsvBtn, &QToolButton::clicked, this, [this]() {
        m_hsvBtn->setChecked(true);
        m_hlsBtn->setChecked(false);
        m_wheel->setModel(ColourWheel::Model::HSV);
        updateReadout();
        rebuildHarmonyStrip();
    });
    connect(m_hlsBtn, &QToolButton::clicked, this, [this]() {
        m_hsvBtn->setChecked(false);
        m_hlsBtn->setChecked(true);
        m_wheel->setModel(ColourWheel::Model::HLS);
        updateReadout();
        rebuildHarmonyStrip();
    });
    connect(m_squareBtn, &QToolButton::clicked, this, [this]() {
        m_squareBtn->setChecked(true);
        m_triBtn->setChecked(false);
        m_wheel->setInnerShape(ColourWheel::InnerShape::Square);
    });
    connect(m_triBtn, &QToolButton::clicked, this, [this]() {
        m_squareBtn->setChecked(false);
        m_triBtn->setChecked(true);
        m_wheel->setInnerShape(ColourWheel::InnerShape::Triangle);
    });

    connect(m_wheel, &ColourWheel::colorChanged, this, [this](const QColor &c) {
        if (m_updating)
            return;
        updateReadout();
        rebuildHarmonyStrip();
        applyColor(c, false);
    });
    connect(m_wheel, &ColourWheel::released, this, [this]() {
        ++m_editSerial;
    });

    connect(addSwatchBtn, &QPushButton::clicked, this, [this]() {
        if (!m_ctx.doc || m_ctx.doc->scene().palettes.isEmpty())
            return;
        const Uid palUid = m_ctx.doc->scene().palettes.palettes.first().uid;
        const ColorId id = colourops::addSwatch(m_ctx.doc, palUid, {}, m_wheel->color());
        if (id)
            m_ctx.doc->setCurrentColor(id);
    });

    connect(m_harmonyCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        m_wheel->setHarmony(static_cast<ColourWheel::Harmony>(idx));
        rebuildHarmonyStrip();
    });
    connect(m_addHarmonyBtn, &QPushButton::clicked, this, [this]() { addHarmonySwatches(); });

    connect(m_gamutCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        const auto mask = static_cast<ColourWheel::GamutMask>(idx);
        m_wheel->setGamutMask(mask);
        const bool active = (mask != ColourWheel::GamutMask::None);
        m_gamutRot->setEnabled(active);
        m_gamutConstrain->setEnabled(active);
    });
    connect(m_gamutRot, &SliderSpin::valueChanged, this,
        [this](double deg) { m_wheel->setGamutRotation(deg); });
    connect(m_gamutConstrain, &QCheckBox::toggled, this,
        [this](bool on) { m_wheel->setConstrainToGamut(on); });

    if (m_ctx.doc) {
        connect(m_ctx.doc, &Document::currentColorChanged, this,
            [this](ColorId) { syncFromDocument(); });
        connect(m_ctx.doc, &Document::paletteChanged, this, &ColourWheelPanel::syncFromDocument);
        connect(m_ctx.doc, &Document::documentReset, this, &ColourWheelPanel::syncFromDocument);
    }

    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this,
        &ColourWheelPanel::applyThemeStyling);

    applyThemeStyling();
    syncFromDocument();
    rebuildHarmonyStrip();
}

void ColourWheelPanel::applyThemeStyling()
{
    const ThemeColors &c = Theme::colors();
    m_note->setStyleSheet(QStringLiteral("color:%1;font-size:11px;").arg(c.textDim.name()));
    updateReadout();
    rebuildHarmonyStrip();
}

void ColourWheelPanel::syncFromDocument()
{
    if (m_updating || !m_ctx.doc)
        return;
    m_updating = true;
    const PaletteList &pl = m_ctx.doc->scene().palettes;
    const Swatch *sw = pl.resolve(m_ctx.doc->currentColor());
    if (sw) {
        m_wheel->setColor(sw->representativeColor());
        if (sw->isProtected) {
            m_note->setText(tr("Active swatch is protected. Use + Swatch to save a new colour."));
            m_note->setVisible(true);
        } else if (sw->type != Swatch::Type::Solid) {
            m_note->setText(tr("Active swatch is a gradient. Use + Swatch or edit stops in Colour."));
            m_note->setVisible(true);
        } else {
            m_note->setVisible(false);
        }
    } else {
        m_note->setText(tr("No active swatch selected."));
        m_note->setVisible(true);
    }
    updateReadout();
    rebuildHarmonyStrip();
    m_updating = false;
}

void ColourWheelPanel::applyColor(const QColor &color, bool finished)
{
    if (!m_ctx.doc || !color.isValid())
        return;
    PaletteList &pl = m_ctx.doc->scene().palettes;
    const ColorId id = m_ctx.doc->currentColor();
    Palette *pal = pl.paletteOf(id);
    const Swatch *sw = pal ? pal->find(id) : nullptr;
    if (!pal || !sw || sw->isProtected || sw->type != Swatch::Type::Solid)
        return;

    Swatch edited = *sw;
    edited.color = color;
    const QString key = finished
        ? QString()
        : QStringLiteral("wheel.%1.%2").arg(id).arg(m_editSerial);
    m_updating = true;
    colourops::setSwatchLook(m_ctx.doc, pal->uid, edited, key);
    m_updating = false;
}

int ColourWheelPanel::addHarmonySwatches()
{
    if (!m_ctx.doc || m_ctx.doc->scene().palettes.isEmpty())
        return 0;
    const QVector<QColor> colors = m_wheel->currentHarmonyColors();
    if (colors.isEmpty())
        return 0;
    const Uid palUid = m_ctx.doc->scene().palettes.palettes.first().uid;
    const QString baseName = ColourWheel::harmonyName(m_wheel->harmony());
    m_ctx.doc->beginMacro(tr("Add Harmony Swatches"));
    int added = 0;
    for (int i = 0; i < colors.size(); ++i) {
        const QString name = QStringLiteral("%1 %2").arg(baseName).arg(i + 1);
        if (colourops::addSwatch(m_ctx.doc, palUid, name, colors[i]))
            ++added;
    }
    m_ctx.doc->endMacro();
    return added;
}

void ColourWheelPanel::updateReadout()
{
    const QColor c = m_wheel->color();
    m_swatchChip->setPixmap(colorChipPixmap(c, 22));
    const int h = int(std::lround(m_wheel->hue())) % 360;
    const int s = int(std::lround(m_wheel->saturation() * 100.0));
    const int vl = int(std::lround(m_wheel->valueOrLightness() * 100.0));
    const QString modelTag = m_wheel->model() == ColourWheel::Model::HLS
        ? tr("H %1\u00b0 L %2% S %3%").arg(h).arg(vl).arg(s)
        : tr("H %1\u00b0 S %2% V %3%").arg(h).arg(s).arg(vl);
    m_readout->setText(QStringLiteral("%1  %2").arg(c.name().toUpper(), modelTag));
}

void ColourWheelPanel::rebuildHarmonyStrip()
{
    while (QLayoutItem *it = m_harmonyLayout->takeAt(0)) {
        delete it->widget();
        delete it;
    }
    const QVector<QColor> colors = m_wheel->currentHarmonyColors();
    m_addHarmonyBtn->setEnabled(colors.size() > 1);
    for (const QColor &hc : colors) {
        auto *btn = new QToolButton(m_harmonyStrip);
        btn->setAutoRaise(true);
        btn->setFixedSize(24, 24);
        btn->setIconSize(QSize(18, 18));
        btn->setIcon(QIcon(colorChipPixmap(hc, 18)));
        btn->setToolTip(tr("Pick %1").arg(hc.name().toUpper()));
        connect(btn, &QToolButton::clicked, this, [this, hc]() {
            m_wheel->setColor(hc);
            updateReadout();
            rebuildHarmonyStrip();
            ++m_editSerial;
            applyColor(hc, true);
        });
        m_harmonyLayout->addWidget(btn);
    }
    m_harmonyLayout->addStretch(1);
}

WP_REGISTER_PANEL({ "colourwheel", QT_TRANSLATE_NOOP("wp::Panels", "Colour Wheel"),
    Qt::RightDockWidgetArea, false, 32, "right-bottom",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new ColourWheelPanel(ctx, parent);
    } })

} // namespace wp
