#include "tools/select/MagneticLassoTool.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "geom/LiveWire.h"
#include "tools/ToolRegistry.h"
#include "widgets/OptionsForm.h"

#include <QKeyEvent>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace wp {

WP_REGISTER_TOOL(MagneticLassoTool)

namespace {
    // A live piece longer than this (screen pixels) is partly kept, so that it
    // stays where it was seen and the search stays small.
    constexpr double kLivePiece = 140;
    constexpr double kKeepBack = 60;
}

double MagneticLassoTool::viewScale() const
{
    return canvas() ? std::max(1e-6, canvas()->viewScale()) : 1.0;
}

QPoint MagneticLassoTool::pixelOf(const QPointF &stage) const
{
    const QPointF p = stage - m_origin;
    return QPoint(std::clamp(int(std::floor(p.x())), 0, m_image.width() - 1),
        std::clamp(int(std::floor(p.y())), 0, m_image.height() - 1));
}

QPointF MagneticLassoTool::stageOf(const QPoint &pixel) const
{
    return m_origin + QPointF(pixel) + QPointF(0.5, 0.5);
}

void MagneticLassoTool::start(const ToolEvent &e)
{
    const QRectF area = selops::workArea(document()->scene());
    m_image = selops::renderRefer(*document(), m_settings.refer, area);
    if (m_image.isNull())
        return;
    m_image = m_image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    m_origin = selops::areaOrigin(area);
    m_op = selops::opFromModifiers(e.modifiers);
    const int reach = std::clamp(int(std::lround(m_settings.reach / viewScale())), 1, 40);
    m_fixed = { stageOf(livewire::nearestEdge(m_image, pixelOf(e.stagePos), reach)) };
    m_marks = { 1 };
    m_live.clear();
}

void MagneticLassoTool::follow(const QPointF &stage)
{
    if (!isTracing())
        return;
    const int reach = std::clamp(int(std::lround(m_settings.reach / viewScale())), 1, 40);
    const QPoint from = pixelOf(m_fixed.last());
    const QPoint to = livewire::nearestEdge(m_image, pixelOf(stage), reach);
    const QVector<QPoint> way = livewire::path(m_image, from, to);
    m_live.clear();
    for (int i = 1; i < way.size(); ++i)
        m_live << stageOf(way[i]);

    const int most = std::clamp(int(kLivePiece / viewScale()), 40, 300);
    const int back = std::clamp(int(kKeepBack / viewScale()), 20, 120);
    if (m_live.size() > most) {
        const int keep = int(m_live.size()) - back;
        m_fixed += m_live.mid(0, keep);
        m_live = m_live.mid(keep);
        m_marks << int(m_fixed.size());
    }
    requestRepaint();
}

void MagneticLassoTool::fix()
{
    if (m_live.isEmpty())
        return;
    m_fixed += m_live;
    m_live.clear();
    m_marks << int(m_fixed.size());
}

void MagneticLassoTool::finish()
{
    fix();
    // Back to the start along the edge, if that is near enough to search.
    if (m_fixed.size() > 2) {
        const QVector<QPoint> way
            = livewire::path(m_image, pixelOf(m_fixed.last()), pixelOf(m_fixed.first()));
        for (int i = 1; i + 1 < way.size(); ++i)
            m_fixed << stageOf(way[i]);
    }
    const QPolygonF shape = m_fixed;
    const SelectionMask::Op op = m_op;
    cancel();
    const QRectF bounds = shape.boundingRect();
    if (!document() || shape.size() < 3 || bounds.width() < 2 || bounds.height() < 2)
        return;
    QPainterPath path;
    path.addPolygon(shape);
    path.closeSubpath();
    path.setFillRule(Qt::WindingFill);
    const SelectionMask mask = SelectionMask::fromPath(path, m_settings.antialias);
    document()->setSelection(document()->selection().combine(mask, op), tr("Magnetic Lasso"));
}

void MagneticLassoTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton || !document())
        return;
    m_down = true;
    m_dragged = false;
    m_pressView = e.viewPos;
    m_first = !isTracing();
    if (m_first) {
        start(e);
    } else {
        // A click at the start closes it.
        const QPointF at = canvas() ? canvas()->stageToView().map(m_fixed.first()) : m_fixed.first();
        if (QLineF(at, e.viewPos).length() < 9 && m_fixed.size() > 2) {
            m_down = false;
            finish();
            return;
        }
        follow(e.stagePos);
        fix();
    }
    requestRepaint();
}

void MagneticLassoTool::move(const ToolEvent &e)
{
    if (!m_down)
        return;
    if (QLineF(m_pressView, e.viewPos).length() > 6)
        m_dragged = true;
    follow(e.stagePos);
}

void MagneticLassoTool::hover(const ToolEvent &e)
{
    follow(e.stagePos);
}

void MagneticLassoTool::release(const ToolEvent &e)
{
    if (!m_down)
        return;
    m_down = false;
    // Traced in one go: letting go closes it. Clicks go on point by point.
    if (m_dragged) {
        follow(e.stagePos);
        finish();
    }
}

void MagneticLassoTool::doubleClick(const ToolEvent &)
{
    if (isTracing())
        finish();
}

bool MagneticLassoTool::wantsKey(const QKeyEvent *e) const
{
    const int k = e->key();
    return isTracing()
        && (k == Qt::Key_Return || k == Qt::Key_Enter || k == Qt::Key_Escape
            || k == Qt::Key_Backspace || k == Qt::Key_Delete);
}

bool MagneticLassoTool::keyPress(QKeyEvent *e)
{
    if (!wantsKey(e))
        return false;
    switch (e->key()) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        finish();
        break;
    case Qt::Key_Escape:
        cancel();
        break;
    default:
        // The last point goes again.
        m_live.clear();
        if (m_marks.size() < 2) {
            cancel();
        } else {
            m_marks.removeLast();
            m_fixed.resize(m_marks.last());
        }
        requestRepaint();
    }
    return true;
}

void MagneticLassoTool::cancel()
{
    m_fixed.clear();
    m_live.clear();
    m_marks.clear();
    m_down = false;
    m_image = QImage();
    requestRepaint();
}

void MagneticLassoTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!isTracing())
        return;
    const QTransform s2v = view.stageToView();
    const QPolygonF shape = s2v.map(outline());
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    // Dark under light, so that it shows on any art.
    p.setPen(QPen(QColor(0, 0, 0, 160), 3.0));
    p.drawPolyline(shape);
    p.setPen(QPen(Theme::colors().accent, 1.4));
    p.drawPolyline(shape);
    const QPointF first = s2v.map(m_fixed.first());
    p.setBrush(Theme::colors().accent);
    p.setPen(QPen(Qt::white, 1.0));
    p.drawEllipse(first, 4.5, 4.5);
    p.restore();
}

QWidget *MagneticLassoTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    f->addSlider(tr("Edge reach"), 2, 40, m_settings.reach, 0,
        [this](double v) { m_settings.reach = v; }, tr(" px"));
    f->addButtonRow(tr("Looks at"), { tr("All layers"), tr("This layer") },
        m_settings.refer == selops::Refer::Editing ? 1 : 0, [this](int i) {
            m_settings.refer = i ? selops::Refer::Editing : selops::Refer::AllVisible;
        });
    f->addCheck(tr("Smooth edge"), m_settings.antialias,
        [this](bool v) { m_settings.antialias = v; });
    f->addNote(tr("Drag round the shape and let go. Or click, move and click: double-click or "
                  "Return closes it, Backspace takes the last point back."));
    f->addStretch();
    return f;
}

void MagneticLassoTool::saveSettings(QSettings &s) const
{
    s.setValue("reach", m_settings.reach);
    s.setValue("refer", int(m_settings.refer));
    s.setValue("antialias", m_settings.antialias);
}

void MagneticLassoTool::loadSettings(QSettings &s)
{
    m_settings.reach = std::clamp(s.value("reach", m_settings.reach).toDouble(), 2.0, 40.0);
    m_settings.refer = s.value("refer", int(m_settings.refer)).toInt() == int(selops::Refer::Editing)
        ? selops::Refer::Editing
        : selops::Refer::AllVisible;
    m_settings.antialias = s.value("antialias", m_settings.antialias).toBool();
}

} // namespace wp
