#include "panels/colour/ColourWheelPanel.h"

#include "app/Preferences.h"
#include "app/Theme.h"
#include "app/shell/RailWidgets.h"
#include "core/Document.h"
#include "panels/colour/ColourOps.h"
#include "panels/colour/ColourSliders.h"
#include "panels/colour/ShadesGrid.h"
#include "tools/ToolManager.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/Kit.h"

#include <QAction>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {

    QString text(const QColor &c)
    {
        return c.name(c.alpha() < 255 ? QColor::HexArgb : QColor::HexRgb).toUpper();
    }

    QVariant option(const char *name, const QVariant &def)
    {
        return Preferences::instance()->value(QStringLiteral("colour/panel/") + QLatin1String(name), def);
    }
    void setOption(const char *name, const QVariant &value)
    {
        Preferences::instance()->setValue(QStringLiteral("colour/panel/") + QLatin1String(name), value);
    }

    // The wheel, as large as fits, with the buttons in the corners it leaves free.
    class WheelStage : public QWidget {
    public:
        using QWidget::QWidget;
        QWidget *wheel = nullptr;
        QWidget *corners[4] {}; // Clockwise from the top left

    protected:
        void resizeEvent(QResizeEvent *) override
        {
            const int side = std::min(width(), height());
            wheel->setGeometry((width() - side) / 2, 0, side, side);
            for (int i = 0; i < 4; ++i) {
                if (!corners[i])
                    continue;
                corners[i]->resize(corners[i]->sizeHint());
                const bool right = i == 1 || i == 2, below = i >= 2;
                corners[i]->move(right ? width() - corners[i]->width() : 0,
                    below ? side - corners[i]->height() : 0);
                corners[i]->raise();
            }
        }
    };

} // namespace

// The colours used last, next to the number. A click takes one.
class RecentRow : public QWidget {
    Q_OBJECT

public:
    explicit RecentRow(QWidget *parent)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("recentColours"));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setCursor(Qt::PointingHandCursor);
        setMouseTracking(true);
        connect(Preferences::instance(), &Preferences::changed, this, [this](const QString &key) {
            if (key == QLatin1String("colour/history"))
                load();
        });
        load();
    }
    QSize sizeHint() const override { return QSize(kit::px(120), kit::px(24)); }
    QSize minimumSizeHint() const override { return QSize(kit::px(40), kit::px(24)); }
    const QVector<QColor> &colours() const { return m_colours; }

signals:
    void picked(const QColor &colour);

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(Theme::colors().border, 1));
        for (int i = 0; i < shown(); ++i) {
            p.setBrush(m_colours[i]);
            const double grow = i == m_hover ? 1 : 0;
            p.drawEllipse(cell(i).center(), size() / 2 - 1 + grow, size() / 2 - 1 + grow);
        }
    }
    void mouseMoveEvent(QMouseEvent *event) override { setHover(at(event->position())); }
    void leaveEvent(QEvent *) override { setHover(-1); }
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (const int i = at(event->position()); i >= 0 && event->button() == Qt::LeftButton)
            emit picked(QColor(m_colours[i]));
    }
    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::ToolTip) {
            auto *help = static_cast<QHelpEvent *>(event);
            const int i = at(help->pos());
            QToolTip::showText(help->globalPos(), i < 0 ? tr("Colours used last") : text(m_colours[i]), this);
            return true;
        }
        return QWidget::event(event);
    }

private:
    double size() const { return kit::px(18); }
    int shown() const { return std::min(int(m_colours.size()), int(width() / (size() + kit::px(3)))); }
    QRectF cell(int i) const
    {
        // Against the right edge, like the buttons above.
        const double pitch = size() + kit::px(3);
        return QRectF(width() - pitch * (shown() - i), (height() - size()) / 2, size(), size());
    }
    int at(const QPointF &pos) const
    {
        for (int i = 0; i < shown(); ++i)
            if (cell(i).contains(pos))
                return i;
        return -1;
    }
    void setHover(int i)
    {
        if (i == m_hover)
            return;
        m_hover = i;
        update();
    }
    void load()
    {
        m_colours.clear();
        for (const QString &s :
            Preferences::instance()->value(QStringLiteral("colour/history")).toStringList())
            if (const QColor c = QColor::fromString(s); c.isValid() && m_colours.size() < 16)
                m_colours << c;
        update();
    }

    QVector<QColor> m_colours;
    int m_hover = -1;
};

ColourWheelPanel::ColourWheelPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(8, 4, 8, 6);
    v->setSpacing(kit::px(4));

    auto *stage = new WheelStage(this);
    m_stage = stage;
    m_wheel = new ColourWheel(stage);
    stage->wheel = m_wheel;
    stage->setMinimumSize(kit::px(150), kit::px(150));
    stage->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    auto corner = [&](int place, const char *iconName, const QString &tip) {
        auto *b = new kit::IconButton(QString::fromLatin1(iconName), tip, stage);
        b->setExtent(26);
        stage->corners[place] = b;
        return b;
    };
    m_optionsBtn = corner(0, "actions/settings", tr("Wheel, harmonies and masks"));
    m_optionsBtn->setObjectName(QStringLiteral("colourOptions"));
    m_slidersBtn = corner(1, "shell/options", tr("Sliders"));
    m_slidersBtn->setObjectName(QStringLiteral("colourSliders"));
    m_slidersBtn->setCheckable(true);
    auto *dropper = corner(2, "tools/dropper", tr("Pick a colour from the canvas"));
    dropper->setObjectName(QStringLiteral("colourDropper"));
    if (m_ctx.doc)
        stage->corners[3] = new ColourChips(m_ctx.doc, stage);
    v->addWidget(stage, 1);

    // --- The number, a new swatch and what was used last ---
    auto *row = new QHBoxLayout;
    row->setSpacing(kit::px(4));
    m_hex = new QLineEdit(this);
    m_hex->setObjectName(QStringLiteral("colourHex"));
    m_hex->setFixedWidth(kit::px(78));
    m_hex->setMaxLength(9);
    m_hex->setToolTip(tr("The colour as #RRGGBB. A name such as \"orange\" works too."));
    row->addWidget(m_hex);
    auto *add = new kit::IconButton(QStringLiteral("actions/swatch-add"),
        tr("Keep this colour in the palette"), this);
    add->setObjectName(QStringLiteral("colourKeep"));
    add->setExtent(24);
    row->addWidget(add);
    m_recent = new RecentRow(this);
    row->addWidget(m_recent, 1);
    v->addLayout(row);

    m_harmonyStrip = new QWidget(this);
    m_harmonyLayout = new QHBoxLayout(m_harmonyStrip);
    m_harmonyLayout->setContentsMargins(0, 0, 0, 0);
    m_harmonyLayout->setSpacing(kit::px(3));
    v->addWidget(m_harmonyStrip);

    m_sliders = new ColourSliders(this);
    v->addWidget(m_sliders);

    m_shades = new ShadesGrid(this);
    m_shades->setObjectName(QStringLiteral("colourShades"));
    v->addWidget(m_shades);

    m_note = new QLabel(this);
    m_note->setProperty("dim", true);
    m_note->setWordWrap(true);
    m_note->hide();
    v->addWidget(m_note);
    v->addStretch(0);

    connect(m_optionsBtn, &QToolButton::clicked, this, [this]() {
        if (m_card && m_card->isVisible())
            m_card->dismiss();
        else
            openOptions();
    });
    connect(m_slidersBtn, &QToolButton::toggled, this, [this](bool on) {
        setOption("sliders", on);
        setSlidersVisible(on);
    });
    connect(dropper, &QToolButton::clicked, this, [this]() {
        if (m_ctx.tools)
            m_ctx.tools->setCurrentTool(QStringLiteral("dropper"));
    });
    connect(add, &QToolButton::clicked, this, [this]() {
        if (!m_ctx.doc || m_ctx.doc->scene().palettes.isEmpty())
            return;
        const ColorId id = colourops::addSwatch(m_ctx.doc,
            m_ctx.doc->scene().palettes.palettes.first().uid, {}, m_wheel->color());
        if (id)
            m_ctx.doc->setCurrentColor(id);
    });
    connect(m_hex, &QLineEdit::editingFinished, this, [this]() {
        QString t = m_hex->text().trimmed();
        static const QString digits = QStringLiteral("0123456789abcdefABCDEF");
        if ((t.size() == 6 || t.size() == 3 || t.size() == 8)
            && std::all_of(t.begin(), t.end(), [](QChar ch) { return digits.contains(ch); }))
            t.prepend(QLatin1Char('#'));
        const QColor c = QColor::fromString(t);
        if (c.isValid() && c.rgba() != m_wheel->color().rgba())
            pick(c, true);
        m_hex->setText(text(m_wheel->color()));
    });

    connect(m_wheel, &ColourWheel::colorChanged, this, [this](const QColor &c) {
        if (!m_updating)
            pick(c, false);
    });
    connect(m_wheel, &ColourWheel::released, this, [this]() { ++m_editSerial; });
    connect(m_sliders, &ColourSliders::colourChanged, this, [this](const QColor &c) { pick(c, false); });
    connect(m_sliders, &ColourSliders::released, this, [this]() { ++m_editSerial; });
    connect(m_sliders, &ColourSliders::modelChanged, this, [](int m) { setOption("sliderModel", m); });
    connect(m_shades, &ShadesGrid::picked, this, [this](const QColor &c) {
        pick(c, true);
        ++m_editSerial;
    });
    connect(m_recent, &RecentRow::picked, this, [this](const QColor &c) { pick(c, true); });

    if (m_ctx.doc) {
        connect(m_ctx.doc, &Document::currentColorChanged, this, [this](ColorId) { syncFromDocument(); });
        connect(m_ctx.doc, &Document::paletteChanged, this, &ColourWheelPanel::syncFromDocument);
        connect(m_ctx.doc, &Document::documentReset, this, &ColourWheelPanel::syncFromDocument);
    }

    // Dragging over the wheel must not fill the row with every colour on the way.
    m_settled.setSingleShot(true);
    m_settled.setInterval(700);
    connect(&m_settled, &QTimer::timeout, this, [this]() { colourops::rememberColour(m_wheel->color()); });

    loadOptions();
    syncFromDocument();
    rebuildHarmonyStrip();
}

ColourWheelPanel::~ColourWheelPanel()
{
    delete m_card; // It belongs to the window but calls back into this panel
}

void ColourWheelPanel::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    // Never higher than wide: the rest would be empty.
    const QMargins m = layout()->contentsMargins();
    m_stage->setMaximumHeight(std::max(m_stage->minimumHeight(), width() - m.left() - m.right()));
}

void ColourWheelPanel::loadOptions()
{
    m_editsPalette = option("editPalette", false).toBool();
    m_wheel->setModel(ColourWheel::Model(std::clamp(option("model", 0).toInt(), 0, 1)));
    m_wheel->setInnerShape(ColourWheel::InnerShape(std::clamp(option("shape", 0).toInt(), 0, 1)));
    m_wheel->setHarmony(ColourWheel::Harmony(
        std::clamp(option("harmony", 0).toInt(), 0, int(ColourWheel::Harmony::Monochromatic))));
    m_wheel->setGamutMask(ColourWheel::GamutMask(
        std::clamp(option("gamut", 0).toInt(), 0, int(ColourWheel::GamutMask::Triad))));
    m_wheel->setGamutRotation(option("gamutAngle", 0).toDouble());
    m_wheel->setConstrainToGamut(option("gamutKeep", false).toBool());
    m_sliders->setModel(ColourSliders::Model(std::clamp(option("sliderModel", 1).toInt(), 0, 7)));
    const bool sliders = option("sliders", false).toBool();
    m_slidersBtn->setChecked(sliders);
    setSlidersVisible(sliders);
    m_shades->setVisible(option("shades", false).toBool());
}

void ColourWheelPanel::setSlidersVisible(bool on)
{
    m_sliders->setVisible(on);
}

void ColourWheelPanel::openOptions()
{
    if (m_card && m_card->parentWidget() != window())
        delete m_card; // The panel moved to another window
    if (!m_card)
        m_card = new kit::Card(this);
    auto *f = new OptionsForm;
    f->setFixedWidth(kit::px(250));
    f->addButtonRow(tr("Wheel"), { tr("Value"), tr("Lightness") }, int(m_wheel->model()), [this](int i) {
        setOption("model", i);
        const QColor c = m_wheel->color();
        m_wheel->setModel(ColourWheel::Model(i));
        m_wheel->setColor(c);
        rebuildHarmonyStrip();
    });
    f->addButtonRow(tr("Shape"), { tr("Square"), tr("Triangle") }, int(m_wheel->innerShape()),
        [this](int i) {
            setOption("shape", i);
            m_wheel->setInnerShape(ColourWheel::InnerShape(i));
        });
    QStringList names;
    for (int i = 0; i <= int(ColourWheel::Harmony::Monochromatic); ++i)
        names << ColourWheel::harmonyName(ColourWheel::Harmony(i));
    f->addCombo(tr("Harmony"), names, int(m_wheel->harmony()), [this](int i) {
        setOption("harmony", i);
        m_wheel->setHarmony(ColourWheel::Harmony(i));
        rebuildHarmonyStrip();
    });
    names.clear();
    for (int i = 0; i <= int(ColourWheel::GamutMask::Triad); ++i)
        names << ColourWheel::gamutMaskName(ColourWheel::GamutMask(i));
    f->addCombo(tr("Mask"), names, int(m_wheel->gamutMask()), [this](int i) {
        setOption("gamut", i);
        m_wheel->setGamutMask(ColourWheel::GamutMask(i));
    });
    f->addSlider(tr("Mask angle"), 0, 360, m_wheel->gamutRotation(), 0,
        [this](double a) {
            setOption("gamutAngle", a);
            m_wheel->setGamutRotation(a);
        },
        QStringLiteral("\u00b0"));
    f->addCheck(tr("Stay inside the mask"), m_wheel->constrainToGamut(), [this](bool on) {
        setOption("gamutKeep", on);
        m_wheel->setConstrainToGamut(on);
    });
    f->addCheck(tr("Shades under the wheel"), !m_shades->isHidden(), [this](bool on) {
        setOption("shades", on);
        m_shades->setVisible(on);
    });
    f->addCheck(tr("Change the palette colour"), m_editsPalette, [this](bool on) { setEditsPalette(on); },
        tr("Off: the wheel only chooses what you draw with next.\n"
           "On: it changes the chosen palette colour, and all art drawn with it."));
    m_card->setContent(f);
    m_card->openAt(m_optionsBtn, Qt::LeftEdge);
}

void ColourWheelPanel::setEditsPalette(bool on)
{
    if (on == m_editsPalette)
        return;
    m_editsPalette = on;
    setOption("editPalette", on);
    updateNote();
}

void ColourWheelPanel::updateNote()
{
    QString note;
    if (m_editsPalette && m_ctx.doc) {
        const Swatch *sw = m_ctx.doc->scene().palettes.resolve(m_ctx.doc->currentColor());
        if (!sw || isFreeColor(m_ctx.doc->currentColor()))
            note = tr("Choose a palette colour to change it here.");
        else if (sw->isProtected)
            note = tr("\"%1\" is protected and stays as it is.").arg(sw->name);
        else if (sw->type != Swatch::Type::Solid)
            note = tr("\"%1\" is a gradient. Change it in Palettes.").arg(sw->name);
        else
            note = tr("Changes \"%1\" everywhere it is used.").arg(sw->name);
    }
    m_note->setText(note);
    m_note->setVisible(!note.isEmpty());
}

void ColourWheelPanel::showColour(const QColor &color)
{
    m_updating = true;
    if (m_wheel->color().rgba() != color.rgba())
        m_wheel->setColor(color);
    m_sliders->setColour(color);
    m_shades->follow(color);
    if (!m_hex->hasFocus())
        m_hex->setText(text(color));
    m_updating = false;
}

void ColourWheelPanel::syncFromDocument()
{
    if (m_updating || !m_ctx.doc)
        return;
    if (const Swatch *sw = m_ctx.doc->scene().palettes.resolve(m_ctx.doc->currentColor())) {
        showColour(sw->representativeColor());
        rebuildHarmonyStrip();
        m_settled.start();
    }
    updateNote();
}

void ColourWheelPanel::pick(const QColor &color, bool finished)
{
    showColour(color);
    rebuildHarmonyStrip();
    applyColor(color, finished);
    m_settled.start();
}

void ColourWheelPanel::applyColor(const QColor &color, bool finished)
{
    if (!m_ctx.doc || !color.isValid())
        return;
    if (!m_editsPalette) {
        m_updating = true; // What comes back is the same colour in 8 bits
        m_ctx.doc->setCurrentColor(freeColor(color));
        m_updating = false;
        return;
    }
    PaletteList &pl = m_ctx.doc->scene().palettes;
    const ColorId id = m_ctx.doc->currentColor();
    Palette *pal = pl.paletteOf(id);
    const Swatch *sw = pal ? pal->find(id) : nullptr;
    if (!pal || !sw || sw->isProtected || sw->type != Swatch::Type::Solid)
        return;
    Swatch edited = *sw;
    edited.color = color;
    const QString key
        = finished ? QString() : QStringLiteral("wheel.%1.%2").arg(id).arg(m_editSerial);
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

void ColourWheelPanel::rebuildHarmonyStrip()
{
    const QVector<QColor> colors = m_wheel->harmony() == ColourWheel::Harmony::None
        ? QVector<QColor>()
        : m_wheel->currentHarmonyColors();
    m_harmonyStrip->setVisible(!colors.isEmpty());
    // Runs on every step of a drag, so the buttons are kept and only repainted.
    while (m_harmonyLayout->count() > (colors.isEmpty() ? 0 : colors.size() + 1)) {
        QLayoutItem *it = m_harmonyLayout->takeAt(0);
        delete it->widget();
        delete it;
    }
    if (colors.isEmpty())
        return;
    if (m_harmonyLayout->count() == 0) {
        auto *add = new kit::IconButton(QStringLiteral("actions/swatch-add"),
            tr("Keep all of these in the palette"), m_harmonyStrip);
        add->setExtent(24);
        connect(add, &QToolButton::clicked, this, &ColourWheelPanel::addHarmonySwatches);
        m_harmonyLayout->addWidget(add);
    }
    while (m_harmonyLayout->count() < colors.size() + 1) {
        auto *b = new QToolButton(m_harmonyStrip);
        b->setObjectName(QStringLiteral("harmonyColour"));
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        b->setFixedHeight(kit::px(22));
        connect(b, &QToolButton::clicked, this, [this, b]() {
            pick(b->property("colour").value<QColor>(), true);
            ++m_editSerial;
        });
        m_harmonyLayout->insertWidget(m_harmonyLayout->count() - 1, b, 1);
    }
    for (int i = 0; i < colors.size(); ++i) {
        QWidget *b = m_harmonyLayout->itemAt(i)->widget();
        if (b->property("colour").value<QColor>() == colors[i])
            continue;
        b->setProperty("colour", colors[i]);
        b->setToolTip(text(colors[i]));
        b->setStyleSheet(QStringLiteral("background:%1;border:none;border-radius:%2px;")
                             .arg(colors[i].name())
                             .arg(kit::px(6)));
    }
}

WP_REGISTER_PANEL({ "colourwheel", QT_TRANSLATE_NOOP("wp::Panels", "Colour"),
    Qt::RightDockWidgetArea, false, 32, "right-bottom",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new ColourWheelPanel(ctx, parent);
    } })

} // namespace wp

#include "ColourWheelPanel.moc"
