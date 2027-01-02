#include "tools/shapes/EffectLinesTool.h"

#include "app/Theme.h"
#include "app/shell/BarWidgets.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "tools/ToolRegistry.h"
#include "tools/drawing/BarSupport.h"
#include "tools/inkpaint/PaintOps.h"
#include "widgets/OptionsForm.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineF>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSettings>

#include <algorithm>
#include <cmath>

namespace wp {

WP_REGISTER_TOOL(FocusLinesTool)
WP_REGISTER_TOOL(SpeedLinesTool)

double EffectLinesTool::pixel() const
{
    return canvas() ? 1.0 / std::max(1e-6, canvas()->viewScale()) : 1.0;
}

void EffectLinesTool::setBrushSize(double size)
{
    m_settings.thickness = std::clamp(size, 0.5, brushSizeMaximum());
    requestRepaint();
    emit optionsChanged();
}

comic::EffectLines EffectLinesTool::described() const
{
    comic::EffectLines e;
    e.focus = isFocus();
    e.settings = m_settings;
    e.place = m_place;
    e.colour = m_editing ? m_colour : document() ? document()->currentColor() : 0;
    return e;
}

QVector<EffectLinesTool::Line> EffectLinesTool::lines() const
{
    if (!document())
        return {};
    return comic::effectLines(described(), document()->scene().cameraRect());
}

void EffectLinesTool::follow()
{
    if (m_writing || !document())
        return;
    const Layer *l = document()->currentLayer();
    const auto e = l ? comic::effectLinesOf(*l) : std::nullopt;
    if (!e || e->focus != isFocus() || l->isEffectivelyLocked()) {
        if (m_editing)
            stopEditing();
        return;
    }
    m_editing = l->uid;
    m_settings = e->settings;
    m_place = e->place;
    m_colour = e->colour;
    m_pending = true;
    m_dirty = false;
    emit optionsChanged();
    requestRepaint();
}

void EffectLinesTool::stopEditing()
{
    m_editing = 0;
    m_pending = false;
    m_dirty = false;
    m_drag = Drag::None;
    emit optionsChanged();
    requestRepaint();
}

void EffectLinesTool::commitChanges()
{
    if (!m_editing || !m_dirty || !document())
        return;
    m_dirty = false;
    m_writing = true;
    comic::setEffectLines(*document(), m_editing, described());
    m_writing = false;
    requestRepaint();
}

void EffectLinesTool::release()
{
    if (!m_editing)
        return;
    commitChanges();
    const Uid layer = m_editing;
    stopEditing();
    comic::releaseEffectLines(*document(), layer);
}

QVector<QPair<EffectLinesTool::Drag, QPointF>> EffectLinesTool::handles() const
{
    if (isFocus())
        return { { Drag::Centre, m_place.a },
            { Drag::RadiusX, m_place.a + QPointF(m_place.b.x(), 0) },
            { Drag::RadiusY, m_place.a + QPointF(0, m_place.b.y()) } };
    const QPointF axis = m_place.b - m_place.a;
    const double span = std::max(1e-6, std::hypot(axis.x(), axis.y()));
    const QPointF v(-axis.y() / span, axis.x() / span);
    const QPointF middle = (m_place.a + m_place.b) / 2 + v * (m_place.bend / 2);
    return { { Drag::Start, m_place.a }, { Drag::End, m_place.b },
        { Drag::Width, middle + v * m_place.halfWidth }, { Drag::Bend, middle },
        { Drag::Centre, (m_place.a + m_place.b) / 2 - (m_place.b - m_place.a) * 0.2 + v * (m_place.bend / 2 * 0.84) } };
}

EffectLinesTool::Drag EffectLinesTool::handleAt(const QPointF &stage) const
{
    Drag best = Drag::None;
    double nearest = 12 * pixel();
    for (const auto &h : handles())
        if (const double d = QLineF(h.second, stage).length(); d < nearest) {
            nearest = d;
            best = h.first;
        }
    return best;
}

void EffectLinesTool::placeFrom(const QPointF &from, const QPointF &to, Qt::KeyboardModifiers m)
{
    const QPointF d = to - from;
    if (isFocus()) {
        double rx = std::abs(d.x()), ry = std::abs(d.y());
        // A circle, unless the drag says clearly how wide and how high.
        if ((m & Qt::ShiftModifier) || std::min(rx, ry) < std::max(rx, ry) * 0.25)
            rx = ry = std::hypot(d.x(), d.y());
        m_place = { from, QPointF(rx, ry), 0 };
        return;
    }
    QPointF end = to;
    if (m & Qt::ShiftModifier) {
        QLineF l(from, to);
        l.setAngle(std::round(l.angle() / 15.0) * 15.0);
        end = l.p2();
    }
    const double height = document() ? document()->scene().height : 1080;
    // Rain falls over the whole picture.
    m_place = { from, end, height * (m_settings.rain ? 0.6 : 0.25), 0 };
}

void EffectLinesTool::activate()
{
    m_pending = false;
    m_editing = 0;
    m_drag = Drag::None;
    if (!document())
        return;
    connect(document(), &Document::currentLayerChanged, this, [this]() { follow(); });
    connect(document(), &Document::projectReplaced, this, [this]() { stopEditing(); });
    // An undo changes what the handles stand for.
    const auto again = [this](Uid layer) {
        if (layer == m_editing && m_editing && !m_writing)
            follow();
    };
    connect(document(), &Document::layerChanged, this, again);
    connect(document(), &Document::drawingChanged, this, again);
    connect(document(), &Document::layersChanged, this, [this]() {
        if (m_editing && !m_writing)
            follow();
    });
    connect(document(), &Document::currentColorChanged, this, [this](ColorId colour) {
        if (!m_editing)
            return;
        m_colour = colour;
        m_dirty = true;
        commitChanges();
    });
    follow();
}

void EffectLinesTool::deactivate()
{
    if (m_editing) {
        commitChanges();
        stopEditing();
    } else {
        apply();
    }
    if (document())
        document()->disconnect(this);
}

void EffectLinesTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton || !document())
        return;
    m_press = e.stagePos;
    m_grabbed = m_place;
    if (m_pending) {
        m_drag = handleAt(e.stagePos);
        if (m_drag != Drag::None)
            return;
        // A click elsewhere finishes them; where they cannot be drawn they wait.
        if (m_editing) {
            commitChanges();
            stopEditing();
        } else if (!apply() && m_pending) {
            return;
        }
    }
    m_drag = Drag::Place;
}

void EffectLinesTool::move(const ToolEvent &e)
{
    const QPointF delta = e.stagePos - m_press;
    switch (m_drag) {
    case Drag::None:
        return;
    case Drag::Place:
        if (!m_pending && std::hypot(delta.x(), delta.y()) < 6 * pixel())
            return;
        m_pending = true;
        placeFrom(m_press, e.stagePos, e.modifiers);
        break;
    case Drag::Centre:
        m_place.a = m_grabbed.a + delta;
        if (!isFocus())
            m_place.b = m_grabbed.b + delta;
        break;
    case Drag::RadiusX:
    case Drag::RadiusY: {
        const bool x = m_drag == Drag::RadiusX;
        const double r = std::max(4 * pixel(),
            std::abs(x ? e.stagePos.x() - m_place.a.x() : e.stagePos.y() - m_place.a.y()));
        if (e.modifiers & Qt::ShiftModifier) {
            m_place.b = QPointF(r, r);
        } else if (x) {
            m_place.b.setX(r);
        } else {
            m_place.b.setY(r);
        }
        break;
    }
    case Drag::Start:
        m_place.a = e.stagePos;
        break;
    case Drag::End:
        m_place.b = e.stagePos;
        break;
    case Drag::Width: {
        const QPointF axis = m_place.b - m_place.a;
        const double span = std::max(1e-6, std::hypot(axis.x(), axis.y()));
        const QPointF rel = e.stagePos - m_place.a;
        m_place.halfWidth = std::max(
            2 * pixel(), std::abs((axis.x() * rel.y() - axis.y() * rel.x()) / span - m_place.bend / 2));
        break;
    }
    case Drag::Bend: {
        const QPointF axis = m_place.b - m_place.a;
        const double span = std::max(1e-6, std::hypot(axis.x(), axis.y()));
        const QPointF rel = e.stagePos - m_place.a;
        m_place.bend = 2 * (axis.x() * rel.y() - axis.y() * rel.x()) / span;
        if (std::abs(m_place.bend) < 8 * pixel())
            m_place.bend = 0;
        break;
    }
    }
    m_dirty = true;
    requestRepaint();
}

void EffectLinesTool::release(const ToolEvent &e)
{
    if (m_drag == Drag::None)
        return;
    move(e);
    const bool placed = m_drag == Drag::Place && m_pending;
    m_drag = Drag::None;
    if (m_editing)
        commitChanges();
    if (placed)
        showMessage(tr("Drag the handles or the sliders. Enter draws the lines, Esc drops them."),
            5000);
    requestRepaint();
}

bool EffectLinesTool::apply()
{
    m_drag = Drag::None;
    if (!m_pending || !document())
        return false;
    if (m_editing) {
        commitChanges();
        stopEditing();
        return true;
    }
    const comic::EffectLines what = described();
    const QRectF frame = document()->scene().cameraRect();
    const QVector<QPainterPath> areas = comic::effectAreas(what, frame);
    requestRepaint();
    if (areas.isEmpty()) {
        m_pending = false;
        return false;
    }
    if (m_keepEditable && !document()->editingMask()) {
        m_pending = false;
        m_writing = true;
        const bool made = comic::addEffectLayer(*document(), what);
        m_writing = false;
        // The tool is still chosen: the new lines stay in hand.
        follow();
        return made;
    }
    DrawingEdit edit(document());
    edit.setWrapPadding(true);
    edit.setExtendOnDraw(true);
    QString error;
    if (!edit.begin(&error)) {
        showMessage(error); // Kept, so that the layer can be unlocked
        return false;
    }
    m_pending = false;
    if (edit.artMode() == ArtMode::Bitmap) {
        QVector<QPainterPath> outlines;
        outlines.reserve(areas.size());
        QRectF area;
        for (const QPainterPath &path : areas) {
            outlines.push_back(edit.stageToLocal().map(path));
            area |= outlines.last().boundingRect();
        }
        // A burst comes from far outside the picture; only the picture needs it.
        area &= edit.stageToLocal().mapRect(frame.adjusted(-64, -64, 64, 64));
        // One line at a time: a single path of all of them takes seconds to fill.
        edit.art().bitmap.ensureCovers(area.adjusted(-2, -2, 2, 2));
        const QColor paint = document()->scene().palettes.colorOf(what.colour);
        for (const QPainterPath &path : std::as_const(outlines))
            paintops::paintPathIntoBitmap(edit.art(), path, paint, edit.maskInvertsPaint());
    } else {
        comic::addEffectArt(edit.art(), what, frame, edit.stageToLocal(), edit.stageScale());
    }
    edit.touch();
    edit.commit(name());
    return true;
}

void EffectLinesTool::discard()
{
    m_pending = false;
    m_drag = Drag::None;
    requestRepaint();
}

void EffectLinesTool::cancel()
{
    // Esc leaves drawn lines as they are; only those not yet drawn go.
    if (m_editing) {
        m_drag = Drag::None;
        follow();
        return;
    }
    discard();
}

void EffectLinesTool::shuffle()
{
    ++m_settings.seed;
    m_dirty = true;
    commitChanges();
    requestRepaint();
}

bool EffectLinesTool::wantsKey(const QKeyEvent *e) const
{
    // Undo takes back the lines still being set up, not the stroke before them.
    // Drawn lines that are being adjusted leave Undo to the document.
    return m_pending
        && (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter || e->key() == Qt::Key_Escape
            || (!m_editing && e->matches(QKeySequence::Undo)));
}

bool EffectLinesTool::keyPress(QKeyEvent *e)
{
    if (!wantsKey(e))
        return false;
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter)
        apply();
    else if (m_editing)
        stopEditing();
    else
        discard();
    return true;
}

void EffectLinesTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!m_pending || !document())
        return;
    // Drawn lines only need a preview while they are being changed.
    if (!m_editing || m_dirty) {
        const comic::EffectLines what = described();
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setTransform(view.stageToView(), true);
        p.setPen(Qt::NoPen);
        p.setBrush(document()->scene().palettes.colorOf(what.colour));
        if (what.focus && what.settings.flash)
            p.setClipRect(document()->scene().cameraRect());
        for (const QPainterPath &path : comic::effectAreas(what, document()->scene().cameraRect()))
            p.drawPath(path);
        p.restore();
    }

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const ThemeColors &t = Theme::colors();
    const QTransform toView = view.stageToView();
    // The area the handles change, so that it can be seen.
    QPainterPath area;
    if (isFocus()) {
        if (m_settings.box)
            area.addRect(QRectF(m_place.a - m_place.b, m_place.a + m_place.b));
        else
            area.addEllipse(m_place.a, m_place.b.x(), m_place.b.y());
    } else {
        const auto h = handles();
        const QPointF half = h[2].second - h[3].second;
        const QPointF pull = h[3].second * 2 - (m_place.a + m_place.b) / 2;
        area.moveTo(m_place.a + half);
        area.quadTo(pull + half, m_place.b + half);
        area.lineTo(m_place.b - half);
        area.quadTo(pull - half, m_place.a - half);
        area.closeSubpath();
    }
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(t.accent, 1.2, Qt::DashLine));
    p.drawPath(toView.map(area));
    p.setPen(QPen(Qt::white, 1.5));
    p.setBrush(t.accent);
    for (const auto &h : handles())
        p.drawEllipse(toView.map(h.second), 6, 6);
    p.restore();
}

QWidget *EffectLinesTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    const auto changed = [this]() {
        m_dirty = true;
        requestRepaint();
    };
    const auto settle = [this, changed]() {
        changed();
        commitChanges();
    };
    const auto slider = [this, f, changed](const QString &label, double min, double max, double value,
                            int decimals, const QString &suffix, const std::function<void(double)> &set) {
        SliderSpin *s = f->addSlider(label, min, max, value, decimals,
            [set, changed](double v) {
                set(v);
                changed();
            },
            suffix);
        connect(s, &kit::SliderBar::editingFinished, this, [this]() { commitChanges(); });
    };
    if (isFocus()) {
        f->addButtonRow(tr("Style"), { tr("Lines"), tr("Flash") }, m_settings.flash ? 1 : 0,
            [this, settle](int i) {
                m_settings.flash = i == 1;
                settle();
            });
        f->addButtonRow(tr("Clear area"), { tr("Round"), tr("Box") }, m_settings.box ? 1 : 0,
            [this, settle](int i) {
                m_settings.box = i == 1;
                settle();
            });
    } else {
        f->addButtonRow(tr("Style"), { tr("Speed"), tr("Rain") }, m_settings.rain ? 1 : 0,
            [this, settle](int i) {
                m_settings.rain = i == 1;
                if (m_settings.rain && m_pending && document())
                    m_place.halfWidth = document()->scene().height * 0.6;
                settle();
            });
    }
    slider(tr("Density"), 5, isFocus() ? 600 : 300, m_settings.count, 0, tr(" lines"),
        [this](double v) { m_settings.count = int(v); });
    slider(tr("Length"), 5, 100, m_settings.length * 100, 0, tr(" %"),
        [this](double v) { m_settings.length = v / 100.0; });
    slider(tr("Variation"), 0, 100, m_settings.variation * 100, 0, tr(" %"),
        [this](double v) { m_settings.variation = v / 100.0; });
    slider(tr("Thickness"), 0.5, brushSizeMaximum(), m_settings.thickness, 1, tr(" px"),
        [this](double v) { m_settings.thickness = v; });
    slider(tr("Pointed ends"), 0, 100, m_settings.taper * 100, 0, tr(" %"),
        [this](double v) { m_settings.taper = v / 100.0; });
    slider(tr("Lines in a bundle"), 1, 12, m_settings.bundle, 0, QString(),
        [this](double v) { m_settings.bundle = int(v); });
    if (!isFocus())
        slider(tr("Clear centre"), 0, 90, m_settings.gap * 100, 0, tr(" %"),
            [this](double v) { m_settings.gap = v / 100.0; });
    auto *again = new QPushButton(tr("Shuffle"));
    again->setToolTip(tr("Another arrangement with the same settings"));
    connect(again, &QPushButton::clicked, this, [this]() { shuffle(); });
    f->addFullWidthWidget(again);
    f->addCheck(tr("Stay adjustable"), m_keepEditable, [this](bool on) { m_keepEditable = on; },
        tr("On a layer of their own that this tool can change again"));
    if (m_editing) {
        auto *fix = new QPushButton(tr("Turn into ordinary lines"));
        connect(fix, &QPushButton::clicked, this, [this]() { release(); });
        f->addFullWidthWidget(fix);
    }
    f->addNote(isFocus()
            ? tr("Drag from the centre outwards. The handles move and size the clear area. "
                 "Enter draws the lines, Esc drops them.")
            : tr("Drag in the direction of movement. The handles move the band, set its width and "
                 "bend it. Enter draws the lines, Esc drops them."));
    f->addStretch();
    return f;
}

QWidget *EffectLinesTool::createOptionsBar(QWidget *parent)
{
    QHBoxLayout *h = nullptr;
    QWidget *w = bar::row(parent, &h);
    auto *count = new BarSlider(tr("Density"), 5, isFocus() ? 600 : 300, m_settings.count, 0,
        QString(), 1.0, w);
    connect(count, &BarSlider::valueChanged, this, [this](double v) {
        m_settings.count = int(v);
        m_dirty = true;
        m_settle.start();
        requestRepaint();
    });
    h->addWidget(count);
    auto *length = new BarSlider(tr("Length"), 5, 100, m_settings.length * 100, 0, tr(" %"), 1.0, w);
    connect(length, &BarSlider::valueChanged, this, [this](double v) {
        m_settings.length = v / 100.0;
        m_dirty = true;
        m_settle.start();
        requestRepaint();
    });
    h->addWidget(length);
    return w;
}

void EffectLinesTool::saveSettings(QSettings &s) const
{
    s.setValue("count", m_settings.count);
    s.setValue("length", m_settings.length);
    s.setValue("variation", m_settings.variation);
    s.setValue("thickness", m_settings.thickness);
    s.setValue("gap", m_settings.gap);
    s.setValue("taper", m_settings.taper);
    s.setValue("bundle", m_settings.bundle);
    s.setValue("box", m_settings.box);
    s.setValue("flash", m_settings.flash);
    s.setValue("rain", m_settings.rain);
    s.setValue("editable", m_keepEditable);
}

void EffectLinesTool::loadSettings(QSettings &s)
{
    m_settings.count = std::clamp(s.value("count", m_settings.count).toInt(), 5, 600);
    m_settings.length = std::clamp(s.value("length", m_settings.length).toDouble(), 0.05, 1.0);
    m_settings.variation = std::clamp(s.value("variation", m_settings.variation).toDouble(), 0.0, 1.0);
    m_settings.thickness = std::clamp(s.value("thickness", m_settings.thickness).toDouble(), 0.5, 60.0);
    m_settings.gap = std::clamp(s.value("gap", m_settings.gap).toDouble(), 0.0, 0.9);
    m_settings.taper = std::clamp(s.value("taper", 1.0).toDouble(), 0.0, 1.0);
    m_settings.bundle = std::clamp(s.value("bundle", 1).toInt(), 1, 12);
    m_settings.box = s.value("box", false).toBool();
    m_settings.flash = s.value("flash", false).toBool();
    m_settings.rain = s.value("rain", false).toBool();
    m_keepEditable = s.value("editable", true).toBool();
}

} // namespace wp
