#include "panels/onion/OnionSkinPanel.h"

#include "app/Theme.h"
#include "panels/properties/PropertyWidgets.h"
#include "widgets/OptionsForm.h"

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

namespace wp {

// ---- OnionOffsetBars ---------------------------------------------------------

OnionOffsetBars::OnionOffsetBars(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("onionBars"));
    setMinimumHeight(56);
    setCursor(Qt::PointingHandCursor);
    setToolTip(tr("Drag across the bars to set the opacity of each onion skin. "
                  "Right-click to reset."));
}

QSize OnionOffsetBars::sizeHint() const
{
    return { 220, 64 };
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
    const double fade = count > 0 ? 1.0 - double(distance - 1) / double(count) : 1.0;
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
    const double top = 4, bottom = height() - 14;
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
        f.setPixelSize(10);
        p.setFont(f);
        p.drawText(QRectF(r.left(), bottom + 1, r.width(), 12), Qt::AlignCenter,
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
    const double top = 4, bottom = height() - 14;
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

    const OnionSkinSettings o = m_doc ? m_doc->onionSkin() : OnionSkinSettings();
    const ViewOptions v = m_doc ? m_doc->viewOptions() : ViewOptions();

    form->addSection(tr("Onion Skin"));
    m_enabled = form->addCheck(tr("Show onion skin"), o.enabled, [this](bool on) {
        if (!m_updating)
            applyOnion([on](OnionSkinSettings &s) { s.enabled = on; });
    });
    m_enabled->setObjectName(QStringLiteral("onionEnabled"));

    m_prev = form->addSlider(tr("Previous"), 0, 10, o.previous, 0, [this](double d) {
        if (!m_updating)
            applyOnion([d](OnionSkinSettings &s) { s.previous = int(d); });
    });
    m_prev->setObjectName(QStringLiteral("onionPrevious"));
    m_next = form->addSlider(tr("Next"), 0, 10, o.next, 0, [this](double d) {
        if (!m_updating)
            applyOnion([d](OnionSkinSettings &s) { s.next = int(d); });
    });
    m_next->setObjectName(QStringLiteral("onionNext"));
    m_count = form->addCombo(tr("Count"), { tr("Drawings"), tr("Frames") }, o.byDrawings ? 0 : 1,
        [this](int i) {
            if (!m_updating)
                applyOnion([i](OnionSkinSettings &s) { s.byDrawings = i == 0; });
        });
    m_count->setObjectName(QStringLiteral("onionCount"));
    m_cycle = form->addCheck(tr("Cycle across first and last frames"), o.cycle, [this](bool on) {
        if (!m_updating)
            applyOnion([on](OnionSkinSettings &s) { s.cycle = on; });
    });
    m_cycle->setObjectName(QStringLiteral("onionCycle"));
    m_opacity = form->addSlider(tr("Opacity"), 0, 100, o.opacity * 100.0, 0,
        [this](double d) {
            if (!m_updating)
                applyOnion([d](OnionSkinSettings &s) { s.opacity = d / 100.0; });
        },
        QStringLiteral(" %"));
    m_opacity->setObjectName(QStringLiteral("onionOpacity"));
    m_mode = form->addCombo(tr("Mode"), { tr("Wash"), tr("Outline"), tr("Original"), tr("Key colours") },
        int(o.mode), [this](int i) {
            if (!m_updating)
                applyOnion([i](OnionSkinSettings &s) { s.mode = OnionSkinSettings::Mode(i); });
        });
    m_mode->setObjectName(QStringLiteral("onionMode"));
    m_bars = new OnionOffsetBars;
    connect(m_bars, &OnionOffsetBars::offsetOpacityChanged, this, [this](int off, double v) {
        if (!m_updating)
            applyOnion([off, v](OnionSkinSettings &s) { OnionOffsetBars::setOffsetOpacity(s, off, v); });
    });
    connect(m_bars, &OnionOffsetBars::resetRequested, this, [this]() {
        applyOnion([](OnionSkinSettings &s) {
            s.previousOpacities.clear();
            s.nextOpacities.clear();
        });
    });
    form->addWidget(tr("Per frame"), m_bars);
    m_filter = form->addCombo(tr("Marks"),
        { tr("All drawings"), tr("Keys"), tr("Keys + Breakdowns"), tr("In-betweens"),
            tr("Retakes"), tr("Breakdowns") }, int(o.markFilter),
        [this](int i) {
            if (!m_updating)
                applyOnion([i](OnionSkinSettings &s) {
                    s.markFilter = OnionSkinSettings::MarkFilter(i);
                });
        });
    m_filter->setObjectName(QStringLiteral("onionFilter"));
    m_allLayers = form->addCheck(tr("All layers"), o.allLayers, [this](bool on) {
        if (!m_updating)
            applyOnion([on](OnionSkinSettings &s) { s.allLayers = on; });
    }, tr("Show onion skins of every visible drawing layer, not only the current one"));
    m_allLayers->setObjectName(QStringLiteral("onionAllLayers"));
    m_registered = form->addCheck(tr("Ignore peg and camera motion"), o.registered,
        [this](bool on) {
            if (!m_updating)
                applyOnion([on](OnionSkinSettings &s) { s.registered = on; });
        }, tr("Compare neighbouring drawings at the current layer and camera pose."));
    m_registered->setObjectName(QStringLiteral("onionRegistered"));
    m_prevColor = form->addColor(tr("Previous colour"), o.previousColor, [this](const QColor &c) {
        if (!m_updating)
            applyOnion([c](OnionSkinSettings &s) { s.previousColor = c; });
    });
    m_prevColor->setObjectName(QStringLiteral("onionPrevColor"));
    m_nextColor = form->addColor(tr("Next colour"), o.nextColor, [this](const QColor &c) {
        if (!m_updating)
            applyOnion([c](OnionSkinSettings &s) { s.nextColor = c; });
    });
    m_nextColor->setObjectName(QStringLiteral("onionNextColor"));

    form->addSection(tr("Light Table"));
    m_lightTable = form->addCheck(tr("Light table"), v.lightTable, [this](bool on) {
        if (!m_updating)
            applyView([on](ViewOptions &s) { s.lightTable = on; });
    }, tr("Fade all layers except the current one"));
    m_lightTable->setObjectName(QStringLiteral("lightTable"));
    m_lightOpacity = form->addSlider(tr("Opacity"), 0, 100, v.lightTableOpacity * 100.0, 0,
        [this](double d) {
            if (!m_updating)
                applyView([d](ViewOptions &s) { s.lightTableOpacity = d / 100.0; });
        },
        QStringLiteral(" %"));
    m_lightOpacity->setObjectName(QStringLiteral("lightTableOpacity"));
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
            b6(m_lightTable);
        m_enabled->setChecked(o.enabled);
        m_count->setCurrentIndex(o.byDrawings ? 0 : 1);
        m_mode->setCurrentIndex(int(o.mode));
        m_filter->setCurrentIndex(int(o.markFilter));
        m_allLayers->setChecked(o.allLayers);
        m_cycle->setChecked(o.cycle);
        m_registered->setChecked(o.registered);
        m_lightTable->setChecked(v.lightTable);
    }
    m_prev->setValue(o.previous);
    m_next->setValue(o.next);
    m_opacity->setValue(o.opacity * 100.0);
    m_lightOpacity->setValue(v.lightTableOpacity * 100.0);
    setColorButton(m_prevColor, o.previousColor);
    setColorButton(m_nextColor, o.nextColor);
    m_bars->setSettings(o);
    m_prevColor->setEnabled(o.mode != OnionSkinSettings::Mode::KeyColours);
    m_nextColor->setEnabled(o.mode != OnionSkinSettings::Mode::KeyColours);
    m_prev->setEnabled(o.enabled);
    m_next->setEnabled(o.enabled);
    m_updating = false;
}

WP_REGISTER_PANEL({ "onionskin", QT_TRANSLATE_NOOP("wp::Panels", "Onion Skin"),
    Qt::RightDockWidgetArea, false, 60, "right-bottom",
    [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new OnionSkinPanel(ctx, parent);
    } })

} // namespace wp
