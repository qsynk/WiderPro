#pragma once

#include "core/Pages.h"

#include <QCoreApplication>
#include <QPointF>
#include <QRectF>
#include <QVector>

class QPainter;

namespace wp {

class CanvasView;

// What a webtoon's strip has on the canvas besides the drawing: the grip at the
// lower edge of the edited part, which makes it higher or lower, and the scroll
// bar at the right with the parts marked on it. All positions are of the view.
class StripControls {
    Q_DECLARE_TR_FUNCTIONS(wp::StripControls)

public:
    explicit StripControls(CanvasView *view)
        : m_view(view)
    {
    }
    // Where the pages lie, as the canvas has them.
    void setPlaces(const QVector<pages::Place> *places) { m_places = places; }

    QRectF grip() const; // Empty when there is none
    QRectF bar() const; // The whole track of the scroll bar
    QRectF thumb() const;
    // The height the part would get if the grip were let go now; 0 when not dragged.
    int dragHeight() const { return m_drag == Drag::Grip ? m_height : 0; }
    bool isDragging() const { return m_drag != Drag::None; }
    bool isOver(const QPointF &pos) const;

    bool press(const QPointF &pos); // True when it was for these controls
    void move(const QPointF &pos); // While dragging
    void release();
    void cancel() { m_drag = Drag::None; }
    void paint(QPainter &p, const QPointF &pointer, bool hovering) const;
    // Home, End, Page Up and Page Down. False for other keys.
    bool key(int key);

    static constexpr int kLowest = 64, kHighest = 16384;

private:
    enum class Drag { None, Grip, Thumb };
    const pages::Place *current() const;
    // The top and bottom of the whole strip, in the view.
    std::pair<double, double> extent() const;

    CanvasView *m_view;
    const QVector<pages::Place> *m_places = nullptr;
    Drag m_drag = Drag::None;
    double m_grab = 0; // Where the grip or thumb was taken hold of
    int m_height = 0;
};

} // namespace wp
