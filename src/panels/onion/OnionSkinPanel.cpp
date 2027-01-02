#include "panels/onion/OnionSkinPanel.h"

#include "app/Theme.h"
#include "panels/properties/PropertyWidgets.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/Kit.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdlib>

namespace wp {

// ---- OnionOffsetBars ---------------------------------------------------------

OnionOffsetBars::OnionOffsetBars(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("onionBars"));
    setMinimumHeight(kit::px(64));
    setCursor(Qt::PointingHandCursor);
    setToolTip(tr("Drag across the bars to set the opacity of each onion skin. "
                  "Right-click to reset."));
}

QSize OnionOffsetBars::sizeHint() const
{
    return { kit::px(220), kit::px(72) };
}

void OnionOffsetBars::setSettings(const OnionSkinSettings &s)
{
    m_settings = s;
    update();
}

double OnionOffsetBars::effectiveOpacity(const OnionSkinSettings &s, int offset)
{
    if (offset == 0)
        return 1.0;
    const bool before = offset < 0;
    const int distance = before ? -offset : offset;
    const QVector<double> &v = before ? s.previousOpacities : s.nextOpacities;
    if (distance - 1 < v.size())
        return std::clamp(v[distance - 1], 0.0, 1.0);
    const int count = before ? s.previous : s.next;
    const double fade = count > 0 ? 1.0 - s.falloff * double(distance - 1) / double(count) : 1.0;
    return std::clamp(s.opacity * fade, 0.05, 1.0);
}

void OnionOffsetBars::setOffsetOpacity(OnionSkinSettings &s, int offset, double opacity)
{
    if (offset == 0)
        return;
    const bool before = offset < 0;
    const int distance = before ? -offset : offset;
    const int count = before ? s.previous : s.next;
    QVector<double> &v = before ? s.previousOpacities : s.nextOpacities;
    // Freeze the automatic fade of the nearer/all offsets so they keep their look.
    const int wanted = std::max(count, distance);
    while (v.size() < wanted)
        v.push_back(effectiveOpacity(s, before ? -(int(v.size()) + 1) : int(v.size()) + 1));
    v[distance - 1] = std::clamp(opacity, 0.0, 1.0);
}

double OnionOffsetBars::opacityAt(int offset) const
{
    return effectiveOpacity(m_settings, offset);
}

QRectF OnionOffsetBars::slotRect(int slot) const
{
    const double w = double(width()) / std::max(1, slotCount());
    return QRectF(slot * w, 0, w, height());
}

void OnionOffsetBars::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const ThemeColors &c = Theme::colors();
    const int n = slotCount();
    const double top = 4, bottom = height() - kit::px(14);
    for (int i = 0; i < n; ++i) {
        const int off = offsetOfSlot(i);
        const QRectF r = slotRect(i).adjusted(2, 0, -2, 0);
        const QRectF track(r.left(), top, r.width(), bottom - top);
        p.setPen(Qt::NoPen);
        p.setBrush(c.base);
        p.drawRoundedRect(track, 3, 3);
        const double v = opacityAt(off);
        QColor fill = off == 0 ? c.accent : (off < 0 ? m_settings.previousColor : m_settings.nextColor);
        if (m_settings.mode == OnionSkinSettings::Mode::KeyColours && off != 0)
            fill = c.textDim;
        fill.setAlphaF(off == 0 ? 1.0 : 0.35 + 0.65 * v);
        const double h = track.height() * v;
        p.setBrush(fill);
        p.drawRoundedRect(QRectF(track.left(), track.bottom() - h, track.width(), h), 3, 3);
        p.setPen(off == 0 ? c.text : c.textDim);
        QFont f = font();
        f.setPixelSize(kit::px(10));
        p.setFont(f);
        p.drawText(QRectF(r.left(), bottom + 1, r.width(), kit::px(13)), Qt::AlignCenter,
            off == 0 ? QStringLiteral("0") : (off > 0 ? QStringLiteral("+%1").arg(off) : QString::number(off)));
    }
}

void OnionOffsetBars::setFromPos(const QPointF &pos)
{
    const int n = slotCount();
    const double w = double(width()) / std::max(1, n);
    const int slot = std::clamp(int(pos.x() / w), 0, n - 1);
    const int off = offsetOfSlot(slot);
    if (off == 0)
        return;
    const double top = 4, bottom = height() - kit::px(14);
    const double v = std::clamp((bottom - pos.y()) / (bottom - top), 0.0, 1.0);
    setOffsetOpacity(m_settings, off, v);
    update();
    emit offsetOpacityChanged(off, v);
}

void OnionOffsetBars::mousePressEvent(QMouseEvent *e)
{
    if (e->button() == Qt::RightButton) {
        emit resetRequested();
        return;
    }
    if (e->button() == Qt::LeftButton)
        setFromPos(e->position());
}

void OnionOffsetBars::mouseMoveEvent(QMouseEvent *e)
{
    if (e->buttons() & Qt::LeftButton)
        setFromPos(e->position());
}

// ---- OnionSkinPanel ------------------------------------------------------------

OnionSkinPanel::OnionSkinPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_doc(ctx.doc)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    root->addWidget(scroll);
    auto *form = new OptionsForm;
    scroll->setWidget(form);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    const OnionSkinSettings o = m_doc ? m_doc->onionSkin() : OnionSkinSettings();
    const ViewOptions v = m_doc ? m_doc->viewOptions() : ViewOptions();

    // Every control writes one field, unless it is being refreshed.
    auto onion = [this](const std::function<void(OnionSkinSettings &)> &fn) {
        if (!m_updating)
            applyOnion(fn);
    };
    auto named = [](auto *widget, const char *name) {
        widget->setObjectName(QLatin1String(name));
        return widget;
    };

    m_enabled = named(form->addCheck(tr("Onion skin"), o.enabled, [onion](bool on) {
        onion([on](OnionSkinSettings &s) { s.enabled = on; });
    }), "onionEnabled");
    m_prev = named(form->addSlider(tr("Before"), 0, 10, o.previous, 0, [onion](double d) {
        onion([d](OnionSkinSettings &s) { s.previous = int(d); });
    }), "onionPrevious");
    m_next = named(form->addSlider(tr("After"), 0, 10, o.next, 0, [onion](double d) {
        onion([d](OnionSkinSettings &s) { s.next = int(d); });
    }), "onionNext");
    m_count = named(form->addCombo(tr("Count"), { tr("Drawings"), tr("Frames") },
        o.byDrawings ? 0 : 1, [onion](int i) {
            onion([i](OnionSkinSettings &s) { s.byDrawings = i == 0; });
        }), "onionCount");
    m_opacity = named(form->addSlider(tr("Opacity"), 0, 100, o.opacity * 100.0, 0,
        [onion](double d) {
            onion([d](OnionSkinSettings &s) { s.opacity = d / 100.0; });
        },
        QStringLiteral(" %")), "onionOpacity");
    m_falloff = named(form->addSlider(tr("Fade with distance"), 0, 100, o.falloff * 100.0, 0,
        [onion](double d) {
            onion([d](OnionSkinSettings &s) { s.falloff = d / 100.0; });
        },
        QStringLiteral(" %")), "onionFalloff");
    m_mode = named(form->addCombo(tr("Look"),
        { tr("Wash"), tr("Outline"), tr("Original"), tr("Many colours") }, int(o.mode),
        [onion](int i) {
            onion([i](OnionSkinSettings &s) { s.mode = OnionSkinSettings::Mode(i); });
        }), "onionMode");
    m_prevColor = named(form->addColor(tr("Before colour"), o.previousColor,
        [onion](const QColor &c) {
            onion([c](OnionSkinSettings &s) { s.previousColor = c; });
        }), "onionPrevColor");
    m_prevColor->setToolTip(tr("Colour of the drawings before"));
    m_nextColor = named(form->addColor(tr("After colour"), o.nextColor, [onion](const QColor &c) {
        onion([c](OnionSkinSettings &s) { s.nextColor = c; });
    }), "onionNextColor");
    m_nextColor->setToolTip(tr("Colour of the drawings after"));
    m_order = named(form->addCombo(tr("Order"), { tr("On top"), tr("Behind") }, o.behind ? 1 : 0,
        [onion](int i) {
            onion([i](OnionSkinSettings &s) { s.behind = i == 1; });
        }), "onionOrder");
    m_filter = named(form->addCombo(tr("Show"),
        { tr("All drawings"), tr("Keys"), tr("Keys + Breakdowns"), tr("In-betweens"),
            tr("Retakes"), tr("Breakdowns") }, int(o.markFilter),
        [onion](int i) {
            onion([i](OnionSkinSettings &s) { s.markFilter = OnionSkinSettings::MarkFilter(i); });
        }), "onionFilter");
    m_allLayers = named(form->addCheck(tr("All layers"), o.allLayers, [onion](bool on) {
        onion([on](OnionSkinSettings &s) { s.allLayers = on; });
    }, tr("Show the skins of every visible drawing layer, not only the current one")),
        "onionAllLayers");
    m_cycle = named(form->addCheck(tr("Loop over the ends"), o.cycle, [onion](bool on) {
        onion([on](OnionSkinSettings &s) { s.cycle = on; });
    }, tr("The first and last frames are neighbours, as in a repeating action")), "onionCycle");
    m_registered = named(form->addCheck(tr("Ignore camera and peg moves"), o.registered,
        [onion](bool on) {
            onion([on](OnionSkinSettings &s) { s.registered = on; });
        }, tr("Show the neighbouring drawings where the current one is")), "onionRegistered");

    form->addSection(tr("Each drawing"), true);
    m_bars = new OnionOffsetBars;
    connect(m_bars, &OnionOffsetBars::offsetOpacityChanged, this, [onion](int off, double value) {
        onion([off, value](OnionSkinSettings &s) {
            OnionOffsetBars::setOffsetOpacity(s, off, value);
        });
    });
    connect(m_bars, &OnionOffsetBars::resetRequested, this, [onion]() {
        onion([](OnionSkinSettings &s) {
            s.previousOpacities.clear();
            s.nextOpacities.clear();
        });
    });
    form->addFullWidthWidget(m_bars);

    // Shift: move one skin aside to compare shapes, then put it back.
    m_ghost = named(form->addCombo(tr("Move"), { QString() }, 0, [this](int) { refresh(); }),
        "onionGhost");
    auto shiftBy = [this, onion](bool horizontal, double value) {
        const int off = m_ghost->currentData().toInt();
        if (off == 0)
            return;
        onion([off, horizontal, value](OnionSkinSettings &s) {
            QPointF by = s.shift(off < 0, std::abs(off));
            (horizontal ? by.rx() : by.ry()) = value;
            s.setShift(off < 0, std::abs(off), by);
        });
    };
    m_shiftX = named(form->addSlider(tr("Sideways"), -1000, 1000, 0, 0,
        [shiftBy](double d) { shiftBy(true, d); }, QStringLiteral(" px")), "onionShiftX");
    m_shiftY = named(form->addSlider(tr("Down"), -1000, 1000, 0, 0,
        [shiftBy](double d) { shiftBy(false, d); }, QStringLiteral(" px")), "onionShiftY");
    auto *reset = new QPushButton(tr("Put all back"));
    reset->setObjectName(QStringLiteral("onionShiftReset"));
    reset->setToolTip(tr("Every moved skin returns to its place"));
    connect(reset, &QPushButton::clicked, this, [onion]() {
        onion([](OnionSkinSettings &s) {
            s.previousShifts.clear();
            s.nextShifts.clear();
        });
    });
    m_shiftReset = reset;
    form->addFullWidthWidget(reset);

    form->addSection(tr("Light table"));
    m_lightTable = named(form->addCheck(tr("Fade other layers"), v.lightTable, [this](bool on) {
        if (!m_updating)
            applyView([on](ViewOptions &s) { s.lightTable = on; });
    }, tr("Fade all layers except the current one")), "lightTable");
    m_lightOpacity = named(form->addSlider(tr("Their opacity"), 0, 100,
        v.lightTableOpacity * 100.0, 0,
        [this](double d) {
            if (!m_updating)
                applyView([d](ViewOptions &s) { s.lightTableOpacity = d / 100.0; });
        },
        QStringLiteral(" %")), "lightTableOpacity");
    form->addStretch();

    if (m_doc) {
        connect(m_doc, &Document::onionSkinChanged, this, [this]() { refresh(); });
        connect(m_doc, &Document::viewOptionsChanged, this, [this]() { refresh(); });
        connect(m_doc, &Document::documentReset, this, [this]() { refresh(); });
    }
    refresh();
}

void OnionSkinPanel::applyOnion(const std::function<void(OnionSkinSettings &)> &fn)
{
    if (!m_doc)
        return;
    OnionSkinSettings s = m_doc->onionSkin();
    fn(s);
    m_doc->setOnionSkin(s);
}

void OnionSkinPanel::applyView(const std::function<void(ViewOptions &)> &fn)
{
    if (!m_doc)
        return;
    ViewOptions s = m_doc->viewOptions();
    fn(s);
    m_doc->setViewOptions(s);
}

void OnionSkinPanel::refresh()
{
    if (!m_doc)
        return;
    const OnionSkinSettings &o = m_doc->onionSkin();
    const ViewOptions &v = m_doc->viewOptions();
    m_updating = true;
    {
        QSignalBlocker b1(m_enabled), b2(m_count), b3(m_mode), b4(m_filter), b5(m_allLayers),
            b6(m_lightTable), b7(m_order), b8(m_ghost), b9(m_cycle), b10(m_registered);
        m_enabled->setChecked(o.enabled);
        m_count->setCurrentIndex(o.byDrawings ? 0 : 1);
        m_mode->setCurrentIndex(int(o.mode));
        m_order->setCurrentIndex(o.behind ? 1 : 0);
        m_filter->setCurrentIndex(int(o.markFilter));
        m_allLayers->setChecked(o.allLayers);
        m_cycle->setChecked(o.cycle);
        m_registered->setChecked(o.registered);
        m_lightTable->setChecked(v.lightTable);

        // One entry per skin: -2, -1, +1, +2.
        const int chosen = m_ghost->currentData().toInt();
        QVector<int> offsets;
        for (int i = o.previous; i >= 1; --i)
            offsets << -i;
        for (int i = 1; i <= o.next; ++i)
            offsets << i;
        if (m_ghost->count() != offsets.size() || m_ghost->itemData(0).toInt() != -o.previous) {
            m_ghost->clear();
            for (int off : offsets)
                m_ghost->addItem((off > 0 ? QStringLiteral("+%1") : QStringLiteral("%1")).arg(off), off);
            int at = m_ghost->findData(chosen);
            if (at < 0)
                at = m_ghost->findData(o.previous > 0 ? -1 : 1);
            m_ghost->setCurrentIndex(std::max(0, at));
        }
    }
    m_prev->setValue(o.previous);
    m_next->setValue(o.next);
    m_opacity->setValue(o.opacity * 100.0);
    m_falloff->setValue(o.falloff * 100.0);
    m_lightOpacity->setValue(v.lightTableOpacity * 100.0);
    const int off = m_ghost->currentData().toInt();
    const QPointF by = o.shift(off < 0, std::abs(off));
    m_shiftX->setValue(by.x());
    m_shiftY->setValue(by.y());
    m_ghost->setEnabled(off != 0);
    m_shiftX->setEnabled(off != 0);
    m_shiftY->setEnabled(off != 0);
    const auto moved = [](const QVector<QPointF> &all) {
        return std::any_of(all.begin(), all.end(), [](const QPointF &p) { return !p.isNull(); });
    };
    m_shiftReset->setEnabled(moved(o.previousShifts) || moved(o.nextShifts));
    setColorButton(m_prevColor, o.previousColor);
    setColorButton(m_nextColor, o.nextColor);
    m_bars->setSettings(o);
    const bool ownColours = o.mode == OnionSkinSettings::Mode::Wash
        || o.mode == OnionSkinSettings::Mode::Outline;
    m_prevColor->setEnabled(ownColours);
    m_nextColor->setEnabled(ownColours);
    m_updating = false;
}

WP_REGISTER_PANEL({ "onionskin", QT_TRANSLATE_NOOP("wp::Panels", "Onion Skin"),
    Qt::RightDockWidgetArea, false, 60, "right-bottom",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new OnionSkinPanel(ctx, parent);
    } })

} // namespace wp
