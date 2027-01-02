#include "tools/comic/PanelTool.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "tools/ToolRegistry.h"
#include "tools/select/SelectionSupport.h"
#include "widgets/OptionsForm.h"

#include <QKeyEvent>
#include <QLineF>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace wp {

WP_REGISTER_TOOL(PanelTool)

using comic::Frame;
using comic::Panel;

namespace {
    constexpr double kReach = 9; // View pixels around a side or a corner

    double distanceTo(const QPointF &p, const QPointF &a, const QPointF &b)
    {
        const QPointF d = b - a;
        const double l = d.x() * d.x() + d.y() * d.y();
        const double t = l > 0 ? std::clamp(((p - a).x() * d.x() + (p - a).y() * d.y()) / l, 0.0, 1.0) : 0.0;
        return QLineF(p, a + d * t).length();
    }
    void drawHandle(QPainter &p, const QPointF &at, bool round = false)
    {
        p.setPen(QPen(Theme::colors().accent, 1.5));
        p.setBrush(Qt::white);
        const QRectF r(at.x() - 4, at.y() - 4, 8, 8);
        if (round)
            p.drawEllipse(r);
        else
            p.drawRect(r);
    }
} // namespace

PanelTool::PanelTool() = default;

void PanelTool::activate()
{
    if (!document())
        return;
    connect(document(), &Document::layersChanged, this, [this]() { prune(); });
    connect(document(), &Document::documentReset, this, [this]() {
        cancel();
        choose({});
    });
    connect(document(), &Document::sceneChanged, this, [this]() { requestRepaint(); });
}

void PanelTool::deactivate()
{
    cancel();
    if (document())
        document()->disconnect(this);
}

void PanelTool::prune()
{
    const int before = m_selected.size();
    m_selected.removeIf([this](Uid uid) {
        const Layer *l = document()->layer(uid);
        return !l || !comic::frameOf(*l);
    });
    if (before != m_selected.size())
        emit optionsChanged();
    requestRepaint();
}

void PanelTool::choose(const QVector<Uid> &panels)
{
    if (m_selected == panels)
        return;
    m_selected = panels;
    if (!panels.isEmpty())
        if (const Layer *l = document()->layer(panels.last()))
            if (const auto f = comic::frameOf(*l)) {
                m_look = *f;
                m_lineOn = f->line > 0;
                if (!m_lineOn)
                    m_look.line = 8;
            }
    emit optionsChanged();
    requestRepaint();
}

PanelTool::Hit PanelTool::hitAt(const ToolEvent &e) const
{
    const auto panels = comic::panels(*document());
    const CanvasView &view = *canvas();
    const auto at = [&view](const QPointF &p) { return view.mapToView(p); };
    // The chosen panels first, so that their handles win where panels touch.
    QVector<Panel> order;
    for (const Panel &p : panels)
        if (m_selected.contains(p.layer))
            order.prepend(p);
        else
            order.append(p);
    const auto usable = [this](const Panel &p) {
        const Layer *l = document()->layer(p.layer);
        return l && l->isEffectivelyVisible() && !l->isEffectivelyLocked();
    };
    for (const Panel &p : std::as_const(order)) {
        if (!usable(p))
            continue;
        if (m_selected.contains(p.layer) && QLineF(at(p.frame.bounds().center()), e.viewPos).length() <= kReach + 2)
            return { Grab::Move, p.layer, 0 };
        for (int i = 0; i < p.frame.corners.size(); ++i)
            if (QLineF(at(p.frame.corners[i]), e.viewPos).length() <= kReach)
                return { Grab::Corner, p.layer, i };
    }
    for (const Panel &p : std::as_const(order)) {
        if (!usable(p))
            continue;
        for (int i = 0; i < p.frame.corners.size(); ++i)
            if (distanceTo(e.viewPos, at(p.frame.corners[i]), at(p.frame.corners[(i + 1) % p.frame.corners.size()]))
                <= kReach)
                return { Grab::Edge, p.layer, i };
    }
    for (const Panel &p : panels)
        if (usable(p) && p.frame.contains(e.stagePos))
            return { Grab::Cut, p.layer, 0 };
    return { Grab::New, 0, 0 };
}

QRectF PanelTool::page() const
{
    return document()->scene().cameraRect();
}

// To the sides of other panels, a gap away from them, and the page's margin.
QPointF PanelTool::snapped(const QPointF &p, Uid except) const
{
    const double reach = 10 / std::max(0.01, canvas()->viewScale());
    const QRectF sheet = page();
    const double margin = std::round(std::min(sheet.width(), sheet.height()) * 0.04);
    QVector<double> xs { sheet.left() + margin, sheet.right() - margin }, ys { sheet.top() + margin, sheet.bottom() - margin };
    for (const Panel &other : comic::panels(*document())) {
        if (other.layer == except)
            continue;
        const QRectF b = other.frame.bounds();
        xs << b.left() << b.right() << b.left() - m_gaps.across << b.right() + m_gaps.across;
        ys << b.top() << b.bottom() << b.top() - m_gaps.down << b.bottom() + m_gaps.down;
    }
    const auto nearest = [reach](double v, const QVector<double> &at) {
        double best = v, off = reach;
        for (double a : at)
            if (std::abs(a - v) < off) {
                off = std::abs(a - v);
                best = a;
            }
        return best;
    };
    return { nearest(p.x(), xs), nearest(p.y(), ys) };
}

// Level and upright are what one usually means.
QPointF PanelTool::straightened(const QPointF &from, const QPointF &to, bool force) const
{
    const QPointF d = to - from;
    const double degrees = std::atan2(std::abs(d.y()), std::abs(d.x())) * 180 / std::numbers::pi;
    if (degrees < (force ? 45 : 3))
        return { to.x(), from.y() };
    if (degrees > (force ? 45 : 87))
        return { from.x(), to.y() };
    return to;
}

QVector<Panel> PanelTool::dragged() const
{
    const auto panels = comic::panels(*document());
    QVector<Frame> frames;
    int which = -1;
    for (const Panel &p : panels) {
        if (p.layer == m_grab.panel)
            which = int(frames.size());
        frames << p.frame;
    }
    if (which < 0)
        return {};
    const double reach = std::max(m_gaps.across, m_gaps.down) * 1.6 + 2;
    QVector<Frame> moved = frames;
    const QPointF by = m_now - m_pressStage;
    if (m_grab.grab == Grab::Edge) {
        const QPolygonF &c = frames[which].corners;
        const QPointF a = c[m_grab.index], b = c[(m_grab.index + 1) % c.size()], d = b - a;
        const double l = std::max(1e-6, std::hypot(d.x(), d.y()));
        const QPointF out(d.y() / l, -d.x() / l);
        double amount = by.x() * out.x() + by.y() * out.y();
        const QPointF mid = (a + b) / 2, to = snapped(mid + out * amount, m_grab.panel);
        amount = (to.x() - mid.x()) * out.x() + (to.y() - mid.y()) * out.y();
        moved = comic::moveEdge(frames, which, m_grab.index, amount, reach);
    } else if (m_grab.grab == Grab::Corner) {
        moved = comic::moveCorner(
            frames, which, m_grab.index, snapped(frames[which].corners[m_grab.index] + by, m_grab.panel), reach);
    } else if (m_grab.grab == Grab::Move) {
        const QPointF corner = frames[which].bounds().topLeft();
        const QPointF shift = snapped(corner + by, m_grab.panel) - corner;
        moved[which].corners.translate(shift);
    }
    QVector<Panel> out;
    for (int i = 0; i < panels.size(); ++i)
        if (moved[i].corners != frames[i].corners)
            out << Panel { panels[i].layer, moved[i] };
    return out;
}

void PanelTool::press(const ToolEvent &e)
{
    if (!document() || !canvas() || e.button != Qt::LeftButton)
        return;
    m_grab = hitAt(e);
    // Alt: a new panel even inside one (an inset).
    if (e.modifiers & Qt::AltModifier)
        m_grab = { Grab::New, 0, 0 };
    m_pressStage = m_grab.grab == Grab::New ? snapped(e.stagePos, 0) : e.stagePos;
    m_pressView = e.viewPos;
    m_now = e.stagePos;
    m_down = true;
    m_dragged = false;
    requestRepaint();
}

void PanelTool::move(const ToolEvent &e)
{
    if (!m_down)
        return;
    m_now = e.stagePos;
    m_straight = e.modifiers & Qt::ShiftModifier;
    m_dragged = m_dragged || QLineF(m_pressView, e.viewPos).length() > 4;
    requestRepaint();
}

void PanelTool::release(const ToolEvent &e)
{
    if (!m_down)
        return;
    move(e);
    m_down = false;
    const Hit grab = m_grab;
    Document &doc = *document();
    if (!m_dragged) {
        if (const Uid uid = comic::panelAt(doc, e.stagePos)) {
            QVector<Uid> now = m_selected;
            if (!(e.modifiers & Qt::ShiftModifier))
                now = { uid };
            else if (!now.removeOne(uid))
                now << uid;
            choose(now);
            if (const Uid art = comic::drawingLayerOf(doc, uid))
                doc.setCurrentLayer(art);
        } else {
            choose({});
        }
    } else if (grab.grab == Grab::New || grab.grab == Grab::Cut) {
        const QPointF to = straightened(m_pressStage, m_now, m_straight);
        const auto all = comic::panels(doc);
        const bool through = std::any_of(all.begin(), all.end(),
            [&](const Panel &p) { return comic::crosses(p.frame, m_pressStage, to); });
        if (grab.grab == Grab::Cut || (through && !(e.modifiers & Qt::AltModifier))) {
            const auto made = comic::cutAlong(doc, m_pressStage, to, m_gaps);
            if (made.isEmpty())
                showMessage(tr("The line does not cut a panel in two."));
        } else {
            const QRectF box = QRectF(m_pressStage, snapped(m_now, 0)).normalized();
            if (box.width() >= 20 && box.height() >= 20) {
                Frame f = m_look;
                f.corners = Frame::rect(box).corners;
                f.line = m_lineOn ? m_look.line : 0;
                f.seed = int(comic::panels(doc).size()) * 7 + 1;
                if (const Uid uid = comic::addPanel(doc, f))
                    choose({ uid });
            }
        }
    } else {
        const auto changed = dragged();
        if (!changed.isEmpty())
            comic::setFrames(doc, changed, grab.grab == Grab::Move ? tr("Move Panel") : tr("Reshape Panel"));
        choose({ grab.panel });
    }
    m_grab = {};
    requestRepaint();
}

void PanelTool::cancel()
{
    m_down = false;
    m_grab = {};
    requestRepaint();
}

void PanelTool::removeSelected()
{
    if (m_selected.isEmpty())
        return;
    const auto gone = m_selected;
    document()->beginMacro(tr("Delete Panel"));
    for (Uid uid : gone)
        document()->removeLayer(uid);
    document()->endMacro();
    choose({});
}

void PanelTool::joinSelected()
{
    if (m_selected.size() < 2) {
        showMessage(tr("Choose two panels first: click one, then Shift-click the other."));
        return;
    }
    const Uid keep = m_selected.first();
    const auto others = m_selected.mid(1);
    document()->beginMacro(tr("Join Panels"));
    for (Uid uid : others)
        comic::join(*document(), keep, uid);
    document()->endMacro();
    choose({ keep });
}

void PanelTool::addLayout(const QString &id)
{
    const QRectF sheet = page();
    const double margin = std::round(std::min(sheet.width(), sheet.height()) * 0.04);
    Frame f = m_look;
    f.line = m_lineOn ? m_look.line : 0;
    const auto made = comic::applyLayout(
        *document(), id, sheet.adjusted(margin, margin, -margin, -margin), m_gaps, f);
    if (!made.isEmpty())
        choose({ made.first() });
}

bool PanelTool::wantsKey(const QKeyEvent *e) const
{
    return !m_selected.isEmpty()
        && (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace || e->key() == Qt::Key_J
            || e->key() == Qt::Key_Escape);
}

bool PanelTool::keyPress(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Escape) {
        if (m_down)
            cancel();
        else
            choose({});
        return true;
    }
    if (m_selected.isEmpty())
        return false;
    if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) {
        removeSelected();
        return true;
    }
    if (e->key() == Qt::Key_J && e->modifiers() == Qt::NoModifier) {
        joinSelected();
        return true;
    }
    return false;
}

bool PanelTool::handleEditAction(EditAction action)
{
    if (action == EditAction::Delete && !m_selected.isEmpty()) {
        removeSelected();
        return true;
    }
    if (action == EditAction::Deselect && !m_selected.isEmpty()) {
        choose({});
        return true;
    }
    return false;
}

void PanelTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!document())
        return;
    const auto at = [&view](const QPointF &s) { return view.mapToView(s); };
    const auto shape = [&at](const QPolygonF &poly) {
        QPolygonF out;
        for (const QPointF &c : poly)
            out << at(c);
        return out;
    };
    const QColor accent = Theme::colors().accent;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const auto panels = comic::panels(*document());
    for (const Panel &panel : panels) {
        const bool chosen = m_selected.contains(panel.layer);
        p.setPen(QPen(accent, chosen ? 2 : 1, chosen ? Qt::SolidLine : Qt::DotLine));
        p.setBrush(Qt::NoBrush);
        p.drawPolygon(shape(panel.frame.corners));
        if (!chosen)
            continue;
        for (const QPointF &c : panel.frame.corners)
            drawHandle(p, at(c));
        drawHandle(p, at(panel.frame.bounds().center()), true);
    }
    if (m_down && m_dragged) {
        QPen pen(accent, 2, Qt::DashLine);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        if (m_grab.grab == Grab::New || m_grab.grab == Grab::Cut) {
            const QPointF to = straightened(m_pressStage, m_now, m_straight);
            const bool through = std::any_of(panels.begin(), panels.end(),
                [&](const Panel &panel) { return comic::crosses(panel.frame, m_pressStage, to); });
            if (m_grab.grab == Grab::Cut || through) {
                // The pieces the cut would leave.
                for (const Panel &panel : panels)
                    if (comic::crosses(panel.frame, m_pressStage, to)
                        || (m_grab.grab == Grab::Cut && panel.layer == m_grab.panel))
                        for (const Frame &f : comic::split(panel.frame, m_pressStage, to, m_gaps))
                            p.drawPolygon(shape(f.corners));
                p.setPen(QPen(accent, 1));
                p.drawLine(at(m_pressStage), at(to));
            } else {
                p.drawPolygon(shape(Frame::rect(QRectF(m_pressStage, snapped(m_now, 0))).corners));
            }
        } else {
            for (const Panel &panel : dragged())
                p.drawPolygon(shape(panel.frame.corners));
        }
    }
    p.restore();
}

void PanelTool::restyle(bool finished)
{
    m_styling = !finished;
    if (!finished || m_selected.isEmpty())
        return;
    QVector<Panel> changed;
    for (Uid uid : std::as_const(m_selected))
        if (const Layer *l = document()->layer(uid))
            if (auto f = comic::frameOf(*l)) {
                const Frame before = *f;
                f->line = m_lineOn ? m_look.line : 0;
                f->round = m_look.round;
                f->hand = m_look.hand;
                f->colour = m_look.colour;
                if (f->toJson() != before.toJson())
                    changed << Panel { uid, *f };
            }
    if (!changed.isEmpty())
        comic::setFrames(*document(), changed, tr("Panel Border"));
}

QWidget *PanelTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    const auto slider = [this, f](const QString &label, double min, double max, double value, const QString &suffix,
                            const std::function<void(double)> &set, bool restyles = true) {
        SliderSpin *s = f->addSlider(label, min, max, value, 0,
            [this, set, restyles](double v) {
                set(v);
                if (restyles)
                    restyle(false);
            },
            suffix);
        if (restyles)
            connect(s, &kit::SliderBar::editingFinished, this, [this]() { restyle(true); });
    };
    f->addCheck(tr("Border line"), m_lineOn, [this](bool on) {
        m_lineOn = on;
        restyle(true);
    });
    slider(tr("Line width"), 1, 40, m_look.line, tr(" px"), [this](double v) { m_look.line = v; });
    slider(tr("Rounded corners"), 0, 200, m_look.round, tr(" px"), [this](double v) { m_look.round = v; });
    slider(tr("Drawn by hand"), 0, 100, m_look.hand * 100, tr(" %"), [this](double v) { m_look.hand = v / 100; });
    f->addColor(tr("Line colour"), m_look.colour, [this](const QColor &c) {
        m_look.colour = c;
        restyle(true);
    });
    slider(tr("Gap side by side"), 0, 120, m_gaps.across, tr(" px"), [this](double v) { m_gaps.across = v; }, false);
    slider(tr("Gap above and below"), 0, 200, m_gaps.down, tr(" px"), [this](double v) { m_gaps.down = v; }, false);

    f->addSection(tr("Ready layouts"));
    const auto all = comic::layouts();
    const bool strip = document() && document()->scene().kind == ProjectKind::Webtoon;
    QStringList names, ids;
    for (const auto &l : all)
        if (l.strip == strip || !strip) {
            names << l.name;
            ids << l.id;
        }
    m_layout = std::clamp(m_layout, 0, int(ids.size()) - 1);
    f->addCombo(tr("Layout"), names, m_layout, [this](int i) { m_layout = i; });
    f->addFullWidthWidget(sel::actionRow(f, { tr("Add to page") }, {}, [this, ids](int) {
        addLayout(ids.value(m_layout));
    }));
    if (!m_selected.isEmpty()) {
        f->addSection(tr("Chosen panel"));
        QStringList texts { tr("Delete") };
        if (m_selected.size() > 1)
            texts << tr("Join");
        f->addFullWidthWidget(sel::actionRow(f, texts, {}, [this](int i) {
            if (i == 0)
                removeSelected();
            else
                joinSelected();
        }));
    }
    f->addStretch();
    return f;
}

void PanelTool::saveSettings(QSettings &s) const
{
    s.setValue("line", m_look.line);
    s.setValue("lineOn", m_lineOn);
    s.setValue("round", m_look.round);
    s.setValue("hand", m_look.hand);
    s.setValue("colour", m_look.colour.name());
    s.setValue("gapAcross", m_gaps.across);
    s.setValue("gapDown", m_gaps.down);
}

void PanelTool::loadSettings(QSettings &s)
{
    m_look.line = std::clamp(s.value("line", m_look.line).toDouble(), 1.0, 40.0);
    m_lineOn = s.value("lineOn", true).toBool();
    m_look.round = std::clamp(s.value("round", 0.0).toDouble(), 0.0, 200.0);
    m_look.hand = std::clamp(s.value("hand", 0.0).toDouble(), 0.0, 1.0);
    const QColor c(s.value("colour", "#000000").toString());
    if (c.isValid())
        m_look.colour = c;
    m_gaps.across = std::clamp(s.value("gapAcross", m_gaps.across).toDouble(), 0.0, 120.0);
    m_gaps.down = std::clamp(s.value("gapDown", m_gaps.down).toDouble(), 0.0, 200.0);
}

} // namespace wp
