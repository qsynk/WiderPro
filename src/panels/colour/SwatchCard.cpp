#include "panels/colour/SwatchCard.h"

#include "core/Document.h"
#include "panels/colour/ArtColours.h"
#include "panels/colour/ColourOps.h"
#include "panels/colour/ColourSliders.h"
#include "widgets/colour/ColourWheel.h"
#include "widgets/colour/ColourWidgets.h"
#include "widgets/kit/Kit.h"

#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

SwatchCard::SwatchCard(Document *doc, Uid palette, ColorId id, QWidget *parent)
    : QWidget(parent)
    , m_doc(doc)
    , m_palette(palette)
    , m_id(id)
{
    setFixedWidth(kit::px(232));
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(kit::px(2), kit::px(2), kit::px(2), kit::px(2));
    v->setSpacing(kit::px(5));

    m_name = new QLineEdit(this);
    m_name->setObjectName(QStringLiteral("swatchName"));
    m_name->setPlaceholderText(tr("Name"));
    v->addWidget(m_name);

    m_type = new kit::PillRow({ tr("Solid"), tr("Linear"), tr("Radial") }, 0, this);
    v->addWidget(m_type);
    m_gradient = new GradientBar(this);
    m_gradient->setToolTip(tr("Click to add a stop, drag it to move it, Delete removes it."));
    v->addWidget(m_gradient);
    m_angle = new kit::SliderBar(tr("Angle"), 0, 360, 0, 0, this);
    m_angle->setSuffix(QStringLiteral("\u00b0"));
    v->addWidget(m_angle);

    m_wheel = new ColourWheel(this);
    m_wheel->setFixedSize(kit::px(176), kit::px(176));
    v->addWidget(m_wheel, 0, Qt::AlignHCenter);
    m_sliders = new ColourSliders(this);
    v->addWidget(m_sliders);

    m_protect = new kit::Toggle(tr("Protect"), this);
    m_protect->setToolTip(tr("Painting and erasing leave this colour alone."));
    v->addWidget(m_protect);

    m_use = new QLabel(this);
    m_use->setProperty("dim", true);
    m_use->setWordWrap(true);
    v->addWidget(m_use);

    auto *row = new QHBoxLayout;
    row->setSpacing(kit::px(4));
    auto *replace = new kit::IconButton(QStringLiteral("actions/swap"),
        tr("Replace this colour in the drawings"), this);
    replace->setObjectName(QStringLiteral("swatchReplace"));
    auto *del = new kit::IconButton(QStringLiteral("actions/delete"), tr("Delete this colour"), this);
    del->setObjectName(QStringLiteral("swatchDelete"));
    row->addWidget(replace);
    row->addStretch(1);
    row->addWidget(del);
    v->addLayout(row);

    connect(m_name, &QLineEdit::editingFinished, this, [this]() { setName(m_name->text()); });
    connect(m_type, &kit::PillRow::picked, this, [this](int i) { setType(Swatch::Type(i)); });
    connect(m_gradient, &GradientBar::stopsChanged, this, [this](bool finished) {
        const Swatch *s = swatch();
        if (m_loading || !s)
            return;
        Swatch e = *s;
        e.stops = m_gradient->stops();
        if (!e.stops.isEmpty())
            e.color = e.stops.first().second;
        store(e, finished);
    });
    connect(m_gradient, &GradientBar::selectionChanged, this, [this](int) {
        if (!m_loading)
            load();
    });
    connect(m_angle, &kit::SliderBar::valueChanged, this, [this](double a) { setAngle(a); });
    connect(m_angle, &kit::SliderBar::editingFinished, this, [this]() { ++m_serial; });
    connect(m_wheel, &ColourWheel::colorChanged, this, [this](const QColor &c) {
        if (!m_loading)
            setColour(c);
    });
    connect(m_wheel, &ColourWheel::released, this, [this]() { ++m_serial; });
    connect(m_sliders, &ColourSliders::colourChanged, this, [this](const QColor &c) { setColour(c); });
    connect(m_sliders, &ColourSliders::released, this, [this]() { ++m_serial; });
    connect(m_protect, &QAbstractButton::toggled, this, [this](bool on) {
        if (!m_loading)
            setProtectedColour(on);
    });
    connect(replace, &QAbstractButton::clicked, this, [this]() { emit replaceRequested(m_id); });
    connect(del, &QAbstractButton::clicked, this, [this]() { remove(); });
    connect(m_doc, &Document::paletteChanged, this, [this]() { load(); });
    connect(m_doc, &Document::documentReset, this, [this]() { emit gone(); });

    const colourops::Usage use = colourops::colourUsage(m_doc->scene()).value(m_id);
    m_objects = use.objects;
    m_objectDrawings = use.drawings;
    m_useTodo = colourops::drawingsIn(*m_doc, colourops::Scope::Scene, nullptr, true);
    m_useTimer.setInterval(0);
    connect(&m_useTimer, &QTimer::timeout, this, [this]() { countUse(); });
    countUse();
    load();
}

// Painted art has no colour ids: its pixels of this colour are looked for.
void SwatchCard::countUse()
{
    colourops::Replacement r = colourops::replacement(*m_doc, m_id, m_id, 8);
    r.to = m_id + 1;
    r.toColour = QColor::fromRgb(r.fromColour.rgb() ^ 0x00ffffffu);
    QElapsedTimer clock;
    clock.start();
    while (m_useNext < m_useTodo.size() && clock.elapsed() < 8) {
        const auto &[layer, name] = m_useTodo[m_useNext++];
        const Layer *l = m_doc->scene().findLayer(layer);
        if (const Drawing *d = l ? l->findDrawing(name) : nullptr) {
            Drawing copy = *d; // Shares the pixels: a dry run changes nothing
            colourops::Hits hits;
            colourops::replaceInDrawing(copy, r, true, &hits);
            if (hits.pixels)
                ++m_paintedDrawings;
        }
    }
    if (m_useNext < m_useTodo.size())
        m_useTimer.start();
    else
        m_useTimer.stop();
    showUse();
}

void SwatchCard::countUseNow()
{
    while (m_useNext < m_useTodo.size())
        countUse();
}

void SwatchCard::showUse()
{
    QStringList lines;
    if (m_objects)
        lines << tr("Used by %1 lines and fills in %2 drawings.").arg(m_objects).arg(m_objectDrawings);
    if (m_useNext < m_useTodo.size())
        lines << tr("Looking at painted art...");
    else if (m_paintedDrawings == 1)
        lines << tr("Painted in 1 drawing.");
    else if (m_paintedDrawings)
        lines << tr("Painted in %1 drawings.").arg(m_paintedDrawings);
    else if (!m_objects)
        lines << tr("No drawing uses it yet.");
    m_use->setText(lines.join(QLatin1Char('\n')));
}

QString SwatchCard::useText() const
{
    return m_use->text();
}

const Swatch *SwatchCard::swatch() const
{
    const Palette *p = m_doc->scene().palettes.findPalette(m_palette);
    return p ? p->find(m_id) : nullptr;
}

QColor SwatchCard::editedColour(const Swatch &s) const
{
    if (s.type == Swatch::Type::Solid || s.stops.isEmpty())
        return s.color;
    return s.stops[std::clamp(m_gradient->selected(), 0, int(s.stops.size()) - 1)].second;
}

void SwatchCard::load()
{
    const Swatch *s = swatch();
    if (!s) {
        emit gone();
        return;
    }
    const bool was = m_loading;
    m_loading = true;
    const bool gradient = s->type != Swatch::Type::Solid;
    const bool linear = s->type == Swatch::Type::LinearGradient;
    const bool relayout = m_gradient->isHidden() == gradient || m_angle->isHidden() == linear;
    if (!m_name->hasFocus())
        m_name->setText(s->name);
    m_type->setCurrent(int(s->type));
    m_gradient->setVisible(gradient);
    if (gradient && m_gradient->stops() != s->stops)
        m_gradient->setStops(s->stops);
    m_angle->setVisible(linear);
    m_angle->setValue(s->gradientAngle);
    const QColor c = editedColour(*s);
    if (m_wheel->color().rgba() != c.rgba())
        m_wheel->setColor(c);
    m_sliders->setColour(c);
    m_protect->setChecked(s->isProtected);
    m_loading = was;
    if (relayout) {
        adjustSize();
        emit resized();
    }
}

void SwatchCard::store(const Swatch &s, bool finished)
{
    const QString key = QStringLiteral("swatch-card-%1-%2").arg(m_id).arg(m_serial);
    colourops::setSwatchLook(m_doc, m_palette, s, key);
    if (finished)
        ++m_serial;
}

void SwatchCard::setType(Swatch::Type type)
{
    const Swatch *s = swatch();
    if (!s || s->type == type)
        return;
    Swatch e = *s;
    e.type = type;
    if (type != Swatch::Type::Solid && e.stops.size() < 2)
        e.stops = { { 0.0, e.color }, { 1.0, e.color.darker(200) } };
    if (type != Swatch::Type::Solid)
        e.color = e.stops.first().second;
    ++m_serial;
    store(e, true);
}

void SwatchCard::setColour(const QColor &colour)
{
    const Swatch *s = swatch();
    if (!s || !colour.isValid())
        return;
    Swatch e = *s;
    if (e.type == Swatch::Type::Solid || e.stops.isEmpty()) {
        e.color = colour;
    } else {
        e.stops[std::clamp(m_gradient->selected(), 0, int(e.stops.size()) - 1)].second = colour;
        e.color = e.stops.first().second;
    }
    store(e, false);
}

void SwatchCard::setAngle(double degrees)
{
    const Swatch *s = swatch();
    if (!s)
        return;
    Swatch e = *s;
    e.gradientAngle = degrees;
    store(e, false);
}

void SwatchCard::setProtectedColour(bool on)
{
    colourops::setSwatchProtected(m_doc, m_palette, m_id, on);
}

void SwatchCard::setName(const QString &name)
{
    colourops::renameSwatch(m_doc, m_palette, m_id, name);
}

void SwatchCard::remove()
{
    colourops::removeColours(m_doc, m_palette, { m_id });
}

} // namespace wp
