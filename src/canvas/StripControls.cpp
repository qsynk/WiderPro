#include "canvas/StripControls.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "widgets/kit/Kit.h"

#include <QPainter>

#include <algorithm>

namespace wp {

const pages::Place *StripControls::current() const
{
    if (!m_places)
        return nullptr;
    for (const pages::Place &p : *m_places)
        if (p.current)
            return &p;
    return nullptr;
}

std::pair<double, double> StripControls::extent() const
{
    return { m_view->mapToView(m_places->first().rect.topLeft()).y(),
        m_view->mapToView(m_places->last().rect.bottomLeft()).y() };
}

QRectF StripControls::grip() const
{
    const pages::Place *page = current();
    if (!page || m_view->rotation() != 0)
        return {};
    const QRectF r = m_view->stageToView().mapRect(page->rect);
    const QSizeF size(kit::px(52), kit::px(20));
    // Beside the page where there is room, so that it hides no drawing.
    double x = r.right() + kit::px(4);
    if (x + size.width() > m_view->width() - kit::px(20))
        x = std::min(r.right(), m_view->width() - double(kit::px(20))) - size.width() - kit::px(6);
    return QRectF(QPointF(x, r.bottom() - size.height() / 2), size);
}

QRectF StripControls::bar() const
{
    if (!m_places || m_places->isEmpty())
        return {};
    const double w = kit::px(12);
    // Clear of the pill in the lower corner.
    return QRectF(m_view->width() - w - 3, 6, w, std::max(40.0, m_view->height() - 6.0 - kit::px(52)));
}

QRectF StripControls::thumb() const
{
    const QRectF track = bar();
    if (track.isEmpty())
        return {};
    const auto [top, bottom] = extent();
    // The range: the strip, and what lies in view beyond its ends.
    const double from = std::min(top, 0.0), to = std::max(bottom, double(m_view->height()));
    const double k = track.height() / (to - from);
    const double h = std::max(double(kit::px(24)), m_view->height() * k);
    const double y = std::min(track.bottom() - h, track.top() - from * k);
    return QRectF(track.left(), std::max(track.top(), y), track.width(), h);
}

bool StripControls::isOver(const QPointF &pos) const
{
    return grip().contains(pos) || bar().contains(pos);
}

bool StripControls::press(const QPointF &pos)
{
    if (const QRectF g = grip(); g.contains(pos)) {
        m_drag = Drag::Grip;
        const QRectF page = m_view->stageToView().mapRect(current()->rect);
        m_grab = pos.y() - page.bottom();
        m_height = m_view->document()->scene().height;
        m_view->update();
        return true;
    }
    if (bar().contains(pos)) {
        const QRectF t = thumb();
        m_drag = Drag::Thumb;
        // On the thumb it is held there; beside it the view jumps to the spot.
        m_grab = t.contains(pos) ? pos.y() - t.top() : t.height() / 2;
        move(pos);
        return true;
    }
    return false;
}

void StripControls::move(const QPointF &pos)
{
    if (m_drag == Drag::Grip) {
        if (const pages::Place *page = current()) {
            const double y = m_view->mapToStage({ pos.x(), pos.y() - m_grab }).y() - page->rect.top();
            m_height = std::clamp(qRound(y), kLowest, kHighest);
            // Further down than the view: come along.
            const double below = pos.y() - (m_view->height() - kit::px(24));
            if (below > 0)
                m_view->panBy({ 0, -std::min(below, 24.0) });
        }
        m_view->update();
    } else if (m_drag == Drag::Thumb) {
        const QRectF track = bar();
        const auto [top, bottom] = extent();
        const double from = std::min(top, 0.0), to = std::max(bottom, double(m_view->height()));
        const double at = (pos.y() - m_grab - track.top()) / track.height();
        m_view->scrollBy(from + at * (to - from), false);
    }
}

void StripControls::release()
{
    const Drag was = std::exchange(m_drag, Drag::None);
    if (was == Drag::Grip)
        m_view->document()->setPageHeight(m_height);
    m_view->update();
}

bool StripControls::key(int key)
{
    if (!m_places || m_places->isEmpty())
        return false;
    const auto [top, bottom] = extent();
    const double margin = 24;
    switch (key) {
    case Qt::Key_PageUp:
        m_view->scrollBy(-m_view->height() * 0.85);
        return true;
    case Qt::Key_PageDown:
        m_view->scrollBy(m_view->height() * 0.85);
        return true;
    case Qt::Key_Home:
        m_view->scrollBy(top - margin, false);
        return true;
    case Qt::Key_End:
        m_view->scrollBy(bottom - m_view->height() + margin, false);
        return true;
    }
    return false;
}

void StripControls::paint(QPainter &p, const QPointF &pointer, bool hovering) const
{
    const QRectF track = bar();
    if (track.isEmpty())
        return;
    const auto &c = Theme::colors();
    p.save();
    p.setRenderHint(QPainter::Antialiasing);

    // The bar: where one is, and where each part begins.
    QColor back = c.base;
    back.setAlpha(180);
    p.setPen(Qt::NoPen);
    p.setBrush(back);
    p.drawRoundedRect(track, 4, 4);
    const auto [top, bottom] = extent();
    const double from = std::min(top, 0.0), to = std::max(bottom, double(m_view->height()));
    const double k = track.height() / (to - from);
    const bool over = m_drag == Drag::Thumb || (hovering && track.contains(pointer));
    QColor knob = over ? c.accent : c.textDim;
    knob.setAlpha(over ? 210 : 140);
    p.setBrush(knob);
    p.drawRoundedRect(thumb().adjusted(1, 0, -1, 0), 4, 4);
    double last = -10;
    for (const pages::Place &place : *m_places) {
        const double y = track.top() + (m_view->mapToView(place.rect.topLeft()).y() - from) * k;
        const double h = place.rect.height() * m_view->zoom() * k;
        if (place.current)
            p.fillRect(QRectF(track.left() + 1, y, 3, std::max(2.0, h)), c.accent);
        if (y - last >= 3) { // Where parts are too many, some lines suffice
            p.fillRect(QRectF(track.left() + 2, y, track.width() - 4, 1), c.text);
            last = y;
        }
    }

    const pages::Place *page = current();
    const QRectF g = grip();
    if (page && !g.isEmpty()) {
        const bool held = m_drag == Drag::Grip;
        const bool lit = held || (hovering && g.contains(pointer));
        p.setPen(QPen(lit ? c.accent : c.textDim, 1.2));
        p.setBrush(c.base);
        p.drawRoundedRect(g, g.height() / 2, g.height() / 2);
        p.setPen(QPen(lit ? c.accent : c.text, 1.6, Qt::SolidLine, Qt::RoundCap));
        for (const double dy : { -2.5, 2.5 })
            p.drawLine(QPointF(g.center().x() - g.width() / 5, g.center().y() + dy),
                QPointF(g.center().x() + g.width() / 5, g.center().y() + dy));
        if (held) {
            const QRectF r = m_view->stageToView().mapRect(page->rect);
            const double y = r.top() + m_height * m_view->zoom();
            p.setPen(QPen(c.accent, 2, Qt::DashLine));
            p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
            QFont f = p.font();
            f.setPointSizeF(f.pointSizeF() * 1.4);
            f.setBold(true);
            p.setFont(f);
            const QString text = tr("%1 px").arg(m_height);
            const double w = p.fontMetrics().horizontalAdvance(text) + kit::px(20);
            const double h = p.fontMetrics().height() + kit::px(8);
            QRectF label(pointer.x() - w / 2, pointer.y() - h - kit::px(18), w, h);
            label.moveLeft(std::clamp(label.left(), 4.0, std::max(4.0, m_view->width() - w - 20)));
            label.moveTop(std::clamp(label.top(), 4.0, std::max(4.0, m_view->height() - h - 4)));
            p.setPen(QPen(c.accent, 1.4));
            p.setBrush(c.base);
            p.drawRoundedRect(label, h / 2, h / 2);
            p.setPen(c.text);
            p.drawText(label, Qt::AlignCenter, text);
        }
    }
    p.restore();
}

} // namespace wp
