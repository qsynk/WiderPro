#include "tools/inbetween/InbetweenTool.h"

#include "app/CommandRegistry.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "tools/ToolManager.h"
#include "tools/ToolRegistry.h"
#include "widgets/OptionsForm.h"

#include <QKeyEvent>
#include <QPainter>
#include <QPushButton>
#include <QSettings>

#include <algorithm>
#include <cmath>

namespace wp {

WP_REGISTER_TOOL(InbetweenTool)

namespace {

    constexpr double kReach = 12; // View pixels

    QString keysName(Uid layer, const inbetween::Keys &k)
    {
        return QStringLiteral("%1/%2/%3").arg(layer).arg(k.from, k.to);
    }

} // namespace

InbetweenTool::Keys InbetweenTool::here() const
{
    Keys out;
    if (!document())
        return out;
    const Layer *l = document()->currentLayer();
    if (!l || !l->isDrawingLayer())
        return out;
    out.layer = l;
    out.keys = inbetween::keysAt(*l, document()->currentFrame());
    if (out.keys.valid()) {
        out.a = l->findDrawing(out.keys.from);
        out.b = l->findDrawing(out.keys.to);
    }
    return out;
}

QVector<geom::ShapePair> InbetweenTool::pairs() const
{
    const Keys k = here();
    if (!k)
        return {};
    const bool mine = m_of == keysName(k.layer->uid, k.keys);
    return geom::pairShapes(*k.a, *k.b, mine ? m_options.pairs : QVector<geom::ShapePair>());
}

void InbetweenTool::activate()
{
    if (!document() || m_connected)
        return;
    m_connected = true;
    const auto repaint = [this] {
        m_chosen.reset();
        requestRepaint();
    };
    connect(document(), &Document::currentFrameChanged, this, repaint);
    connect(document(), &Document::currentLayerChanged, this, repaint);
    connect(document(), &Document::drawingChanged, this, repaint);
    connect(document(), &Document::exposureChanged, this, repaint);
    connect(document(), &Document::documentReset, this, repaint);
    requestRepaint();
}

void InbetweenTool::deactivate()
{
    m_chosen.reset();
    if (m_connected && document())
        document()->disconnect(this);
    m_connected = false;
}

void InbetweenTool::cancel()
{
    m_chosen.reset();
    requestRepaint();
}

void InbetweenTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton)
        return;
    const Keys k = here();
    if (!k) {
        showMessage(tr("Stand on the first of two key drawings."), 4000);
        return;
    }
    const double reach = kReach / (canvas() ? canvas()->viewScale() : 1.0);
    // The nearest line of one key drawing to the pen.
    const auto nearest = [&](const Drawing &d, int frame) {
        const QTransform world = k.layer->worldTransform(frame);
        std::optional<geom::ShapeRef> found;
        double best = reach;
        for (const geom::ShapeRef &ref : geom::shapesOf(d)) {
            const QPolygonF line = world.map(geom::shapeSamples(d, ref, 64));
            for (const QPointF &p : line) {
                const double away = std::hypot(p.x() - e.stagePos.x(), p.y() - e.stagePos.y());
                if (away <= best) {
                    best = away;
                    found = ref;
                }
            }
        }
        return found;
    };
    const auto first = nearest(*k.a, k.keys.start);
    const auto second = nearest(*k.b, k.keys.end);
    if (m_chosen && second && second->fill == m_chosen->fill && second->art == m_chosen->art) {
        const QString name = keysName(k.layer->uid, k.keys);
        if (m_of != name)
            m_options.pairs.clear();
        m_of = name;
        m_options.pairs.removeIf([&](const geom::ShapePair &p) { return p.from == *m_chosen || p.to == *second; });
        m_options.pairs << geom::ShapePair { *m_chosen, *second };
        m_chosen.reset();
    } else {
        m_chosen = first;
    }
    requestRepaint();
}

bool InbetweenTool::wantsKey(const QKeyEvent *e) const
{
    return e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter || (m_chosen && e->key() == Qt::Key_Escape);
}

bool InbetweenTool::keyPress(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
        make();
        return true;
    }
    if (e->key() == Qt::Key_Escape && m_chosen) {
        cancel();
        return true;
    }
    return false;
}

void InbetweenTool::make()
{
    if (!document())
        return;
    const Keys k = here();
    inbetween::Options options = m_options;
    if (!k || m_of != keysName(k.layer->uid, k.keys))
        options.pairs.clear();
    QString why;
    const int made = inbetween::make(
        *document(), document()->currentLayerUid(), document()->currentFrame(), options, &why);
    showMessage(made ? tr("%n in-betweens made.", nullptr, made) : why, 4000);
}

void InbetweenTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    const Keys k = here();
    if (!k)
        return;
    const QColor red(215, 60, 60), blue(50, 100, 220);
    const auto inView = [&](const Drawing &d, const geom::ShapeRef &ref, int frame) {
        return view.stageToView().map(k.layer->worldTransform(frame).map(geom::shapeSamples(d, ref, 64)));
    };
    p.setRenderHint(QPainter::Antialiasing, true);
    const auto draw = [&](const Drawing &d, int frame, const QColor &colour) {
        for (const geom::ShapeRef &ref : geom::shapesOf(d)) {
            QPolygonF line = inView(d, ref, frame);
            if (ref.fill && !line.isEmpty())
                line << line.first();
            const bool chosen = m_chosen && colour == red && *m_chosen == ref;
            p.setPen(QPen(colour, chosen ? 4 : 1.5));
            p.drawPolyline(line);
        }
    };
    draw(*k.a, k.keys.start, red);
    draw(*k.b, k.keys.end, blue);
    const QVector<geom::ShapePair> all = pairs();
    int number = 0;
    for (const geom::ShapePair &pair : all) {
        const QPolygonF from = inView(*k.a, pair.from, k.keys.start);
        const QPolygonF to = inView(*k.b, pair.to, k.keys.end);
        if (from.isEmpty() || to.isEmpty())
            continue;
        const QPointF u = from[from.size() / 2], v = to[to.size() / 2];
        p.setPen(QPen(QColor(120, 120, 130), 1, Qt::DashLine));
        p.drawLine(u, v);
        const QString text = QString::number(++number);
        for (const auto &[at, colour] : { std::pair { u, red }, std::pair { v, blue } }) {
            p.setPen(Qt::NoPen);
            p.setBrush(colour);
            p.drawEllipse(at, 8, 8);
            p.setPen(Qt::white);
            p.drawText(QRectF(at - QPointF(10, 8), QSizeF(20, 16)), Qt::AlignCenter, text);
        }
        p.setBrush(Qt::NoBrush);
    }
}

QWidget *InbetweenTool::createOptionsWidget(QWidget *parent)
{
    auto *form = new OptionsForm(parent);
    form->addButtonRow(tr("Each drawing"), { tr("1 frame"), tr("2 frames"), tr("3 frames") },
        m_options.step - 1, [this](int i) {
            m_options.step = i + 1;
            emit optionsChanged();
        });
    form->addCombo(tr("Speed"), { tr("Even"), tr("Slows down"), tr("Speeds up"), tr("Both") },
        int(m_options.ease), [this](int i) { m_options.ease = geom::Ease(i); });
    auto *button = new QPushButton(tr("Make In-betweens"), form);
    connect(button, &QPushButton::clicked, this, &InbetweenTool::make);
    form->addFullWidthWidget(button);
    form->addNote(tr("To correct a pair, click a red line and then the blue one it belongs to."));
    return form;
}

void InbetweenTool::saveSettings(QSettings &s) const
{
    s.setValue(QStringLiteral("step"), m_options.step);
    s.setValue(QStringLiteral("ease"), int(m_options.ease));
}

void InbetweenTool::loadSettings(QSettings &s)
{
    m_options.step = std::clamp(s.value(QStringLiteral("step"), 2).toInt(), 1, 3);
    m_options.ease = geom::Ease(std::clamp(s.value(QStringLiteral("ease"), 0).toInt(), 0, 3));
}

WP_REGISTER_COMMAND({ "anim.inbetweens", QT_TRANSLATE_NOOP("wp::Commands", "Shape In-betweens"),
    "Animation", 320, {},
    [](const AppContext &c) {
        if (c.tools)
            c.tools->setCurrentTool(QStringLiteral("inbetween"));
    },
    [](const AppContext &c) { return c.tools && c.doc && c.doc->currentLayer() && c.doc->currentLayer()->isDrawingLayer(); },
    {}, "tools/inbetween" })

} // namespace wp
