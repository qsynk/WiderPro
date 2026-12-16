#include "tools/inkpaint/SpeedFillTool.h"

#include "app/Theme.h"
#include "app/shell/BarWidgets.h"
#include "canvas/CanvasView.h"
#include "tools/ToolRegistry.h"
#include "tools/drawing/BarSupport.h"
#include "tools/inkpaint/PaintTool.h"
#include "widgets/OptionsForm.h"

#include <QHBoxLayout>
#include <QPainter>
#include <QPointer>
#include <QSettings>

#include <algorithm>

namespace wp {

WP_REGISTER_TOOL(SpeedFillTool)

namespace {
QStringList carryNames()
{
    return { QObject::tr("Off"), QObject::tr("Next drawings"), QObject::tr("Cell selection") };
}
} // namespace

SpeedFillTool::Settings &SpeedFillTool::settings()
{
    static Settings s;
    return s;
}

SpeedFillTool::SpeedFillTool()
{
    m_notify.setSingleShot(true);
    m_notify.setInterval(300);
    connect(&m_notify, &QTimer::timeout, this, &Tool::optionsChanged);
}

bool SpeedFillTool::speedFill(const QVector<QPointF> &scribble, bool async)
{
    Document *doc = document();
    if (!doc || scribble.isEmpty())
        return false;
    if (doc->editingMask()) {
        showMessage(tr("Speedfill does not work on a layer mask."));
        return false;
    }
    const PaintSettings &ps = PaintTool::settings();
    const double viewScale = canvas() ? std::max(1e-6, canvas()->viewScale()) : 1.0;
    fillops::FillSettings fs;
    fs.mode = paintops::PaintMode::Paint;
    fs.color = doc->currentColor();
    fs.gapStage = ps.gapPixels() / viewScale;
    fs.tolerance = ps.tolerance;
    fs.refer = fillops::Refer(std::clamp(ps.referTo, 0, 2));
    fs.areaScale = ps.areaScale;
    fs.narrow = ps.narrow;
    fs.recolourStrokes = false;
    const QVector<QPointF> seeds = fillops::resamplePolyline(scribble, std::max(2.0, 5.0 / viewScale));
    const Settings carry = settings();
    const bool refer = fs.refer != fillops::Refer::Editing;
    const QString text = name();

    QPointer<SpeedFillTool> self(this);
    auto build = [self, doc = QPointer<Document>(doc), carry, refer, fs, seeds,
                     text]() -> fillops::AsyncQueue::Work {
        if (!doc || !self)
            return {};
        QString why;
        QVector<fillops::TargetInfo> targets;
        if (carry.carryMode == 1)
            targets = fillops::followingTargets(*doc, std::max(0, carry.carryCount), &why);
        else if (carry.carryMode == 2)
            targets = fillops::rangeTargets(*doc, fillops::ApplyTo::CellRange, refer, &why);
        else
            targets = fillops::rangeTargets(*doc, fillops::ApplyTo::Current, refer, &why);
        if (targets.isEmpty()) {
            self->showMessage(why.isEmpty() ? tr("There is no drawing in this cell.") : why);
            return {};
        }
        return fillops::makeFillWork(*doc, targets, fs.refer, text,
            [fs, seeds](Drawing &d, const fillops::TargetInfo &t, const fillops::FillContext &c) {
                return fillops::fillZonesAt(d, t, c, seeds, fs);
            },
            [self](bool ok, const fillops::FillOutcome &o, const QString &why) {
                if (!self)
                    return;
                self->showMessage(ok ? tr("Filled %n zone(s)", nullptr, o.total.changes()) : why,
                    1500);
            });
    };
    if (async)
        return fillops::AsyncQueue::instance().submit(build);
    const fillops::AsyncQueue::Work work = build();
    if (!work)
        return false;
    bool ok = false;
    // Run inline; the result is applied right here.
    const fillops::AsyncQueue::Apply apply = work();
    const int before = doc->undoStack()->index();
    if (apply)
        apply();
    ok = doc->undoStack()->index() != before;
    return ok;
}

void SpeedFillTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton)
        return;
    m_active = true;
    m_scribble = { e.stagePos };
}

void SpeedFillTool::move(const ToolEvent &e)
{
    if (!m_active)
        return;
    m_scribble.push_back(e.stagePos);
    requestRepaint();
}

void SpeedFillTool::release(const ToolEvent &e)
{
    if (!m_active)
        return;
    m_active = false;
    m_scribble.push_back(e.stagePos);
    const QVector<QPointF> s = m_scribble;
    m_scribble.clear();
    requestRepaint();
    speedFill(s, true);
}

void SpeedFillTool::cancel()
{
    fillops::AsyncQueue::instance().cancelAll();
    if (m_active) {
        m_active = false;
        m_scribble.clear();
        requestRepaint();
    }
}

void SpeedFillTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!m_active || m_scribble.size() < 2)
        return;
    QPolygonF poly;
    for (const QPointF &s : std::as_const(m_scribble))
        poly << view.stageToView().map(s);
    QColor c = document() ? document()->scene().palettes.colorOf(document()->currentColor())
                          : Theme::colors().accent;
    c.setAlpha(200);
    QPen pen(c, 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    p.drawPolyline(poly);
}

QWidget *SpeedFillTool::createOptionsBar(QWidget *parent)
{
    QHBoxLayout *h = nullptr;
    QWidget *w = bar::row(parent, &h);
    const Settings &s = settings();
    h->addWidget(makeBarCombo(tr("Carry to"), carryNames(), s.carryMode,
        [this](int i) {
            settings().carryMode = std::clamp(i, 0, 2);
            changed();
        },
        nullptr, w));
    auto *n = new BarSlider(tr("Drawings"), 1, 50, s.carryCount, 0, {}, 1.0, w);
    connect(n, &BarSlider::valueChanged, this, [this](double v) {
        settings().carryCount = int(v);
        changed();
    });
    h->addWidget(n);
    return w;
}

QWidget *SpeedFillTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    const Settings &s = settings();
    f->addSection(tr("Speedfill"));
    f->addCombo(tr("Carry to following drawings"), carryNames(), s.carryMode, [this](int i) {
        settings().carryMode = std::clamp(i, 0, 2);
        changed();
    });
    f->addSlider(tr("Next drawings"), 1, 50, s.carryCount, 0, [this](double v) {
        settings().carryCount = int(v);
        changed();
    });
    f->addNote(tr("Gap, tolerance, refer-to and area scaling are shared with the Paint tool."));
    f->addStretch();
    return f;
}

void SpeedFillTool::saveSettings(QSettings &s) const
{
    s.setValue("carryMode", settings().carryMode);
    s.setValue("carryCount", settings().carryCount);
}

void SpeedFillTool::loadSettings(QSettings &s)
{
    Settings &st = settings();
    st.carryMode = std::clamp(s.value("carryMode", st.carryMode).toInt(), 0, 2);
    st.carryCount = std::clamp(s.value("carryCount", st.carryCount).toInt(), 1, 50);
}

} // namespace wp
