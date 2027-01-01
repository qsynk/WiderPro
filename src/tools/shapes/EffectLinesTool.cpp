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
#include <QPolygonF>
#include <QPushButton>
#include <QSettings>

#include <algorithm>
#include <cmath>
#include <random>

namespace wp {

WP_REGISTER_TOOL(FocusLinesTool)
WP_REGISTER_TOOL(SpeedLinesTool)

namespace {

constexpr double kPi = 3.14159265358979323846;

constexpr int kParts = 8;

// Tapered to a point at `to`; speed lines also start at a point.
double pressureAt(double t, bool bothEnds)
{
    return bothEnds ? std::sin(kPi * std::pow(t, 0.75)) : 1.0 - t;
}

// The area one line covers. The lines are straight, so this is exact and far
// cheaper than the outline of a free stroke: the preview redraws all of them at
// every movement of a handle.
QPainterPath linePath(const EffectLinesTool::Line &l, bool bothEnds)
{
    const QPointF d = l.to - l.from;
    const double length = std::hypot(d.x(), d.y());
    QPainterPath out;
    out.setFillRule(Qt::WindingFill);
    if (length <= 0)
        return out;
    const QPointF side = QPointF(-d.y(), d.x()) / length * (l.width / 2);
    QPolygonF shape(2 * (kParts + 1));
    for (int i = 0; i <= kParts; ++i) {
        const double t = double(i) / kParts;
        const QPointF at = l.from + d * t, half = side * pressureAt(t, bothEnds);
        shape[i] = at + half;
        shape[2 * kParts + 1 - i] = at - half;
    }
    out.addPolygon(shape);
    return out;
}

VectorStroke lineStroke(const EffectLinesTool::Line &l, bool bothEnds, ColorId color,
    const QTransform &toLocal, double scale)
{
    VectorStroke s;
    s.uid = newUid();
    s.type = StrokeType::Brush;
    s.color = color;
    s.width = float(l.width / scale);
    s.minWidth = 0;
    s.smooth = false;
    for (int i = 0; i <= kParts; ++i) {
        const double t = double(i) / kParts;
        StrokePoint p;
        p.pos = toLocal.map(l.from + (l.to - l.from) * t);
        p.pressure = float(pressureAt(t, bothEnds));
        s.points.push_back(p);
    }
    return s;
}

} // namespace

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

QVector<EffectLinesTool::Line> EffectLinesTool::lines() const
{
    QVector<Line> out;
    if (!document())
        return out;
    std::mt19937 rng(m_settings.seed);
    // The standard generator is the same everywhere; its distributions are not.
    const auto random = [&rng]() { return rng() / 4294967296.0; };
    const int n = std::clamp(m_settings.count, 1, 2000);
    const double vary = std::clamp(m_settings.variation, 0.0, 1.0);
    const double length = std::clamp(m_settings.length, 0.02, 1.0);

    if (isFocus()) {
        // The lines come from beyond the farthest corner of the frame.
        const QRectF frame = document()->scene().cameraRect();
        double reach = 0;
        for (const QPointF &c : { frame.topLeft(), frame.topRight(), frame.bottomLeft(),
                 frame.bottomRight() })
            reach = std::max(reach, QLineF(m_place.a, c).length());
        const double rx = std::max(1.0, m_place.b.x()), ry = std::max(1.0, m_place.b.y());
        reach = std::max(reach, std::max(rx, ry) * 1.2) * 1.02;
        for (int i = 0; i < n; ++i) {
            const double angle = 2 * kPi * (i + (random() - 0.5) * (0.4 + vary)) / n;
            const QPointF dir(std::cos(angle), std::sin(angle));
            // Where the clear ellipse is crossed in this direction.
            const double inner = 1.0 / std::hypot(dir.x() / rx, dir.y() / ry);
            const double room = std::max(0.0, reach - inner);
            const double tip = inner + room * ((1 - length) + vary * 0.35 * random() * length);
            Line l;
            l.from = m_place.a + dir * reach;
            l.to = m_place.a + dir * std::min(tip, reach - 1);
            l.width = m_settings.thickness * (1 - vary * 0.8 * random());
            out.push_back(l);
        }
        return out;
    }

    const QPointF axis = m_place.b - m_place.a;
    const double span = std::hypot(axis.x(), axis.y());
    if (span < 1)
        return out;
    const QPointF u = axis / span, v(-u.y(), u.x());
    const double gap = std::clamp(m_settings.gap, 0.0, 0.95);
    for (int i = 0; i < n; ++i) {
        // Evenly spread across the band, then shaken.
        double across = 2 * (i + 0.5 + (random() - 0.5) * (0.5 + vary)) / n - 1;
        across = std::clamp(across, -1.0, 1.0);
        if (gap > 0)
            across = std::copysign(gap + std::abs(across) * (1 - gap), across);
        const double len = span * length * (1 - vary * 0.75 * random());
        const double start = (span - len) * random();
        Line l;
        l.from = m_place.a + u * start + v * (across * m_place.halfWidth);
        l.to = l.from + u * len;
        l.width = m_settings.thickness * (1 - vary * 0.75 * random());
        out.push_back(l);
    }
    return out;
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
    return { { Drag::Start, m_place.a }, { Drag::End, m_place.b },
        { Drag::Width, (m_place.a + m_place.b) / 2 + v * m_place.halfWidth },
        { Drag::Centre, (m_place.a + m_place.b) / 2 } };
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
    m_place = { from, end, height * 0.25 };
}

void EffectLinesTool::activate()
{
    m_pending = false;
    m_drag = Drag::None;
}

void EffectLinesTool::deactivate()
{
    apply();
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
        if (!apply() && m_pending)
            return;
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
        m_place.halfWidth = std::max(2 * pixel(), std::abs(axis.x() * rel.y() - axis.y() * rel.x()) / span);
        break;
    }
    }
    requestRepaint();
}

void EffectLinesTool::release(const ToolEvent &e)
{
    if (m_drag == Drag::None)
        return;
    move(e);
    const bool placed = m_drag == Drag::Place && m_pending;
    m_drag = Drag::None;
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
    const QVector<Line> all = lines();
    requestRepaint();
    if (all.isEmpty()) {
        m_pending = false;
        return false;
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
    const double scale = std::max(1e-6, edit.stageScale());
    const ColorId color = document()->currentColor();
    QVector<VectorStroke> strokes;
    strokes.reserve(all.size());
    for (const Line &l : all)
        strokes.push_back(lineStroke(l, !isFocus(), color, edit.stageToLocal(), scale));
    if (edit.artMode() == ArtMode::Bitmap) {
        QVector<QPainterPath> outlines;
        outlines.reserve(all.size());
        QRectF area;
        for (const Line &l : all) {
            outlines.push_back(edit.stageToLocal().map(linePath(l, !isFocus())));
            area |= outlines.last().boundingRect();
        }
        // One line at a time: a single path of all of them takes seconds to fill.
        edit.art().bitmap.ensureCovers(area.adjusted(-2, -2, 2, 2));
        const QColor paint = document()->scene().palettes.colorOf(color);
        for (const QPainterPath &path : std::as_const(outlines))
            paintops::paintPathIntoBitmap(edit.art(), path, paint, edit.maskInvertsPaint());
    } else {
        edit.art().strokes += strokes;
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
    discard();
}

void EffectLinesTool::shuffle()
{
    ++m_settings.seed;
    requestRepaint();
}

bool EffectLinesTool::wantsKey(const QKeyEvent *e) const
{
    // Undo takes back the lines still being set up, not the stroke before them.
    return m_pending
        && (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter || e->key() == Qt::Key_Escape
            || e->matches(QKeySequence::Undo));
}

bool EffectLinesTool::keyPress(QKeyEvent *e)
{
    if (!wantsKey(e))
        return false;
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter)
        apply();
    else
        discard();
    return true;
}

void EffectLinesTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!m_pending || !document())
        return;
    const QColor colour = document()->scene().palettes.colorOf(document()->currentColor());
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setTransform(view.stageToView(), true);
    p.setPen(Qt::NoPen);
    p.setBrush(colour);
    for (const Line &l : lines())
        p.drawPath(linePath(l, !isFocus()));
    p.restore();

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const ThemeColors &t = Theme::colors();
    const QTransform toView = view.stageToView();
    // The area the handles change, so that it can be seen.
    QPainterPath area;
    if (isFocus()) {
        area.addEllipse(m_place.a, m_place.b.x(), m_place.b.y());
    } else {
        const auto h = handles();
        const QPointF half = h[2].second - h[3].second;
        area.moveTo(m_place.a + half);
        area.lineTo(m_place.b + half);
        area.lineTo(m_place.b - half);
        area.lineTo(m_place.a - half);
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
    const auto changed = [this]() { requestRepaint(); };
    f->addSlider(
        tr("Density"), 5, isFocus() ? 600 : 300, m_settings.count, 0,
        [this, changed](double v) {
            m_settings.count = int(v);
            changed();
        },
        tr(" lines"));
    f->addSlider(
        tr("Length"), 5, 100, m_settings.length * 100, 0,
        [this, changed](double v) {
            m_settings.length = v / 100.0;
            changed();
        },
        tr(" %"));
    f->addSlider(
        tr("Variation"), 0, 100, m_settings.variation * 100, 0,
        [this, changed](double v) {
            m_settings.variation = v / 100.0;
            changed();
        },
        tr(" %"));
    f->addSlider(
        tr("Thickness"), 0.5, brushSizeMaximum(), m_settings.thickness, 1,
        [this, changed](double v) {
            m_settings.thickness = v;
            changed();
        },
        tr(" px"));
    if (!isFocus())
        f->addSlider(
            tr("Clear centre"), 0, 90, m_settings.gap * 100, 0,
            [this, changed](double v) {
                m_settings.gap = v / 100.0;
                changed();
            },
            tr(" %"));
    auto *again = new QPushButton(tr("Shuffle"));
    again->setToolTip(tr("Another arrangement with the same settings"));
    connect(again, &QPushButton::clicked, this, [this]() { shuffle(); });
    f->addFullWidthWidget(again);
    f->addNote(isFocus()
            ? tr("Drag from the centre outwards. The handles move and size the clear area. "
                 "Enter draws the lines, Esc drops them.")
            : tr("Drag in the direction of movement. The handles move the band and set its "
                 "width. Enter draws the lines, Esc drops them."));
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
        requestRepaint();
    });
    h->addWidget(count);
    auto *length = new BarSlider(tr("Length"), 5, 100, m_settings.length * 100, 0, tr(" %"), 1.0, w);
    connect(length, &BarSlider::valueChanged, this, [this](double v) {
        m_settings.length = v / 100.0;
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
}

void EffectLinesTool::loadSettings(QSettings &s)
{
    m_settings.count = std::clamp(s.value("count", m_settings.count).toInt(), 5, 600);
    m_settings.length = std::clamp(s.value("length", m_settings.length).toDouble(), 0.05, 1.0);
    m_settings.variation = std::clamp(s.value("variation", m_settings.variation).toDouble(), 0.0, 1.0);
    m_settings.thickness = std::clamp(s.value("thickness", m_settings.thickness).toDouble(), 0.5, 60.0);
    m_settings.gap = std::clamp(s.value("gap", m_settings.gap).toDouble(), 0.0, 0.9);
}

} // namespace wp
