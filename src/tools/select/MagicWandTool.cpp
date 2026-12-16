#include "tools/select/MagicWandTool.h"

#include "app/shell/BarWidgets.h"
#include "core/Document.h"
#include "tools/ToolRegistry.h"
#include "tools/drawing/BarSupport.h"
#include "widgets/OptionsForm.h"

#include <QSettings>

#include <algorithm>

namespace wp {

WP_REGISTER_TOOL(MagicWandTool)

selops::WandOptions &MagicWandTool::options()
{
    static selops::WandOptions o;
    return o;
}

MagicWandTool::MagicWandTool()
{
    m_notify.setSingleShot(true);
    m_notify.setInterval(300);
    connect(&m_notify, &QTimer::timeout, this, &Tool::optionsChanged);
}

void MagicWandTool::changed()
{
    m_notify.start();
}

void MagicWandTool::setRefer(selops::Refer r)
{
    options().refer = r;
    changed();
}

void MagicWandTool::setTolerance(int v)
{
    options().tolerance = std::clamp(v, 0, 255);
    changed();
}

void MagicWandTool::setCloseGap(int v)
{
    options().closeGap = std::clamp(v, 0, 30);
    changed();
}

void MagicWandTool::setAreaScale(int v)
{
    options().areaScale = std::clamp(v, -30, 30);
    changed();
}

void MagicWandTool::setAntialias(bool on)
{
    options().antialias = on;
    changed();
}

void MagicWandTool::press(const ToolEvent &e)
{
    if (!document() || e.button != Qt::LeftButton)
        return;
    const auto op = selops::opFromModifiers(e.modifiers);
    if (!selops::applyWand(*document(), e.stagePos, options(), op))
        showMessage(tr("Nothing to select here."));
}

bool MagicWandTool::handleEditAction(EditAction action)
{
    if (!document())
        return false;
    if (action == EditAction::SelectAll) {
        selops::selectAll(*document());
        return true;
    }
    if (action == EditAction::Deselect) {
        document()->clearSelection();
        return true;
    }
    return false;
}

namespace {
const QStringList &referNames()
{
    static const QStringList names { QObject::tr("Editing layer"), QObject::tr("All visible layers"),
        QObject::tr("Reference layers") };
    return names;
}
} // namespace

QWidget *MagicWandTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    const selops::WandOptions &o = options();
    f->addSection(tr("Magic Wand"));
    f->addCombo(tr("Refer to"), referNames(), int(o.refer),
        [this](int i) { setRefer(selops::Refer(std::clamp(i, 0, 2))); });
    f->addSlider(tr("Tolerance"), 0, 255, o.tolerance, 0, [this](double v) { setTolerance(int(v)); });
    f->addSlider(tr("Close gap"), 0, 30, o.closeGap, 0, [this](double v) { setCloseGap(int(v)); },
        tr(" px"));
    f->addSlider(tr("Area scaling"), -30, 30, o.areaScale, 0,
        [this](double v) { setAreaScale(int(v)); }, tr(" px"));
    f->addCheck(tr("Anti-alias"), o.antialias, [this](bool v) { setAntialias(v); });
    f->addNote(tr("Shift adds to the selection, Alt subtracts, Shift+Alt intersects."));
    f->addStretch();
    return f;
}

QWidget *MagicWandTool::createOptionsBar(QWidget *parent)
{
    QHBoxLayout *h = nullptr;
    QWidget *w = bar::row(parent, &h);
    const selops::WandOptions &o = options();
    h->addWidget(makeBarCombo(tr("Refer to"), referNames(), int(o.refer),
        [this](int i) { setRefer(selops::Refer(std::clamp(i, 0, 2))); }, nullptr, w));
    h->addWidget(makeBarSeparator(w));
    auto *tol = new BarSlider(tr("Tolerance"), 0, 255, o.tolerance, 0, {}, 1.0, w);
    connect(tol, &BarSlider::valueChanged, this, [this](double v) { setTolerance(int(v)); });
    h->addWidget(tol);
    auto *gap = new BarSlider(tr("Gap"), 0, 30, o.closeGap, 0, tr(" px"), 1.0, w);
    connect(gap, &BarSlider::valueChanged, this, [this](double v) { setCloseGap(int(v)); });
    h->addWidget(gap);
    auto *area = new BarSlider(tr("Area"), -30, 30, o.areaScale, 0, tr(" px"), 1.0, w);
    connect(area, &BarSlider::valueChanged, this, [this](double v) { setAreaScale(int(v)); });
    h->addWidget(area);
    h->addWidget(bar::toggle(w, QStringLiteral("actions/blur"), tr("Anti-alias"), o.antialias,
        [this](bool v) { setAntialias(v); }));
    return w;
}

void MagicWandTool::saveSettings(QSettings &s) const
{
    const selops::WandOptions &o = options();
    s.setValue("refer", int(o.refer));
    s.setValue("tolerance", o.tolerance);
    s.setValue("closeGap", o.closeGap);
    s.setValue("areaScale", o.areaScale);
    s.setValue("antialias", o.antialias);
}

void MagicWandTool::loadSettings(QSettings &s)
{
    selops::WandOptions &o = options();
    o.refer = selops::Refer(std::clamp(s.value("refer", int(o.refer)).toInt(), 0, 2));
    o.tolerance = std::clamp(s.value("tolerance", o.tolerance).toInt(), 0, 255);
    o.closeGap = std::clamp(s.value("closeGap", o.closeGap).toInt(), 0, 30);
    o.areaScale = std::clamp(s.value("areaScale", o.areaScale).toInt(), -30, 30);
    o.antialias = s.value("antialias", o.antialias).toBool();
}

} // namespace wp
