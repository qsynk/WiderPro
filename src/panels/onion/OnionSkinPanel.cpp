#include "panels/onion/OnionSkinPanel.h"

#include "panels/properties/PropertyWidgets.h"
#include "widgets/OptionsForm.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QScrollArea>
#include <QVBoxLayout>

namespace wp {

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
    m_opacity = form->addSlider(tr("Opacity"), 0, 100, o.opacity * 100.0, 0,
        [this](double d) {
            if (!m_updating)
                applyOnion([d](OnionSkinSettings &s) { s.opacity = d / 100.0; });
        },
        QStringLiteral(" %"));
    m_opacity->setObjectName(QStringLiteral("onionOpacity"));
    m_mode = form->addCombo(tr("Mode"), { tr("Wash"), tr("Outline"), tr("Original") },
        int(o.mode), [this](int i) {
            if (!m_updating)
                applyOnion([i](OnionSkinSettings &s) { s.mode = OnionSkinSettings::Mode(i); });
        });
    m_mode->setObjectName(QStringLiteral("onionMode"));
    m_filter = form->addCombo(tr("Marks"),
        { tr("All drawings"), tr("Keys"), tr("Keys + Breakdowns") }, int(o.markFilter),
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
        m_lightTable->setChecked(v.lightTable);
    }
    m_prev->setValue(o.previous);
    m_next->setValue(o.next);
    m_opacity->setValue(o.opacity * 100.0);
    m_lightOpacity->setValue(v.lightTableOpacity * 100.0);
    setColorButton(m_prevColor, o.previousColor);
    setColorButton(m_nextColor, o.nextColor);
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
