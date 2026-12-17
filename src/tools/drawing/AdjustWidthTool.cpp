#include "tools/drawing/AdjustWidthTool.h"

#include "app/shell/BarWidgets.h"
#include "tools/ToolRegistry.h"
#include "tools/drawing/BarSupport.h"
#include "widgets/OptionsForm.h"

#include <QHBoxLayout>
#include <QLineF>

#include <algorithm>
#include <cmath>

namespace wp {

WP_REGISTER_TOOL(AdjustWidthTool)

void AdjustWidthTool::setBrushSize(double size)
{
    m_settings.size = std::clamp(size, 1.0, brushSizeMaximum());
    emit optionsChanged();
}

void AdjustWidthTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton || !document())
        return;
    m_edit.setDocument(document());
    QString error;
    if (!m_edit.begin(&error, false)) {
        showMessage(error);
        return;
    }
    if (m_edit.isMaskEdit() || m_edit.artMode() != ArtMode::Vector || !m_edit.drawing()) {
        m_edit.cancel();
        showMessage(tr("Adjust Line Width works on vector art layers."));
        return;
    }
    m_active = true;
    m_changed = false;
    m_pressure = e.pressure;
    m_last = m_edit.toLocal(e.stagePos);
    dab(e);
}

void AdjustWidthTool::dab(const ToolEvent &e)
{
    const double scale = std::max(1e-6, m_edit.stageScale());
    geom::WidthBrush b;
    b.mode = m_settings.mode;
    b.radius = m_settings.size / 2.0 / scale;
    b.strength = m_settings.strength * 0.2; // Dabs overlap about five times along a drag
    b.targetWidth = m_settings.setWidth / scale;
    b.falloff = m_settings.falloff;
    b.pressure = m_settings.pressure ? std::clamp(double(e.pressure), 0.05, 1.0) : 1.0;
    const QPointF to = m_edit.toLocal(e.stagePos);
    // Dabs along the way so a fast drag leaves no gaps (one every quarter radius).
    const double dist = QLineF(m_last, to).length();
    const int steps = std::max(1, int(std::ceil(dist / std::max(1e-6, b.radius * 0.25))));
    for (int i = 1; i <= steps; ++i) {
        const QPointF c = m_last + (to - m_last) * (double(i) / steps);
        if (geom::applyWidthDab(m_edit.art(), c, b) > 0)
            m_changed = true;
    }
    m_last = to;
    if (m_changed)
        m_edit.touch();
    requestRepaint();
}

void AdjustWidthTool::move(const ToolEvent &e)
{
    if (!m_active)
        return;
    dab(e);
}

void AdjustWidthTool::release(const ToolEvent &)
{
    if (!m_active)
        return;
    m_active = false;
    if (m_changed)
        m_edit.commit(tr("Adjust Line Width"));
    else
        m_edit.cancel();
    requestRepaint();
}

void AdjustWidthTool::cancel()
{
    if (!m_active)
        return;
    m_active = false;
    m_edit.cancel();
    requestRepaint();
}

QWidget *AdjustWidthTool::createOptionsBar(QWidget *parent)
{
    QHBoxLayout *h = nullptr;
    QWidget *w = bar::row(parent, &h);
    h->addWidget(makeBarCombo(tr("Mode"), { tr("Thicken"), tr("Thin"), tr("Set width") },
        int(m_settings.mode), [this](int i) { m_settings.mode = geom::WidthMode(i); notifyOptions(); },
        nullptr, w));
    auto *size = new BarSlider(tr("Size"), 1, 300, m_settings.size, 0, tr(" px"), 1.0, w);
    connect(size, &BarSlider::valueChanged, this, [this](double v) { m_settings.size = v; });
    h->addWidget(size);
    auto *strength = new BarSlider(tr("Strength"), 1, 100, m_settings.strength * 100, 0, tr(" %"), 1.0, w);
    connect(strength, &BarSlider::valueChanged, this, [this](double v) { m_settings.strength = v / 100.0; });
    h->addWidget(strength);
    return w;
}

QWidget *AdjustWidthTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    f->addSection(tr("Adjust Line Width"));
    f->addButtonRow(tr("Mode"), { tr("Thicken"), tr("Thin"), tr("Set width") }, int(m_settings.mode),
        [this](int i) { m_settings.mode = geom::WidthMode(i); notifyOptions(); });
    f->addSlider(tr("Brush size"), 1, 300, m_settings.size, 0,
        [this](double v) { m_settings.size = v; }, tr(" px"));
    f->addSlider(tr("Strength"), 1, 100, m_settings.strength * 100, 0,
        [this](double v) { m_settings.strength = v / 100.0; }, tr(" %"));
    f->addSlider(tr("Width (Set)"), 0.1, 100, m_settings.setWidth, 1,
        [this](double v) { m_settings.setWidth = v; }, tr(" px"));
    f->addSlider(tr("Falloff"), 0, 100, m_settings.falloff * 100, 0,
        [this](double v) { m_settings.falloff = v / 100.0; }, tr(" %"));
    f->addCheck(tr("Pen pressure controls strength"), m_settings.pressure,
        [this](bool v) { m_settings.pressure = v; });
    f->addNote(tr("Vector lines only. Each drag is one undo step."));
    f->addStretch();
    return f;
}

void AdjustWidthTool::saveSettings(QSettings &s) const
{
    s.setValue("mode", int(m_settings.mode));
    s.setValue("size", m_settings.size);
    s.setValue("strength", m_settings.strength);
    s.setValue("setWidth", m_settings.setWidth);
    s.setValue("falloff", m_settings.falloff);
    s.setValue("pressure", m_settings.pressure);
}

void AdjustWidthTool::loadSettings(QSettings &s)
{
    m_settings.mode = geom::WidthMode(std::clamp(s.value("mode", int(m_settings.mode)).toInt(), 0, 2));
    m_settings.size = std::clamp(s.value("size", m_settings.size).toDouble(), 1.0, 300.0);
    m_settings.strength = std::clamp(s.value("strength", m_settings.strength).toDouble(), 0.01, 1.0);
    m_settings.setWidth = std::clamp(s.value("setWidth", m_settings.setWidth).toDouble(), 0.1, 100.0);
    m_settings.falloff = std::clamp(s.value("falloff", m_settings.falloff).toDouble(), 0.0, 1.0);
    m_settings.pressure = s.value("pressure", m_settings.pressure).toBool();
}

} // namespace wp
